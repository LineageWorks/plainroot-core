#include "filesystem_async_internal.hpp"
#include "filesystem_async_test_support.hpp"

#include <array>
#include <fstream>
#include <string>
#include <string_view>

namespace {

namespace test = plainroot::core::filesystem::test_support;
using Checkpoint =
    plainroot::core::filesystem::detail::TestCommitCheckpoint;
using Result = plainroot_core_fs_result_v1;

class CommitGate {
 public:
  explicit CommitGate(Checkpoint target) : target_(target) {}

  static void pause(void* opaque, Checkpoint checkpoint) noexcept {
    auto& gate = *static_cast<CommitGate*>(opaque);
    if (checkpoint != gate.target_) return;
    std::unique_lock lock(gate.mutex_);
    gate.reached_ = true;
    gate.condition_.notify_all();
    gate.condition_.wait(lock, [&] { return gate.released_; });
  }

  bool wait_until_reached() {
    std::unique_lock lock(mutex_);
    return condition_.wait_for(lock, std::chrono::seconds(5),
                               [&] { return reached_; });
  }

  void release() {
    {
      std::lock_guard lock(mutex_);
      released_ = true;
    }
    condition_.notify_all();
  }

 private:
  Checkpoint target_;
  std::mutex mutex_;
  std::condition_variable condition_;
  bool reached_ = false;
  bool released_ = false;
};

bool file_equals(const std::filesystem::path& path, std::string_view expected) {
  std::ifstream input(path, std::ios::binary);
  const std::string contents{std::istreambuf_iterator<char>(input),
                             std::istreambuf_iterator<char>()};
  return input.is_open() && contents == expected;
}

bool has_temporary_file(const std::filesystem::path& directory) {
  for (const auto& entry : std::filesystem::directory_iterator(directory))
    if (entry.path().filename().native().starts_with(".plainroot-tmp-"))
      return true;
  return false;
}

bool finish_executor(plainroot_core_fs_async_executor* executor,
                     std::span<test::Completion*> contexts,
                     plainroot_core_fs_async_request* blocker_request,
                     plainroot_core_fs_async_request* write_request) {
  const bool dispatched = test::dispatch_until(executor, contexts);
  plainroot_core_fs_async_request_release_v1(blocker_request);
  plainroot_core_fs_async_request_release_v1(write_request);
  const bool shutdown_ok =
      plainroot_core_fs_async_executor_shutdown_v1(executor) ==
      PLAINROOT_CORE_FS_OK;
  const bool release_ok =
      plainroot_core_fs_async_executor_release_v1(executor) ==
      PLAINROOT_CORE_FS_OK;
  return dispatched && shutdown_ok && release_ok;
}

bool test_checkpoint(const std::filesystem::path& root,
                     Checkpoint checkpoint) {
  constexpr size_t kPayloadSize = 4u * 1024u * 1024u;
  const std::string payload(kPayloadSize, 'x');
  constexpr std::string_view kPrevious = "previous";
  const auto target = root / (checkpoint == Checkpoint::BeforeBeginCommit
                                  ? "before-commit-target"
                                  : "entered-commit-target");
  const std::string target_path = target.native();
  auto native_target = test::make_path(target_path);
  plainroot_core_fs_write_options_v1 options{};
  options.struct_size = sizeof(options);
  if (!test::check(plainroot_core_fs_write_utf8_v1(
                       &native_target, kPrevious.data(), kPrevious.size(),
                       &options, nullptr) == PLAINROOT_CORE_FS_OK,
                   "could not create commit-boundary target"))
    return false;

  test::WakeBarrier worker_gate;
  auto* executor = test::create_executor(
      kPayloadSize, kPayloadSize + 8192, test::block_wakeup, &worker_gate);
  if (!test::check(executor != nullptr,
                   "could not create commit-boundary executor"))
    return false;

  const auto owner = std::this_thread::get_id();
  test::Completion blocker_context{owner};
  test::Completion write_context{owner};
  const std::string seed_path = (root / "seed").native();
  plainroot_core_fs_async_request* blocker_request = nullptr;
  if (!test::check(test::submit_stat(executor, seed_path, blocker_context,
                                    &blocker_request),
                   "could not submit worker gate request")) {
    plainroot_core_fs_async_executor_shutdown_v1(executor);
    plainroot_core_fs_async_executor_release_v1(executor);
    return false;
  }
  if (!worker_gate.wait_until_entered()) {
    worker_gate.release();
    std::array<test::Completion*, 1> contexts{&blocker_context};
    finish_executor(executor, contexts, blocker_request, nullptr);
    return test::check(false, "worker did not reach the wakeup gate");
  }

  CommitGate commit_gate(checkpoint);
  plainroot_core_fs_async_request* write_request = nullptr;
  const Result submitted = plainroot_core_fs_async_write_utf8_v1(
      executor, &native_target, payload.data(), payload.size(), &options,
      test::completed, &write_context, &write_request);
  if (!test::check(submitted == PLAINROOT_CORE_FS_OK,
                   "could not submit commit-boundary write")) {
    worker_gate.release();
    std::array<test::Completion*, 1> contexts{&blocker_context};
    finish_executor(executor, contexts, blocker_request, nullptr);
    return false;
  }
  {
    std::lock_guard lock(write_request->mutex);
    write_request->test_commit_checkpoint_user_data = &commit_gate;
    write_request->test_commit_checkpoint = CommitGate::pause;
  }
  worker_gate.release();

  const bool reached = commit_gate.wait_until_reached();
  if (!reached) {
    commit_gate.release();
    std::array<test::Completion*, 2> contexts{&blocker_context,
                                               &write_context};
    finish_executor(executor, contexts, blocker_request, write_request);
    return test::check(false, "write did not reach the requested checkpoint");
  }

  test::RequestState state{};
  Result result{};
  const bool status_ok = test::get_status(write_request, state, result);
  const auto expected_state = checkpoint == Checkpoint::BeforeBeginCommit
                                  ? PLAINROOT_CORE_FS_ASYNC_RUNNING
                                  : PLAINROOT_CORE_FS_ASYNC_COMMITTING;
  const bool expected_cancel = checkpoint == Checkpoint::BeforeBeginCommit;
  const Result cancel_result =
      plainroot_core_fs_async_request_cancel_v1(write_request);
  const bool prior_file_unchanged = file_equals(target, kPrevious);
  commit_gate.release();

  std::array<test::Completion*, 2> contexts{&blocker_context, &write_context};
  const bool dispatched = test::dispatch_until(executor, contexts);
  const Result expected_result = expected_cancel ? PLAINROOT_CORE_FS_CANCELLED
                                                 : PLAINROOT_CORE_FS_OK;
  const bool valid =
      test::check(status_ok && state == expected_state,
                  "request state did not match the commit checkpoint") &&
      test::check(result == PLAINROOT_CORE_FS_NOT_READY,
                  "incomplete request exposed a terminal result") &&
      test::check(cancel_result == (expected_cancel ? PLAINROOT_CORE_FS_OK
                                                    : PLAINROOT_CORE_FS_TOO_LATE),
                  "cancellation result did not match the commit boundary") &&
      test::check(prior_file_unchanged,
                  "target changed before the atomic rename") &&
      test::check(dispatched, "commit-boundary callbacks did not dispatch") &&
      test::check(test::verify_terminal(blocker_context, PLAINROOT_CORE_FS_OK),
                  "worker gate callback was not delivered exactly once") &&
      test::check(test::verify_terminal(write_context, expected_result),
                  "write callback returned the wrong terminal result") &&
      test::check(file_equals(target, expected_cancel ? kPrevious : payload),
                  "commit boundary produced unexpected target contents") &&
      test::check(!has_temporary_file(root),
                  "commit boundary left a temporary file behind");

  plainroot_core_fs_async_request_release_v1(blocker_request);
  plainroot_core_fs_async_request_release_v1(write_request);
  const bool shutdown_ok =
      plainroot_core_fs_async_executor_shutdown_v1(executor) ==
      PLAINROOT_CORE_FS_OK;
  const bool release_ok =
      plainroot_core_fs_async_executor_release_v1(executor) ==
      PLAINROOT_CORE_FS_OK;
  return valid && test::check(shutdown_ok && release_ok,
                              "commit-boundary executor did not close cleanly");
}

}  // namespace

int main() {
  test::TemporaryDirectory temporary;
  if (!test::check(static_cast<bool>(temporary),
                   "could not create temporary directory"))
    return 1;
  const std::string seed_path = (temporary.path() / "seed").native();
  auto native_seed = test::make_path(seed_path);
  plainroot_core_fs_write_options_v1 options{};
  options.struct_size = sizeof(options);
  if (!test::check(plainroot_core_fs_write_utf8_v1(
                       &native_seed, "seed", 4, &options, nullptr) ==
                       PLAINROOT_CORE_FS_OK,
                   "could not create seed file"))
    return 2;
  if (!test_checkpoint(temporary.path(), Checkpoint::BeforeBeginCommit))
    return 3;
  if (!test_checkpoint(temporary.path(), Checkpoint::EnteredCommit)) return 4;
  return 0;
}
