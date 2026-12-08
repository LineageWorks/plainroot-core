/**
 * @file
 * @brief C++ ownership wrappers for asynchronous filesystem executors and requests.
 *
 * Poll the executor's borrowed notification descriptor and dispatch on its
 * creating thread. Retain a request before keeping a handle borrowed by a
 * completion callback.
 */

#ifndef PLAINROOT_CORE_FILESYSTEM_ASYNC_HPP
#define PLAINROOT_CORE_FILESYSTEM_ASYNC_HPP

#include <plainroot/core/filesystem.hpp>

#include <functional>
#include <memory>
#include <new>
#include <thread>
#include <utility>

namespace plainroot::core::filesystem {

class AsyncRequest {
 public:
  AsyncRequest() = default;
  ~AsyncRequest() { reset(); }
  AsyncRequest(const AsyncRequest&) = delete;
  AsyncRequest& operator=(const AsyncRequest&) = delete;

  AsyncRequest(AsyncRequest&& other) noexcept
      : handle_(std::exchange(other.handle_, nullptr)) {}

  AsyncRequest& operator=(AsyncRequest&& other) noexcept {
    if (this != &other) {
      reset();
      handle_ = std::exchange(other.handle_, nullptr);
    }
    return *this;
  }

  Result status(plainroot_core_fs_async_request_state_v1& state,
                Result& operation_result,
                int32_t* native_error = nullptr) const {
    return plainroot_core_fs_async_request_get_status_v1(
        handle_, &state, &operation_result, native_error);
  }

  Result cancel() {
    return plainroot_core_fs_async_request_cancel_v1(handle_);
  }

  Result take_buffer(Buffer& output) {
    plainroot_core_fs_buffer* buffer = nullptr;
    const Result result =
        plainroot_core_fs_async_request_take_buffer_v1(handle_, &buffer);
    if (result == PLAINROOT_CORE_FS_OK) {
      output.reset();
      output.handle_ = buffer;
    }
    return result;
  }

  Result metadata(Metadata& output) const {
    plainroot_core_fs_metadata_v1 value{};
    value.struct_size = sizeof(value);
    const Result result =
        plainroot_core_fs_async_request_get_metadata_v1(handle_, &value);
    if (result == PLAINROOT_CORE_FS_OK)
      output = {value.kind, value.permissions, value.size_bytes,
                value.modified_unix_seconds, value.modified_nanoseconds};
    return result;
  }

  Result take_listing(DirectoryListing& output) {
    plainroot_core_fs_listing* listing = nullptr;
    const Result result =
        plainroot_core_fs_async_request_take_listing_v1(handle_, &listing);
    if (result == PLAINROOT_CORE_FS_OK) {
      output.reset();
      output.handle_ = listing;
    }
    return result;
  }

  AsyncRequest retain() const { return AsyncRequest(handle_, true); }

  explicit operator bool() const { return handle_ != nullptr; }

 private:
  explicit AsyncRequest(plainroot_core_fs_async_request* handle, bool retain)
      : handle_(handle) {
    if (retain) plainroot_core_fs_async_request_retain_v1(handle_);
  }

  void reset() {
    plainroot_core_fs_async_request_release_v1(handle_);
    handle_ = nullptr;
  }

  plainroot_core_fs_async_request* handle_ = nullptr;
  friend class AsyncExecutor;
};

using AsyncCompletion =
    std::function<void(AsyncRequest&, Result, int32_t native_error)>;

/* AsyncExecutor is thread-affine. Dispatch, shutdown, close, and destruction
 * belong on the thread that created it. The executor must outlive dispatch and
 * its completion callbacks. Recursive dispatch or close from a callback
 * returns BUSY; finish teardown after dispatch returns. Destruction shuts down
 * and dispatches accepted request completions before releasing the executor. */
class AsyncExecutor {
 public:
  AsyncExecutor() : owner_thread_(std::this_thread::get_id()) {}
  ~AsyncExecutor() { close(); }
  AsyncExecutor(const AsyncExecutor&) = delete;
  AsyncExecutor& operator=(const AsyncExecutor&) = delete;
  AsyncExecutor(AsyncExecutor&&) = delete;
  AsyncExecutor& operator=(AsyncExecutor&&) = delete;

  static Result create(
      const plainroot_core_fs_async_executor_options_v1* options,
      AsyncExecutor& output,
      plainroot_core_fs_async_wakeup_fn_v1 wakeup = nullptr,
      void* wakeup_user_data = nullptr, int32_t* native_error = nullptr) {
    if (output.handle_ != nullptr) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
    if (output.owner_thread_ != std::this_thread::get_id())
      return PLAINROOT_CORE_FS_WRONG_THREAD;
    return plainroot_core_fs_async_executor_create_v1(
        options, wakeup, wakeup_user_data, &output.handle_, native_error);
  }

  int notification_fd() const {
    return plainroot_core_fs_async_executor_notification_fd_v1(handle_);
  }

  Result dispatch(size_t maximum_completions = 0,
                  size_t* dispatched = nullptr) {
    if (handle_ == nullptr) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
    size_t local_dispatched = 0;
    return plainroot_core_fs_async_executor_dispatch_v1(
        handle_, maximum_completions,
        dispatched == nullptr ? &local_dispatched : dispatched);
  }

  Result shutdown() {
    if (handle_ == nullptr) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
    if (owner_thread_ != std::this_thread::get_id())
      return PLAINROOT_CORE_FS_WRONG_THREAD;
    return plainroot_core_fs_async_executor_shutdown_v1(handle_);
  }

  Result close() {
    if (handle_ == nullptr) return PLAINROOT_CORE_FS_OK;
    if (owner_thread_ != std::this_thread::get_id())
      return PLAINROOT_CORE_FS_WRONG_THREAD;
    const Result stop_result = shutdown();
    if (stop_result != PLAINROOT_CORE_FS_OK) return stop_result;
    for (;;) {
      size_t dispatched = 0;
      const Result dispatch_result = dispatch(0, &dispatched);
      if (dispatch_result != PLAINROOT_CORE_FS_OK) return dispatch_result;
      if (dispatched == 0) break;
    }
    const Result release_result =
        plainroot_core_fs_async_executor_release_v1(handle_);
    if (release_result == PLAINROOT_CORE_FS_OK) handle_ = nullptr;
    return release_result;
  }

  Result read_bytes(std::string_view path, AsyncRequest& output,
                    ReadOptions options = {},
                    AsyncCompletion completion = {}) {
    plainroot_core_fs_path_v1 native_path{};
    if (!make_path(path, native_path))
      return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
    plainroot_core_fs_read_options_v1 native_options{};
    native_options.struct_size = sizeof(native_options);
    native_options.maximum_bytes =
        options.maximum_bytes == PLAINROOT_CORE_FS_DEFAULT_MAX_READ_BYTES
            ? 0
            : options.maximum_bytes;
    return submit(output, std::move(completion), [&](auto callback, auto data,
                                                    auto* request) {
      return plainroot_core_fs_async_read_bytes_v1(
          handle_, &native_path, &native_options, callback, data, request);
    });
  }

  Result read_utf8(std::string_view path, AsyncRequest& output,
                   ReadOptions options = {},
                   AsyncCompletion completion = {}) {
    plainroot_core_fs_path_v1 native_path{};
    if (!make_path(path, native_path))
      return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
    plainroot_core_fs_read_options_v1 native_options{};
    native_options.struct_size = sizeof(native_options);
    native_options.maximum_bytes =
        options.maximum_bytes == PLAINROOT_CORE_FS_DEFAULT_MAX_READ_BYTES
            ? 0
            : options.maximum_bytes;
    return submit(output, std::move(completion), [&](auto callback, auto data,
                                                    auto* request) {
      return plainroot_core_fs_async_read_utf8_v1(
          handle_, &native_path, &native_options, callback, data, request);
    });
  }

  Result write_bytes(std::string_view path,
                     std::span<const std::byte> contents,
                     AsyncRequest& output, WriteOptions options = {},
                     AsyncCompletion completion = {}) {
    plainroot_core_fs_path_v1 native_path{};
    if (!make_path(path, native_path))
      return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
    const auto native_options = make_write_options(options);
    return submit(output, std::move(completion), [&](auto callback, auto data,
                                                    auto* request) {
      return plainroot_core_fs_async_write_bytes_v1(
          handle_, &native_path, contents.data(), contents.size(),
          &native_options, callback, data, request);
    });
  }

  Result write_utf8(std::string_view path, std::string_view contents,
                    AsyncRequest& output, WriteOptions options = {},
                    AsyncCompletion completion = {}) {
    plainroot_core_fs_path_v1 native_path{};
    if (!make_path(path, native_path))
      return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
    const auto native_options = make_write_options(options);
    return submit(output, std::move(completion), [&](auto callback, auto data,
                                                    auto* request) {
      return plainroot_core_fs_async_write_utf8_v1(
          handle_, &native_path, contents.data(), contents.size(),
          &native_options, callback, data, request);
    });
  }

  Result stat(std::string_view path, AsyncRequest& output,
              bool follow_symlinks = false,
              AsyncCompletion completion = {}) {
    plainroot_core_fs_path_v1 native_path{};
    if (!make_path(path, native_path))
      return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
    return submit(output, std::move(completion), [&](auto callback, auto data,
                                                    auto* request) {
      return plainroot_core_fs_async_stat_v1(
          handle_, &native_path,
          follow_symlinks ? PLAINROOT_CORE_FS_STAT_FOLLOW_SYMLINKS : 0,
          callback, data, request);
    });
  }

  Result list_directory(std::string_view path, AsyncRequest& output,
                        AsyncCompletion completion = {}) {
    plainroot_core_fs_path_v1 native_path{};
    if (!make_path(path, native_path))
      return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
    return submit(output, std::move(completion), [&](auto callback, auto data,
                                                    auto* request) {
      return plainroot_core_fs_async_list_directory_v1(
          handle_, &native_path, callback, data, request);
    });
  }

  Result create_directory(std::string_view path, AsyncRequest& output,
                          AsyncCompletion completion = {}) {
    plainroot_core_fs_path_v1 native_path{};
    if (!make_path(path, native_path))
      return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
    return submit(output, std::move(completion), [&](auto callback, auto data,
                                                    auto* request) {
      return plainroot_core_fs_async_create_directory_v1(
          handle_, &native_path, callback, data, request);
    });
  }

 private:
  struct CompletionHolder {
    explicit CompletionHolder(AsyncCompletion value)
        : completion(std::move(value)) {}
    AsyncCompletion completion;
  };

  static void dispatch_completion(plainroot_core_fs_async_request* handle,
                                  Result result, int32_t native_error,
                                  void* opaque) {
    std::unique_ptr<CompletionHolder> holder(
        static_cast<CompletionHolder*>(opaque));
    if (!holder->completion) return;
    AsyncRequest request(handle, true);
    try {
      holder->completion(request, result, native_error);
    } catch (...) {
      // Consumer callbacks must not escape through the C API.
    }
  }

  template <typename SubmitFunction>
  Result submit(AsyncRequest& output, AsyncCompletion completion,
                SubmitFunction&& submit_function) {
    if (handle_ == nullptr) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
    if (owner_thread_ != std::this_thread::get_id())
      return PLAINROOT_CORE_FS_WRONG_THREAD;
    auto* holder = new (std::nothrow)
        CompletionHolder(std::move(completion));
    if (holder == nullptr) return PLAINROOT_CORE_FS_OUT_OF_MEMORY;
    plainroot_core_fs_async_request* request = nullptr;
    const Result result = submit_function(dispatch_completion, holder, &request);
    if (result != PLAINROOT_CORE_FS_OK) {
      delete holder;
      return result;
    }
    output.reset();
    output.handle_ = request;
    return PLAINROOT_CORE_FS_OK;
  }

  static plainroot_core_fs_write_options_v1 make_write_options(
      WriteOptions options) {
    plainroot_core_fs_write_options_v1 native{};
    native.struct_size = sizeof(native);
    native.flags = options.flags;
    native.file_mode = options.file_mode;
    return native;
  }

  plainroot_core_fs_async_executor* handle_ = nullptr;
  std::thread::id owner_thread_;
};

}  // namespace plainroot::core::filesystem

#endif
