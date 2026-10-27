#ifndef PLAINROOT_CORE_FILESYSTEM_ASYNC_TEST_SUPPORT_HPP
#define PLAINROOT_CORE_FILESYSTEM_ASYNC_TEST_SUPPORT_HPP

#include <plainroot/core/filesystem.h>

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <filesystem>
#include <mutex>
#include <span>
#include <string>
#include <thread>

#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

namespace plainroot::core::filesystem::test_support {

using Result = plainroot_core_fs_result_v1;
using RequestState = plainroot_core_fs_async_request_state_v1;

class TemporaryDirectory {
 public:
  TemporaryDirectory() {
    char pattern[] = "/tmp/plainroot-core-fs-async-XXXXXX";
    if (char* path = mkdtemp(pattern); path != nullptr) path_ = path;
  }
  ~TemporaryDirectory() {
    std::error_code ignored;
    if (!path_.empty()) std::filesystem::remove_all(path_, ignored);
  }
  const std::filesystem::path& path() const { return path_; }
  explicit operator bool() const { return !path_.empty(); }

 private:
  std::filesystem::path path_;
};

struct WakeBarrier {
  std::mutex mutex;
  std::condition_variable condition;
  bool entered = false;
  bool released = false;

  bool wait_until_entered() {
    std::unique_lock lock(mutex);
    return condition.wait_for(lock, std::chrono::seconds(5),
                              [&] { return entered; });
  }

  void release() {
    {
      std::lock_guard lock(mutex);
      released = true;
    }
    condition.notify_all();
  }
};

struct Completion {
  std::thread::id owner;
  int calls = 0;
  Result result = PLAINROOT_CORE_FS_NOT_READY;
  int32_t native_error = 0;
  bool owner_thread = false;
  bool output_ok = true;
  bool take_buffer = false;
};

inline bool check(bool condition, const char* message) {
  if (!condition)
    std::fprintf(stderr, "plainroot-core async filesystem test failed: %s\n",
                 message);
  return condition;
}

inline plainroot_core_fs_path_v1 make_path(const std::string& path) {
  plainroot_core_fs_path_v1 result{};
  result.struct_size = sizeof(result);
  result.data = path.data();
  result.size = path.size();
  return result;
}

inline void block_wakeup(void* opaque) {
  auto& barrier = *static_cast<WakeBarrier*>(opaque);
  std::unique_lock lock(barrier.mutex);
  barrier.entered = true;
  barrier.condition.notify_all();
  barrier.condition.wait(lock, [&] { return barrier.released; });
}

inline void completed(plainroot_core_fs_async_request* request, Result result,
                      int32_t native_error, void* opaque) {
  auto& context = *static_cast<Completion*>(opaque);
  ++context.calls;
  context.result = result;
  context.native_error = native_error;
  context.owner_thread = std::this_thread::get_id() == context.owner;
  if (context.take_buffer && result == PLAINROOT_CORE_FS_OK) {
    plainroot_core_fs_buffer* buffer = nullptr;
    context.output_ok =
        plainroot_core_fs_async_request_take_buffer_v1(request, &buffer) ==
            PLAINROOT_CORE_FS_OK &&
        buffer != nullptr;
    plainroot_core_fs_buffer_release_v1(buffer);
  }
}

inline plainroot_core_fs_async_executor* create_executor(
    uint64_t maximum_request_bytes = 0,
    uint64_t maximum_pending_bytes = 0,
    plainroot_core_fs_async_wakeup_fn_v1 wakeup = nullptr,
    void* wakeup_data = nullptr) {
  plainroot_core_fs_async_executor_options_v1 options{};
  options.struct_size = sizeof(options);
  options.worker_count = 1;
  options.maximum_queued_requests = 8;
  options.maximum_pending_requests = 12;
  options.maximum_request_bytes = maximum_request_bytes;
  options.maximum_pending_bytes = maximum_pending_bytes;
  plainroot_core_fs_async_executor* executor = nullptr;
  if (plainroot_core_fs_async_executor_create_v1(
          &options, wakeup, wakeup_data, &executor, nullptr) !=
      PLAINROOT_CORE_FS_OK)
    return nullptr;
  return executor;
}

inline bool get_status(plainroot_core_fs_async_request* request,
                       RequestState& state, Result& result) {
  return plainroot_core_fs_async_request_get_status_v1(
             request, &state, &result, nullptr) == PLAINROOT_CORE_FS_OK;
}

inline bool wait_for_running(
    plainroot_core_fs_async_request* request,
    std::chrono::seconds timeout = std::chrono::seconds(5)) {
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  while (std::chrono::steady_clock::now() < deadline) {
    RequestState state{};
    Result result{};
    if (!get_status(request, state, result)) return false;
    if (state == PLAINROOT_CORE_FS_ASYNC_RUNNING) return true;
    if (state == PLAINROOT_CORE_FS_ASYNC_COMPLETED) return false;
    std::this_thread::yield();
  }
  return false;
}

inline bool dispatch_until(plainroot_core_fs_async_executor* executor,
                           std::span<Completion*> completions) {
  const int notification_fd =
      plainroot_core_fs_async_executor_notification_fd_v1(executor);
  const auto deadline = std::chrono::steady_clock::now() +
                        std::chrono::seconds(10);
  for (;;) {
    bool all_done = true;
    for (const Completion* item : completions)
      all_done = all_done && item->calls == 1;
    if (all_done) return true;
    if (std::chrono::steady_clock::now() >= deadline) return false;

    pollfd descriptor{notification_fd, POLLIN, 0};
    const int polled = poll(&descriptor, 1, 1000);
    if (polled < 0) return false;
    if (polled == 0) continue;
    size_t dispatched = 0;
    if (plainroot_core_fs_async_executor_dispatch_v1(executor, 0,
                                                     &dispatched) !=
        PLAINROOT_CORE_FS_OK)
      return false;
  }
}

inline bool submit_stat(plainroot_core_fs_async_executor* executor,
                        const std::string& path, Completion& context,
                        plainroot_core_fs_async_request** request) {
  auto native_path = make_path(path);
  return plainroot_core_fs_async_stat_v1(
             executor, &native_path, 0, completed, &context, request) ==
         PLAINROOT_CORE_FS_OK;
}

inline bool verify_terminal(const Completion& context, Result expected) {
  return context.calls == 1 && context.result == expected &&
         context.native_error == 0 && context.owner_thread &&
         context.output_ok;
}

inline bool create_large_file(const std::filesystem::path& path, off_t size) {
  const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC,
                      0600);
  if (fd < 0) return false;
  const bool sized = ftruncate(fd, size) == 0;
  const bool closed = close(fd) == 0;
  return sized && closed;
}

}  // namespace plainroot::core::filesystem::test_support

#endif
