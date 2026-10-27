#include "filesystem_async_test_support.hpp"

#include <array>
#include <atomic>
#include <thread>

namespace {

namespace test = plainroot::core::filesystem::test_support;

using Result = plainroot_core_fs_result_v1;
using RequestState = plainroot_core_fs_async_request_state_v1;

bool test_queued_cancel(const std::string& seed_path) {
  test::WakeBarrier barrier;
  auto* executor = test::create_executor(0, 0, test::block_wakeup, &barrier);
  if (!test::check(executor != nullptr,
                   "could not create queued-cancel executor"))
    return false;

  const auto owner = std::this_thread::get_id();
  test::Completion first{owner};
  test::Completion queued{owner};
  plainroot_core_fs_async_request* first_request = nullptr;
  plainroot_core_fs_async_request* queued_request = nullptr;
  const bool submitted =
      test::submit_stat(executor, seed_path, first, &first_request) &&
      barrier.wait_until_entered() &&
      test::submit_stat(executor, seed_path, queued, &queued_request);
  if (!test::check(submitted, "could not prepare queued cancellation")) {
    barrier.release();
    if (first_request != nullptr)
      plainroot_core_fs_async_request_release_v1(first_request);
    if (queued_request != nullptr)
      plainroot_core_fs_async_request_release_v1(queued_request);
    plainroot_core_fs_async_executor_shutdown_v1(executor);
    plainroot_core_fs_async_executor_release_v1(executor);
    return false;
  }

  RequestState state{};
  Result result{};
  const bool queued_before_cancel =
      test::get_status(queued_request, state, result) &&
      state == PLAINROOT_CORE_FS_ASYNC_QUEUED;
  const Result cancel_result =
      plainroot_core_fs_async_request_cancel_v1(queued_request);
  const bool cancelled_immediately =
      test::get_status(queued_request, state, result) &&
      state == PLAINROOT_CORE_FS_ASYNC_COMPLETED &&
      result == PLAINROOT_CORE_FS_CANCELLED;
  const Result repeated_cancel =
      plainroot_core_fs_async_request_cancel_v1(queued_request);

  barrier.release();
  std::array<test::Completion*, 2> contexts{&first, &queued};
  const bool dispatched = test::dispatch_until(executor, contexts);
  const bool valid =
      test::check(queued_before_cancel, "request was not held in the queue") &&
      test::check(cancel_result == PLAINROOT_CORE_FS_OK,
                  "queued cancellation was not accepted") &&
      test::check(cancelled_immediately,
                  "queued request did not become terminally cancelled") &&
      test::check(repeated_cancel == PLAINROOT_CORE_FS_TOO_LATE,
                  "repeated cancellation was not reported as too late") &&
      test::check(dispatched,
                  "queued cancellation completions did not dispatch") &&
      test::check(test::verify_terminal(first, PLAINROOT_CORE_FS_OK),
                  "blocker completion was not delivered exactly once on owner") &&
      test::check(test::verify_terminal(queued, PLAINROOT_CORE_FS_CANCELLED),
                  "cancelled completion was not delivered exactly once on owner") &&
      test::check(plainroot_core_fs_async_request_cancel_v1(first_request) ==
                      PLAINROOT_CORE_FS_TOO_LATE,
                  "completed request did not reject cancellation");

  plainroot_core_fs_async_request_release_v1(first_request);
  plainroot_core_fs_async_request_release_v1(queued_request);
  const bool shutdown_ok =
      plainroot_core_fs_async_executor_shutdown_v1(executor) ==
      PLAINROOT_CORE_FS_OK;
  const bool release_ok =
      plainroot_core_fs_async_executor_release_v1(executor) ==
      PLAINROOT_CORE_FS_OK;
  return valid && test::check(shutdown_ok && release_ok,
                              "queued-cancel executor did not shut down cleanly");
}

bool test_shutdown_with_queued_work(const std::string& seed_path) {
  test::WakeBarrier barrier;
  auto* executor = test::create_executor(0, 0, test::block_wakeup, &barrier);
  if (!test::check(executor != nullptr, "could not create shutdown executor"))
    return false;

  const auto owner = std::this_thread::get_id();
  test::Completion first{owner};
  test::Completion queued_a{owner};
  test::Completion queued_b{owner};
  plainroot_core_fs_async_request* first_request = nullptr;
  plainroot_core_fs_async_request* queued_a_request = nullptr;
  plainroot_core_fs_async_request* queued_b_request = nullptr;
  const bool submitted =
      test::submit_stat(executor, seed_path, first, &first_request) &&
      barrier.wait_until_entered() &&
      test::submit_stat(executor, seed_path, queued_a, &queued_a_request) &&
      test::submit_stat(executor, seed_path, queued_b, &queued_b_request);
  if (!test::check(submitted, "could not prepare queued shutdown work")) {
    barrier.release();
    if (first_request != nullptr)
      plainroot_core_fs_async_request_release_v1(first_request);
    if (queued_a_request != nullptr)
      plainroot_core_fs_async_request_release_v1(queued_a_request);
    if (queued_b_request != nullptr)
      plainroot_core_fs_async_request_release_v1(queued_b_request);
    plainroot_core_fs_async_executor_shutdown_v1(executor);
    plainroot_core_fs_async_executor_release_v1(executor);
    return false;
  }

  std::atomic<bool> observed_shutdown_cancellation{false};
  std::thread release_worker([&] {
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < deadline) {
      RequestState state{};
      Result result{};
      if (test::get_status(queued_a_request, state, result) &&
          state == PLAINROOT_CORE_FS_ASYNC_COMPLETED &&
          result == PLAINROOT_CORE_FS_CANCELLED) {
        observed_shutdown_cancellation.store(true);
        break;
      }
      std::this_thread::yield();
    }
    barrier.release();
  });

  const bool shutdown_ok =
      plainroot_core_fs_async_executor_shutdown_v1(executor) ==
      PLAINROOT_CORE_FS_OK;
  release_worker.join();
  const bool rejected_early_release =
      plainroot_core_fs_async_executor_release_v1(executor) ==
      PLAINROOT_CORE_FS_BUSY;

  std::array<test::Completion*, 3> contexts{&first, &queued_a, &queued_b};
  const bool dispatched = test::dispatch_until(executor, contexts);
  const bool valid =
      test::check(shutdown_ok, "shutdown failed with accepted queued work") &&
      test::check(observed_shutdown_cancellation.load(),
                  "shutdown did not cancel queued requests") &&
      test::check(rejected_early_release,
                  "executor released before pending callbacks were dispatched") &&
      test::check(dispatched, "shutdown completions did not dispatch") &&
      test::check(test::verify_terminal(first, PLAINROOT_CORE_FS_OK),
                  "completed work lost its result during shutdown") &&
      test::check(test::verify_terminal(queued_a,
                                        PLAINROOT_CORE_FS_CANCELLED),
                  "first queued shutdown result was not cancelled exactly once") &&
      test::check(test::verify_terminal(queued_b,
                                        PLAINROOT_CORE_FS_CANCELLED),
                  "second queued shutdown result was not cancelled exactly once");

  plainroot_core_fs_async_request_release_v1(first_request);
  plainroot_core_fs_async_request_release_v1(queued_a_request);
  plainroot_core_fs_async_request_release_v1(queued_b_request);
  const bool release_ok =
      plainroot_core_fs_async_executor_release_v1(executor) ==
      PLAINROOT_CORE_FS_OK;
  return valid && test::check(release_ok, "executor release failed after dispatch");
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

  if (!test_queued_cancel(seed_path)) return 3;
  if (!test_shutdown_with_queued_work(seed_path)) return 4;
  return 0;
}
