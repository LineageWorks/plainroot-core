/**
 * @file
 * @brief C++ directory and file change watches and their event values.
 *
 * Poll the borrowed notification descriptor and dispatch on the creating
 * thread. Event names are native path bytes borrowed only during the
 * callback. Use change events as hints and refresh the affected data.
 */

#ifndef PLAINROOT_CORE_FILESYSTEM_WATCH_HPP
#define PLAINROOT_CORE_FILESYSTEM_WATCH_HPP

#include <plainroot/core/filesystem.hpp>

#include <functional>
#include <string_view>
#include <thread>
#include <utility>

namespace plainroot::core::filesystem {

using WatchEventKind = plainroot_core_fs_watch_event_kind_v1;

struct WatchEvent {
  WatchEventKind kind = PLAINROOT_CORE_FS_WATCH_MODIFIED;
  /* Native filename bytes, borrowed only for the duration of dispatch. */
  std::string_view name;
};

using WatchCompletion = std::function<void(const WatchEvent&)>;

/* A watcher observes one directory, or one file through its parent/name
 * relationship. Dispatch and destruction are bound to the creating thread.
 * The pollable notification fd is borrowed; consume it with dispatch(). */
class Watcher {
 public:
  Watcher() : owner_thread_(std::this_thread::get_id()) {}
  ~Watcher() { release(); }
  Watcher(const Watcher&) = delete;
  Watcher& operator=(const Watcher&) = delete;
  Watcher(Watcher&&) = delete;
  Watcher& operator=(Watcher&&) = delete;

  static Result watch_directory(std::string_view path, Watcher& output,
                                int32_t* native_error = nullptr) {
    return create(path, output, native_error,
                  plainroot_core_fs_watcher_watch_directory_v1);
  }

  static Result watch_file(std::string_view path, Watcher& output,
                           int32_t* native_error = nullptr) {
    return create(path, output, native_error,
                  plainroot_core_fs_watcher_watch_file_v1);
  }

  int notification_fd() const {
    return plainroot_core_fs_watcher_notification_fd_v1(handle_);
  }

  Result dispatch(const WatchCompletion& completion,
                  size_t maximum_events = 0, size_t* dispatched = nullptr,
                  int32_t* native_error = nullptr) {
    if (handle_ == nullptr) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
    if (owner_thread_ != std::this_thread::get_id())
      return PLAINROOT_CORE_FS_WRONG_THREAD;
    if (native_error != nullptr) *native_error = 0;
    size_t local_dispatched = 0;
    DispatchContext context{&completion};
    plainroot_core_fs_error_v1 error{};
    error.struct_size = sizeof(error);
    const Result result = plainroot_core_fs_watcher_dispatch_v1(
        handle_, maximum_events, dispatch_event, &context,
        dispatched == nullptr ? &local_dispatched : dispatched, &error);
    if (native_error != nullptr) *native_error = error.native_code;
    return result;
  }

  Result release() {
    if (handle_ == nullptr) return PLAINROOT_CORE_FS_OK;
    if (owner_thread_ != std::this_thread::get_id())
      return PLAINROOT_CORE_FS_WRONG_THREAD;
    const Result result = plainroot_core_fs_watcher_release_v1(handle_);
    if (result == PLAINROOT_CORE_FS_OK) handle_ = nullptr;
    return result;
  }

  explicit operator bool() const { return handle_ != nullptr; }

 private:
  using CreateFunction = plainroot_core_fs_result_v1 (*) (
      const plainroot_core_fs_path_v1*, plainroot_core_fs_watcher**,
      plainroot_core_fs_error_v1*);

  struct DispatchContext {
    const WatchCompletion* completion;
  };

  static Result create(std::string_view path, Watcher& output,
                       int32_t* native_error, CreateFunction create_function) {
    if (native_error != nullptr) *native_error = 0;
    if (output.handle_ != nullptr) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
    if (output.owner_thread_ != std::this_thread::get_id())
      return PLAINROOT_CORE_FS_WRONG_THREAD;
    plainroot_core_fs_path_v1 native_path{};
    if (!make_path(path, native_path))
      return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
    plainroot_core_fs_error_v1 error{};
    error.struct_size = sizeof(error);
    const Result result =
        create_function(&native_path, &output.handle_, &error);
    if (native_error != nullptr) *native_error = error.native_code;
    return result;
  }

  static void dispatch_event(const plainroot_core_fs_watch_event_v1* event,
                             void* opaque) {
    auto& context = *static_cast<DispatchContext*>(opaque);
    if (context.completion == nullptr || !*context.completion) return;
    const WatchEvent value{
        event->kind,
        event->name == nullptr
            ? std::string_view{}
            : std::string_view(event->name, event->name_size)};
    (*context.completion)(value);
  }

  plainroot_core_fs_watcher* handle_ = nullptr;
  std::thread::id owner_thread_;
};

}  // namespace plainroot::core::filesystem

#endif
