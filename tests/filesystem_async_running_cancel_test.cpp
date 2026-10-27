#include "filesystem_async_test_support.hpp"

#include <array>
#include <fstream>
#include <string>
#include <string_view>

namespace {

namespace test = plainroot::core::filesystem::test_support;

using Result = plainroot_core_fs_result_v1;

bool test_running_read_cancel(const std::filesystem::path& large_file) {
  constexpr uint64_t kReadLimit = 64ULL * 1024ULL * 1024ULL;
  auto* executor = test::create_executor(kReadLimit, kReadLimit + 4096);
  if (!test::check(executor != nullptr,
                   "could not create running-cancel executor"))
    return false;

  const std::string path = large_file.native();
  auto native_path = test::make_path(path);
  plainroot_core_fs_read_options_v1 options{};
  options.struct_size = sizeof(options);
  options.maximum_bytes = kReadLimit;
  const auto owner = std::this_thread::get_id();
  bool accepted = false;
  bool valid = true;

  for (int attempt = 0; attempt < 4 && !accepted; ++attempt) {
    test::Completion context{owner};
    context.take_buffer = true;
    plainroot_core_fs_async_request* request = nullptr;
    const Result submitted = plainroot_core_fs_async_read_bytes_v1(
        executor, &native_path, &options, test::completed, &context, &request);
    if (!test::check(submitted == PLAINROOT_CORE_FS_OK,
                     "could not submit large read")) {
      valid = false;
      break;
    }

    if (test::wait_for_running(request)) {
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
      const Result cancel_result =
          plainroot_core_fs_async_request_cancel_v1(request);
      if (cancel_result == PLAINROOT_CORE_FS_OK) {
        accepted = true;
      } else if (cancel_result != PLAINROOT_CORE_FS_TOO_LATE) {
        valid = test::check(false,
                            "running read cancellation returned an error");
      }
    }

    std::array<test::Completion*, 1> contexts{&context};
    valid = test::dispatch_until(executor, contexts) && valid;
    if (context.result == PLAINROOT_CORE_FS_OK) {
      valid = test::check(context.output_ok,
                          "successful read result could not be taken") && valid;
      const Result late_cancel =
          plainroot_core_fs_async_request_cancel_v1(request);
      valid = test::check(late_cancel == PLAINROOT_CORE_FS_TOO_LATE,
                          "completed read did not reject late cancellation") &&
              valid;
    }
    if (accepted) {
      valid = test::check(test::verify_terminal(
                              context, PLAINROOT_CORE_FS_CANCELLED),
                          "accepted running cancellation did not finish cancelled") &&
              valid;
    }
    plainroot_core_fs_async_request_release_v1(request);
    if (!valid) break;
  }

  valid = test::check(accepted,
                      "could not observe a cancellable running read") && valid;
  const bool shutdown_ok =
      plainroot_core_fs_async_executor_shutdown_v1(executor) ==
      PLAINROOT_CORE_FS_OK;
  const bool release_ok =
      plainroot_core_fs_async_executor_release_v1(executor) ==
      PLAINROOT_CORE_FS_OK;
  return valid && test::check(shutdown_ok && release_ok,
                              "running-cancel executor did not shut down cleanly");
}

bool test_write_cancel_before_commit(const std::filesystem::path& root) {
  constexpr size_t kPayloadSize = 32u * 1024u * 1024u;
  std::string payload(kPayloadSize, 'p');
  const auto target = root / "write-target";
  const std::string target_path = target.native();
  auto native_target = test::make_path(target_path);
  plainroot_core_fs_write_options_v1 initial_options{};
  initial_options.struct_size = sizeof(initial_options);
  if (!test::check(plainroot_core_fs_write_utf8_v1(
                       &native_target, "original", 8, &initial_options,
                       nullptr) == PLAINROOT_CORE_FS_OK,
                   "could not create async write target"))
    return false;

  auto* executor = test::create_executor(kPayloadSize, kPayloadSize + 4096);
  if (!test::check(executor != nullptr,
                   "could not create write-cancel executor"))
    return false;
  plainroot_core_fs_write_options_v1 write_options{};
  write_options.struct_size = sizeof(write_options);
  write_options.flags = PLAINROOT_CORE_FS_WRITE_DURABLE;
  const auto owner = std::this_thread::get_id();
  bool accepted = false;
  bool valid = true;

  for (int attempt = 0; attempt < 4 && !accepted; ++attempt) {
    test::Completion context{owner};
    auto operation_path = test::make_path(target_path);
    plainroot_core_fs_async_request* request = nullptr;
    const Result submitted = plainroot_core_fs_async_write_utf8_v1(
        executor, &operation_path, payload.data(), payload.size(),
        &write_options, test::completed, &context, &request);
    if (!test::check(submitted == PLAINROOT_CORE_FS_OK,
                     "could not submit large durable write")) {
      valid = false;
      break;
    }

    if (test::wait_for_running(request)) {
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
      const Result cancel_result =
          plainroot_core_fs_async_request_cancel_v1(request);
      if (cancel_result == PLAINROOT_CORE_FS_OK) {
        accepted = true;
      } else if (cancel_result != PLAINROOT_CORE_FS_TOO_LATE) {
        valid = test::check(false,
                            "running write cancellation returned an error");
      }
    }

    std::array<test::Completion*, 1> contexts{&context};
    valid = test::dispatch_until(executor, contexts) && valid;
    if (context.result == PLAINROOT_CORE_FS_OK) {
      const bool committed = std::filesystem::file_size(target) == payload.size();
      valid = test::check(committed,
                          "write reported success without replacing the target") &&
              valid;
      const Result late_cancel =
          plainroot_core_fs_async_request_cancel_v1(request);
      valid = test::check(late_cancel == PLAINROOT_CORE_FS_TOO_LATE,
                          "committed write did not reject late cancellation") &&
              valid;
      if (!accepted) {
        auto reset_path = test::make_path(target_path);
        valid = test::check(plainroot_core_fs_write_utf8_v1(
                                &reset_path, "original", 8, &initial_options,
                                nullptr) == PLAINROOT_CORE_FS_OK,
                            "could not reset target for cancellation retry") &&
                valid;
      }
    }
    if (accepted) {
      valid = test::check(test::verify_terminal(
                              context, PLAINROOT_CORE_FS_CANCELLED),
                          "accepted write cancellation did not finish cancelled") &&
              valid;
      valid = test::check(std::filesystem::file_size(target) == 8,
                          "cancelled write crossed the atomic commit boundary") &&
              valid;
    }
    plainroot_core_fs_async_request_release_v1(request);
    if (!valid) break;
  }

  valid = test::check(accepted,
                      "could not cancel a write before its commit point") &&
          valid;
  std::array<char, 8> contents{};
  std::ifstream input(target, std::ios::binary);
  input.read(contents.data(), contents.size());
  valid = test::check(input.gcount() ==
                              static_cast<std::streamsize>(contents.size()) &&
                          std::string_view(contents.data(), contents.size()) ==
                              "original",
                      "cancelled write did not preserve previous file contents") &&
          valid;

  const bool shutdown_ok =
      plainroot_core_fs_async_executor_shutdown_v1(executor) ==
      PLAINROOT_CORE_FS_OK;
  const bool release_ok =
      plainroot_core_fs_async_executor_release_v1(executor) ==
      PLAINROOT_CORE_FS_OK;
  return valid && test::check(shutdown_ok && release_ok,
                              "write-cancel executor did not shut down cleanly");
}

bool test_shutdown_during_write(const std::filesystem::path& root) {
  constexpr size_t kPayloadSize = 32u * 1024u * 1024u;
  const std::string payload(kPayloadSize, 's');
  const auto target = root / "shutdown-write-target";
  const std::string target_path = target.native();
  auto native_target = test::make_path(target_path);
  plainroot_core_fs_write_options_v1 write_options{};
  write_options.struct_size = sizeof(write_options);
  write_options.flags = PLAINROOT_CORE_FS_WRITE_DURABLE;

  for (int attempt = 0; attempt < 4; ++attempt) {
    if (!test::check(plainroot_core_fs_write_utf8_v1(
                         &native_target, "original", 8, &write_options,
                         nullptr) == PLAINROOT_CORE_FS_OK,
                     "could not reset shutdown target"))
      return false;
    auto* executor = test::create_executor(kPayloadSize,
                                          kPayloadSize + 4096);
    if (!test::check(executor != nullptr,
                     "could not create active-shutdown executor"))
      return false;

    test::Completion context{std::this_thread::get_id()};
    auto operation_path = test::make_path(target_path);
    plainroot_core_fs_async_request* request = nullptr;
    const Result submitted = plainroot_core_fs_async_write_utf8_v1(
        executor, &operation_path, payload.data(), payload.size(),
        &write_options, test::completed, &context, &request);
    if (!test::check(submitted == PLAINROOT_CORE_FS_OK,
                     "could not submit shutdown write")) {
      plainroot_core_fs_async_executor_shutdown_v1(executor);
      plainroot_core_fs_async_executor_release_v1(executor);
      return false;
    }

    const bool saw_running = test::wait_for_running(request);
    if (saw_running)
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    test::RequestState state{};
    Result request_result{};
    const bool status_ok =
        test::get_status(request, state, request_result);
    const bool outstanding =
        saw_running && status_ok &&
        (state == PLAINROOT_CORE_FS_ASYNC_RUNNING ||
         state == PLAINROOT_CORE_FS_ASYNC_COMMITTING);
    const bool shutdown_ok =
        plainroot_core_fs_async_executor_shutdown_v1(executor) ==
        PLAINROOT_CORE_FS_OK;
    std::array<test::Completion*, 1> contexts{&context};
    const bool dispatched = test::dispatch_until(executor, contexts);

    bool valid = test::check(shutdown_ok && dispatched,
                             "shutdown did not dispatch its terminal result") &&
                 test::check(test::verify_terminal(context, context.result),
                             "shutdown callback was not delivered exactly once");
    if (context.result == PLAINROOT_CORE_FS_CANCELLED) {
      std::array<char, 8> current{};
      std::ifstream input(target, std::ios::binary);
      input.read(current.data(), current.size());
      valid = test::check(input.gcount() ==
                                  static_cast<std::streamsize>(current.size()) &&
                              std::string_view(current.data(), current.size()) ==
                                  "original",
                          "shutdown-cancelled write changed the prior file") &&
              valid;
    } else if (context.result == PLAINROOT_CORE_FS_OK) {
      valid = test::check(std::filesystem::file_size(target) == payload.size(),
                          "shutdown lost a write that crossed commit") && valid;
    } else {
      valid = test::check(false,
                          "shutdown returned an unexpected write result") &&
              valid;
    }

    plainroot_core_fs_async_request_release_v1(request);
    const bool released =
        plainroot_core_fs_async_executor_release_v1(executor) ==
        PLAINROOT_CORE_FS_OK;
    valid = test::check(released,
                        "active-shutdown executor could not be released") && valid;
    if (!valid) return false;
    if (outstanding) return true;
  }

  return test::check(false,
                     "could not observe outstanding work during shutdown");
}

}  // namespace

int main() {
  test::TemporaryDirectory temporary;
  if (!test::check(static_cast<bool>(temporary),
                   "could not create temporary directory"))
    return 1;
  if (!test::create_large_file(temporary.path() / "large.bin",
                               64LL * 1024LL * 1024LL))
    return 2;
  if (!test_running_read_cancel(temporary.path() / "large.bin")) return 3;
  if (!test_write_cancel_before_commit(temporary.path())) return 4;
  if (!test_shutdown_during_write(temporary.path())) return 5;
  return 0;
}
