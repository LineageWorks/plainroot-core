#include <plainroot/core/filesystem.h>

#include "filesystem_internal.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <cstring>
#include <new>
#include <string>
#include <thread>

#include <sys/inotify.h>
#include <unistd.h>

namespace {

using plainroot::core::filesystem::detail::clear_error_output;
using plainroot::core::filesystem::detail::result_from_errno;
using plainroot::core::filesystem::detail::set_error;
using plainroot::core::filesystem::detail::valid_error_output;
using plainroot::core::filesystem::detail::valid_path;
using plainroot::core::filesystem::detail::valid_size;

constexpr size_t kEventBufferSize = 64 * 1024;
constexpr uint32_t kEventMask = IN_ATTRIB | IN_CLOSE_WRITE | IN_CREATE |
                                IN_DELETE | IN_DELETE_SELF | IN_MODIFY |
                                IN_MOVE_SELF | IN_MOVED_FROM | IN_MOVED_TO |
                                IN_UNMOUNT | IN_ONLYDIR | IN_EXCL_UNLINK;

std::atomic<uint32_t> active_watchers{0};

bool acquire_watcher_slot() {
  uint32_t active = active_watchers.load(std::memory_order_relaxed);
  while (active < PLAINROOT_CORE_FS_WATCH_MAX_ACTIVE) {
    if (active_watchers.compare_exchange_weak(
            active, active + 1, std::memory_order_acq_rel,
            std::memory_order_relaxed))
      return true;
  }
  return false;
}

plainroot_core_fs_result_v1 exception_result() {
  try {
    throw;
  } catch (const std::bad_alloc&) {
    return PLAINROOT_CORE_FS_OUT_OF_MEMORY;
  } catch (...) {
    return PLAINROOT_CORE_FS_IO_ERROR;
  }
}

plainroot_core_fs_result_v1 watch_error_result(int error) {
  if (error == EMFILE || error == ENFILE || error == ENOSPC)
    return PLAINROOT_CORE_FS_BUSY;
  return result_from_errno(error);
}

bool split_file_path(const std::string& path, std::string& parent,
                     std::string& basename) {
  const size_t slash = path.find_last_of('/');
  if (slash == std::string::npos) {
    parent = ".";
    basename = path;
  } else {
    parent = slash == 0 ? "/" : path.substr(0, slash);
    basename = path.substr(slash + 1);
  }
  return !basename.empty() && basename != "." && basename != "..";
}

plainroot_core_fs_result_v1 create_watcher(
    const plainroot_core_fs_path_v1* path, bool watch_file,
    plainroot_core_fs_watcher** output,
    plainroot_core_fs_error_v1* error);

}  // namespace

struct plainroot_core_fs_watcher {
  ~plainroot_core_fs_watcher() {
    if (notification_fd >= 0) close(notification_fd);
    if (slot_reserved)
      active_watchers.fetch_sub(1, std::memory_order_acq_rel);
  }

  int notification_fd = -1;
  int watch_descriptor = -1;
  std::thread::id owner_thread;
  std::string basename;
  bool file_watch = false;
  bool root_unavailable = false;
  bool dispatching = false;
  bool slot_reserved = false;
  alignas(inotify_event) std::array<unsigned char, kEventBufferSize> buffer{};
};

namespace {

plainroot_core_fs_result_v1 create_watcher(
    const plainroot_core_fs_path_v1* path, bool watch_file,
    plainroot_core_fs_watcher** output,
    plainroot_core_fs_error_v1* error) {
  clear_error_output(error);
  if (output != nullptr) *output = nullptr;
  if (output == nullptr || !valid_path(path) || !valid_error_output(error))
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  if (path->size > PLAINROOT_CORE_FS_WATCH_MAX_PATH_BYTES)
    return PLAINROOT_CORE_FS_TOO_LARGE;

  try {
    auto watcher = std::make_unique<plainroot_core_fs_watcher>();
    if (!acquire_watcher_slot()) return PLAINROOT_CORE_FS_BUSY;
    watcher->slot_reserved = true;
    watcher->owner_thread = std::this_thread::get_id();
    watcher->file_watch = watch_file;

    std::string watched_path(path->data, path->size);
    if (watch_file) {
      std::string parent;
      if (!split_file_path(watched_path, parent, watcher->basename))
        return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
      watched_path = std::move(parent);
    }

    watcher->notification_fd = inotify_init1(IN_CLOEXEC | IN_NONBLOCK);
    if (watcher->notification_fd < 0) {
      const int failure = errno;
      set_error(error, failure);
      return watch_error_result(failure);
    }

    watcher->watch_descriptor =
        inotify_add_watch(watcher->notification_fd, watched_path.c_str(),
                          kEventMask);
    if (watcher->watch_descriptor < 0) {
      const int failure = errno;
      set_error(error, failure);
      return watch_error_result(failure);
    }

    *output = watcher.release();
    return PLAINROOT_CORE_FS_OK;
  } catch (...) {
    return exception_result();
  }
}

bool event_name(const inotify_event* event, const char*& name,
                size_t& name_size) {
  name = nullptr;
  name_size = 0;
  if (event->len == 0) return true;
  const void* terminator = std::memchr(event->name, '\0', event->len);
  if (terminator == nullptr) return false;
  name = event->name;
  name_size = static_cast<const char*>(terminator) - event->name;
  return true;
}

bool matching_event(const plainroot_core_fs_watcher* watcher,
                    const inotify_event* event, const char* name,
                    size_t name_size,
                    plainroot_core_fs_watch_event_kind_v1& kind) {
  if ((event->mask & (IN_DELETE_SELF | IN_MOVE_SELF | IN_UNMOUNT |
                      IN_IGNORED)) != 0) {
    if (watcher->root_unavailable) return false;
    kind = PLAINROOT_CORE_FS_WATCH_ROOT_UNAVAILABLE;
    return true;
  }
  if ((event->mask & IN_Q_OVERFLOW) != 0) {
    kind = PLAINROOT_CORE_FS_WATCH_RESCAN_REQUIRED;
    return true;
  }
  if (watcher->root_unavailable || name == nullptr) return false;
  if (watcher->file_watch &&
      (watcher->basename.size() != name_size ||
       std::memcmp(watcher->basename.data(), name, name_size) != 0))
    return false;

  if ((event->mask & (IN_MOVED_FROM | IN_MOVED_TO)) != 0)
    kind = PLAINROOT_CORE_FS_WATCH_RENAMED;
  else if ((event->mask & IN_CREATE) != 0)
    kind = PLAINROOT_CORE_FS_WATCH_CREATED;
  else if ((event->mask & IN_DELETE) != 0)
    kind = PLAINROOT_CORE_FS_WATCH_REMOVED;
  else if ((event->mask & IN_ATTRIB) != 0)
    kind = PLAINROOT_CORE_FS_WATCH_ATTRIBUTES_CHANGED;
  else if ((event->mask & (IN_MODIFY | IN_CLOSE_WRITE)) != 0)
    kind = PLAINROOT_CORE_FS_WATCH_MODIFIED;
  else
    return false;
  return true;
}

}  // namespace

extern "C" plainroot_core_fs_result_v1
plainroot_core_fs_watcher_watch_directory_v1(
    const plainroot_core_fs_path_v1* path,
    plainroot_core_fs_watcher** output,
    plainroot_core_fs_error_v1* error) {
  return create_watcher(path, false, output, error);
}

extern "C" plainroot_core_fs_result_v1
plainroot_core_fs_watcher_watch_file_v1(
    const plainroot_core_fs_path_v1* path,
    plainroot_core_fs_watcher** output,
    plainroot_core_fs_error_v1* error) {
  return create_watcher(path, true, output, error);
}

extern "C" int plainroot_core_fs_watcher_notification_fd_v1(
    const plainroot_core_fs_watcher* watcher) {
  return watcher == nullptr ? -1 : watcher->notification_fd;
}

extern "C" plainroot_core_fs_result_v1
plainroot_core_fs_watcher_dispatch_v1(
    plainroot_core_fs_watcher* watcher, size_t maximum_events,
    plainroot_core_fs_watch_callback_v1 callback, void* user_data,
    size_t* dispatched, plainroot_core_fs_error_v1* error) {
  clear_error_output(error);
  if (dispatched != nullptr) *dispatched = 0;
  if (watcher == nullptr || callback == nullptr || dispatched == nullptr ||
      !valid_error_output(error) || maximum_events >
                                          PLAINROOT_CORE_FS_WATCH_MAX_EVENTS)
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  if (std::this_thread::get_id() != watcher->owner_thread)
    return PLAINROOT_CORE_FS_WRONG_THREAD;
  if (watcher->dispatching) return PLAINROOT_CORE_FS_BUSY;

  const size_t limit = maximum_events == 0
                           ? PLAINROOT_CORE_FS_WATCH_DEFAULT_MAX_EVENTS
                           : maximum_events;
  watcher->dispatching = true;
  size_t count = 0;
  size_t buffer_size = 0;
  size_t buffer_offset = 0;
  while (count < limit) {
    if (buffer_offset == buffer_size) {
      buffer_offset = 0;
      buffer_size = 0;
      // Leave events beyond this dispatch budget on the pollable inotify fd.
      // EINVAL means the first record did not fit. Growing by at most one
      // header per remaining slot still fits at most that many whole records.
      const size_t step = (limit - count) * sizeof(inotify_event);
      size_t capacity = std::min(step, watcher->buffer.size());
      ssize_t bytes_read;
      for (;;) {
        bytes_read = read(watcher->notification_fd, watcher->buffer.data(),
                          capacity);
        if (bytes_read >= 0) break;
        if (errno == EINTR) continue;
        if (errno != EINVAL || capacity == watcher->buffer.size()) break;
        capacity = std::min(capacity + step, watcher->buffer.size());
      }
      if (bytes_read < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
      if (bytes_read < 0) {
        const int failure = errno;
        set_error(error, failure);
        watcher->dispatching = false;
        return result_from_errno(failure);
      }
      if (bytes_read == 0) {
        set_error(error, EIO);
        watcher->dispatching = false;
        return PLAINROOT_CORE_FS_IO_ERROR;
      }
      buffer_size = static_cast<size_t>(bytes_read);
    }

    const size_t remaining = buffer_size - buffer_offset;
    if (remaining < sizeof(inotify_event)) {
      set_error(error, EIO);
      watcher->dispatching = false;
      return PLAINROOT_CORE_FS_IO_ERROR;
    }
    const auto* event = reinterpret_cast<const inotify_event*>(
        watcher->buffer.data() + buffer_offset);
    if (event->len > remaining - sizeof(inotify_event) ||
        (event->wd != watcher->watch_descriptor &&
         (event->mask & IN_Q_OVERFLOW) == 0)) {
      set_error(error, EIO);
      watcher->dispatching = false;
      return PLAINROOT_CORE_FS_IO_ERROR;
    }
    const size_t event_size = sizeof(inotify_event) + event->len;
    buffer_offset += event_size;

    const char* name = nullptr;
    size_t name_size = 0;
    if (!event_name(event, name, name_size)) {
      set_error(error, EIO);
      watcher->dispatching = false;
      return PLAINROOT_CORE_FS_IO_ERROR;
    }
    plainroot_core_fs_watch_event_kind_v1 kind{};
    if (!matching_event(watcher, event, name, name_size, kind)) continue;
    if (kind == PLAINROOT_CORE_FS_WATCH_ROOT_UNAVAILABLE)
      watcher->root_unavailable = true;

    plainroot_core_fs_watch_event_v1 public_event{};
    public_event.struct_size = sizeof(public_event);
    public_event.kind = kind;
    if (kind != PLAINROOT_CORE_FS_WATCH_ROOT_UNAVAILABLE &&
        kind != PLAINROOT_CORE_FS_WATCH_RESCAN_REQUIRED) {
      public_event.name = name;
      public_event.name_size = name_size;
    }
    try {
      callback(&public_event, user_data);
    } catch (...) {
      // Consumer callbacks must not escape through the C API.
    }
    ++count;
  }
  watcher->dispatching = false;
  *dispatched = count;
  return PLAINROOT_CORE_FS_OK;
}

extern "C" plainroot_core_fs_result_v1
plainroot_core_fs_watcher_release_v1(plainroot_core_fs_watcher* watcher) {
  if (watcher == nullptr) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  if (std::this_thread::get_id() != watcher->owner_thread)
    return PLAINROOT_CORE_FS_WRONG_THREAD;
  if (watcher->dispatching) return PLAINROOT_CORE_FS_BUSY;
  delete watcher;
  return PLAINROOT_CORE_FS_OK;
}
