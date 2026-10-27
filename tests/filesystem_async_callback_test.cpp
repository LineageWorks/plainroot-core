#include "filesystem_async_test_support.hpp"

#include <plainroot/core/filesystem_async.hpp>

#include <poll.h>
#include <stdexcept>

namespace {

namespace test = plainroot::core::filesystem::test_support;

using Result = plainroot_core_fs_result_v1;

struct CCallbackContext {
  plainroot_core_fs_async_executor* executor = nullptr;
  std::thread::id owner;
  int calls = 0;
  Result result = PLAINROOT_CORE_FS_NOT_READY;
  bool owner_thread = false;
  Result nested_dispatch = PLAINROOT_CORE_FS_OK;
  Result shutdown = PLAINROOT_CORE_FS_OK;
  Result release = PLAINROOT_CORE_FS_OK;
};

void c_completion(plainroot_core_fs_async_request* request, Result result,
                  int32_t native_error, void* opaque) {
  auto& context = *static_cast<CCallbackContext*>(opaque);
  ++context.calls;
  context.result = result;
  context.owner_thread = native_error == 0 &&
                         std::this_thread::get_id() == context.owner;

  size_t nested_count = 0;
  context.nested_dispatch = plainroot_core_fs_async_executor_dispatch_v1(
      context.executor, 0, &nested_count);
  context.shutdown =
      plainroot_core_fs_async_executor_shutdown_v1(context.executor);
  context.release =
      plainroot_core_fs_async_executor_release_v1(context.executor);

  plainroot_core_fs_async_request_state_v1 state{};
  Result operation_result{};
  context.owner_thread = context.owner_thread &&
      plainroot_core_fs_async_request_get_status_v1(
          request, &state, &operation_result, nullptr) == PLAINROOT_CORE_FS_OK &&
      state == PLAINROOT_CORE_FS_ASYNC_COMPLETED && operation_result == result;
}

template <typename Dispatch, typename Finished>
bool wait_for(int notification_fd, Dispatch dispatch, Finished finished) {
  const auto deadline = std::chrono::steady_clock::now() +
                        std::chrono::seconds(5);
  while (!finished() && std::chrono::steady_clock::now() < deadline) {
    pollfd descriptor{notification_fd, POLLIN, 0};
    if (poll(&descriptor, 1, 1000) < 0) return false;
    size_t count = 0;
    if (dispatch(&count) != PLAINROOT_CORE_FS_OK) return false;
  }
  return finished();
}

bool test_c_callback_teardown(const std::string& seed_path) {
  auto* executor = test::create_executor();
  if (!test::check(executor != nullptr, "could not create C test executor"))
    return false;

  CCallbackContext context{executor, std::this_thread::get_id()};
  auto native_path = test::make_path(seed_path);
  plainroot_core_fs_async_request* request = nullptr;
  const Result submitted = plainroot_core_fs_async_stat_v1(
      executor, &native_path, 0, c_completion, &context, &request);
  if (!test::check(submitted == PLAINROOT_CORE_FS_OK,
                   "could not submit C lifecycle request")) {
    plainroot_core_fs_async_executor_shutdown_v1(executor);
    plainroot_core_fs_async_executor_release_v1(executor);
    return false;
  }

  const auto completion_deadline = std::chrono::steady_clock::now() +
                                  std::chrono::seconds(5);
  test::RequestState state{};
  Result operation_result{};
  while (std::chrono::steady_clock::now() < completion_deadline) {
    if (!test::get_status(request, state, operation_result)) break;
    if (state == PLAINROOT_CORE_FS_ASYNC_COMPLETED) break;
    std::this_thread::yield();
  }
  const bool completed_before_shutdown =
      state == PLAINROOT_CORE_FS_ASYNC_COMPLETED &&
      operation_result == PLAINROOT_CORE_FS_OK;
  const Result shutdown_before_dispatch =
      plainroot_core_fs_async_executor_shutdown_v1(executor);
  const bool dispatched = wait_for(
      plainroot_core_fs_async_executor_notification_fd_v1(executor),
      [executor](size_t* count) {
        return plainroot_core_fs_async_executor_dispatch_v1(executor, 0,
                                                            count);
      },
      [&] { return context.calls == 1; });
  bool valid =
      test::check(completed_before_shutdown,
                  "C request did not complete before shutdown") &&
      test::check(shutdown_before_dispatch == PLAINROOT_CORE_FS_OK,
                  "C executor could not shut down before dispatch") &&
      test::check(dispatched, "C completion did not dispatch") &&
      test::check(context.owner_thread && context.result == PLAINROOT_CORE_FS_OK,
                  "C completion result was invalid") &&
      test::check(context.nested_dispatch == PLAINROOT_CORE_FS_BUSY,
                  "recursive C dispatch was not rejected") &&
      test::check(context.shutdown == PLAINROOT_CORE_FS_BUSY,
                  "shutdown from a C callback was not rejected") &&
      test::check(context.release == PLAINROOT_CORE_FS_BUSY,
                  "release from a C callback was not rejected");

  plainroot_core_fs_async_request_release_v1(request);
  const bool shutdown_ok =
      plainroot_core_fs_async_executor_shutdown_v1(executor) ==
      PLAINROOT_CORE_FS_OK;
  size_t remaining = 1;
  const bool drained =
      plainroot_core_fs_async_executor_dispatch_v1(executor, 0, &remaining) ==
          PLAINROOT_CORE_FS_OK &&
      remaining == 0;
  const bool released =
      plainroot_core_fs_async_executor_release_v1(executor) ==
      PLAINROOT_CORE_FS_OK;
  return valid && test::check(shutdown_ok && drained && released,
                              "C executor teardown failed after dispatch");
}

struct CppCallbackContext {
  plainroot::core::filesystem::AsyncRequest retained;
  int first_calls = 0;
  int second_calls = 0;
  bool first_result_ok = false;
  bool second_result_ok = false;
  Result close_result = PLAINROOT_CORE_FS_OK;
  Result nested_dispatch = PLAINROOT_CORE_FS_OK;
};

bool test_cpp_callback_teardown(const std::string& seed_path) {
  using namespace plainroot::core::filesystem;
  CppCallbackContext context;
  AsyncExecutor executor;
  if (!test::check(AsyncExecutor::create(nullptr, executor) ==
                       PLAINROOT_CORE_FS_OK,
                   "could not create C++ test executor"))
    return false;

  AsyncRequest first;
  AsyncRequest second;
  const Result first_submitted = executor.stat(
      seed_path, first, false,
      [&](AsyncRequest& request, Result result, int32_t native_error) {
        ++context.first_calls;
        context.first_result_ok = result == PLAINROOT_CORE_FS_OK &&
                                  native_error == 0;
        context.retained = request.retain();
        context.close_result = executor.close();
        context.nested_dispatch = executor.dispatch();
        throw std::runtime_error("intentional callback exception");
      });
  const Result second_submitted = executor.stat(
      seed_path, second, false,
      [&](AsyncRequest&, Result result, int32_t native_error) {
        ++context.second_calls;
        context.second_result_ok = result == PLAINROOT_CORE_FS_OK &&
                                   native_error == 0;
      });
  if (!test::check(first_submitted == PLAINROOT_CORE_FS_OK &&
                       second_submitted == PLAINROOT_CORE_FS_OK,
                   "could not submit C++ lifecycle requests")) {
    executor.close();
    return false;
  }

  const auto finished = [&] {
    return context.first_calls == 1 && context.second_calls == 1;
  };
  const bool dispatched = wait_for(
      executor.notification_fd(),
      [&](size_t* count) { return executor.dispatch(0, count); }, finished);

  plainroot_core_fs_async_request_state_v1 retained_state{};
  Result retained_result{};
  const bool retained_ok =
      context.retained.status(retained_state, retained_result) ==
          PLAINROOT_CORE_FS_OK &&
      retained_state == PLAINROOT_CORE_FS_ASYNC_COMPLETED &&
      retained_result == PLAINROOT_CORE_FS_OK;
  const Result close_result = executor.close();
  const bool retained_after_close =
      context.retained.status(retained_state, retained_result) ==
          PLAINROOT_CORE_FS_OK &&
      retained_state == PLAINROOT_CORE_FS_ASYNC_COMPLETED &&
      retained_result == PLAINROOT_CORE_FS_OK;
  const bool valid =
      test::check(dispatched && finished(),
                  "C++ callbacks did not both dispatch") &&
      test::check(context.first_result_ok && context.second_result_ok,
                  "C++ callback result was invalid") &&
      test::check(context.close_result == PLAINROOT_CORE_FS_BUSY,
                  "C++ close from a callback was not rejected") &&
      test::check(context.nested_dispatch == PLAINROOT_CORE_FS_BUSY,
                  "C++ recursive dispatch was not rejected") &&
      test::check(retained_ok,
                  "retained callback request did not survive dispatch") &&
      test::check(close_result == PLAINROOT_CORE_FS_OK,
                  "C++ executor could not close after dispatch") &&
      test::check(retained_after_close,
                  "retained request did not survive executor release");
  return valid;
}

}  // namespace

int main() {
  test::TemporaryDirectory temporary;
  if (!test::check(static_cast<bool>(temporary),
                   "could not create temporary directory"))
    return 1;

  const std::string seed_path = (temporary.path() / "seed").native();
  auto native_path = test::make_path(seed_path);
  plainroot_core_fs_write_options_v1 options{};
  options.struct_size = sizeof(options);
  if (!test::check(plainroot_core_fs_write_utf8_v1(
                       &native_path, "seed", 4, &options, nullptr) ==
                       PLAINROOT_CORE_FS_OK,
                   "could not create seed file"))
    return 2;

  if (!test_c_callback_teardown(seed_path)) return 3;
  if (!test_cpp_callback_teardown(seed_path)) return 4;
  return 0;
}
