#include <plainroot/core/filesystem.h>
#include <plainroot/core/filesystem_watch.hpp>

#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

#include <poll.h>
#include <unistd.h>

namespace {

struct CapturedEvent {
  plainroot_core_fs_watch_event_kind_v1 kind;
  std::string name;
};

void capture_c_event(const plainroot_core_fs_watch_event_v1* event,
                     void* opaque) {
  auto& events = *static_cast<std::vector<CapturedEvent>*>(opaque);
  events.push_back({event->kind,
                    event->name == nullptr
                        ? std::string{}
                        : std::string(event->name, event->name_size)});
}

plainroot_core_fs_path_v1 make_path(const std::string& path) {
  plainroot_core_fs_path_v1 value{};
  value.struct_size = sizeof(value);
  value.data = path.data();
  value.size = path.size();
  return value;
}

bool has_event(const std::vector<CapturedEvent>& events,
               plainroot_core_fs_watch_event_kind_v1 kind,
               std::string_view name = {}) {
  for (const auto& event : events)
    if (event.kind == kind && event.name == name) return true;
  return false;
}

bool wait_for_c_event(plainroot_core_fs_watcher* watcher,
                      std::vector<CapturedEvent>& events,
                      plainroot_core_fs_watch_event_kind_v1 kind,
                      std::string_view name = {}) {
  pollfd descriptor{plainroot_core_fs_watcher_notification_fd_v1(watcher),
                    POLLIN, 0};
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(3);
  while (!has_event(events, kind, name) &&
         std::chrono::steady_clock::now() < deadline) {
    const int ready = poll(&descriptor, 1, 250);
    if (ready < 0) return false;
    if (ready == 0) continue;
    size_t dispatched = 0;
    if (plainroot_core_fs_watcher_dispatch_v1(
            watcher, 16, capture_c_event, &events, &dispatched, nullptr) !=
        PLAINROOT_CORE_FS_OK)
      return false;
  }
  return has_event(events, kind, name);
}

bool wait_for_cpp_event(plainroot::core::filesystem::Watcher& watcher,
                        std::vector<CapturedEvent>& events,
                        plainroot_core_fs_watch_event_kind_v1 kind,
                        std::string_view name = {}) {
  pollfd descriptor{watcher.notification_fd(), POLLIN, 0};
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(3);
  while (!has_event(events, kind, name) &&
         std::chrono::steady_clock::now() < deadline) {
    const int ready = poll(&descriptor, 1, 250);
    if (ready < 0) return false;
    if (ready == 0) continue;
    size_t dispatched = 0;
    const auto result = watcher.dispatch(
        [&](const plainroot::core::filesystem::WatchEvent& event) {
          const std::string name = event.name.empty()
                                       ? std::string{}
                                       : std::string(event.name.data(),
                                                     event.name.size());
          events.push_back({event.kind, name});
        },
        16, &dispatched);
    if (result != PLAINROOT_CORE_FS_OK) return false;
  }
  return has_event(events, kind, name);
}

bool drain_cpp_events(plainroot::core::filesystem::Watcher& watcher,
                      std::vector<CapturedEvent>& events) {
  for (;;) {
    size_t dispatched = 0;
    const auto result = watcher.dispatch(
        [&](const plainroot::core::filesystem::WatchEvent& event) {
          const std::string name = event.name.empty()
                                       ? std::string{}
                                       : std::string(event.name.data(),
                                                     event.name.size());
          events.push_back({event.kind, name});
        },
        0, &dispatched);
    if (result != PLAINROOT_CORE_FS_OK) return false;
    if (dispatched == 0) return true;
  }
}

bool write_text(const std::string& path, std::string_view text) {
  const auto native_path = make_path(path);
  plainroot_core_fs_write_options_v1 options{};
  options.struct_size = sizeof(options);
  return plainroot_core_fs_write_utf8_v1(
             &native_path, text.data(), text.size(), &options, nullptr) ==
         PLAINROOT_CORE_FS_OK;
}

bool test_queue_overflow() {
  std::ifstream queue_limit_file("/proc/sys/fs/inotify/max_queued_events");
  size_t queue_limit = 0;
  if (!(queue_limit_file >> queue_limit) || queue_limit == 0) {
    std::cerr << "cannot read inotify queue limit; overflow check skipped\n";
    return true;
  }
  constexpr size_t kMaximumTestEntries = 250000;
  if (queue_limit >= kMaximumTestEntries) {
    std::cerr << "inotify queue limit exceeds bounded test cap; overflow check skipped\n";
    return true;
  }

  char temporary_template[] = "/tmp/plainroot-core-overflow-XXXXXX";
  char* temporary_name = mkdtemp(temporary_template);
  if (temporary_name == nullptr) return false;
  const std::filesystem::path root(temporary_name);
  struct Cleanup {
    std::filesystem::path root;
    ~Cleanup() {
      std::error_code ignored;
      std::filesystem::remove_all(root, ignored);
    }
  } cleanup{root};

  plainroot::core::filesystem::Watcher watcher;
  int32_t native_error = 0;
  if (plainroot::core::filesystem::Watcher::watch_directory(
          root.native(), watcher, &native_error) != PLAINROOT_CORE_FS_OK)
    return false;

  // Unique names prevent inotify's identical-event coalescing from hiding
  // queue pressure. Deliberately do not dispatch until the queue overflows.
  const size_t entries_to_create = queue_limit + 32;
  for (size_t index = 0; index < entries_to_create; ++index) {
    const auto name = "entry-" + std::to_string(index);
    if (!std::filesystem::create_directory(root / name)) return false;
  }

  size_t overflow_events = 0;
  size_t dispatched_total = 0;
  const size_t maximum_dispatches =
      (queue_limit + PLAINROOT_CORE_FS_WATCH_MAX_EVENTS - 1) /
          PLAINROOT_CORE_FS_WATCH_MAX_EVENTS +
      4;
  for (size_t attempt = 0; attempt < maximum_dispatches; ++attempt) {
    size_t dispatched = 0;
    const auto result = watcher.dispatch(
        [&](const plainroot::core::filesystem::WatchEvent& event) {
          if (event.kind == PLAINROOT_CORE_FS_WATCH_RESCAN_REQUIRED)
            ++overflow_events;
        },
        PLAINROOT_CORE_FS_WATCH_MAX_EVENTS, &dispatched);
    if (result != PLAINROOT_CORE_FS_OK) return false;
    dispatched_total += dispatched;
    if (dispatched == 0) break;
  }

  if (watcher.release() != PLAINROOT_CORE_FS_OK) return false;
  if (overflow_events != 1) {
    std::cerr << "expected one overflow rescan event; got " << overflow_events
              << " after dispatching " << dispatched_total << " events\n";
    return false;
  }
  return true;
}

}  // namespace

int main() {
  char temporary_template[] = "/tmp/plainroot-core-watch-XXXXXX";
  char* temporary_name = mkdtemp(temporary_template);
  if (temporary_name == nullptr) return 1;
  const std::filesystem::path root(temporary_name);
  struct Cleanup {
    std::filesystem::path root;
    ~Cleanup() {
      std::error_code ignored;
      std::filesystem::remove_all(root, ignored);
    }
  } cleanup{root};

  const std::string root_path = root.native();
  const std::string basename = std::string("item-") + char(0xff);
  const std::string file_path = (root / basename).native();

  plainroot_core_fs_path_v1 missing_file = make_path(file_path);
  plainroot_core_fs_watcher* file_watcher = nullptr;
  plainroot_core_fs_error_v1 error{};
  error.struct_size = sizeof(error);
  if (plainroot_core_fs_watcher_watch_file_v1(
          &missing_file, &file_watcher, &error) != PLAINROOT_CORE_FS_OK ||
      file_watcher == nullptr ||
      plainroot_core_fs_watcher_notification_fd_v1(file_watcher) < 0)
    return 2;

  plainroot::core::filesystem::Watcher directory_watcher;
  int32_t native_error = 0;
  if (plainroot::core::filesystem::Watcher::watch_directory(
          root_path, directory_watcher, &native_error) != PLAINROOT_CORE_FS_OK ||
      !directory_watcher || directory_watcher.notification_fd() < 0)
    return 3;

  std::vector<CapturedEvent> file_events;
  std::vector<CapturedEvent> directory_events;
  if (!write_text(file_path, "first contents")) return 4;
  if (!wait_for_c_event(file_watcher, file_events,
                        PLAINROOT_CORE_FS_WATCH_RENAMED, basename))
    return 5;
  if (!wait_for_cpp_event(directory_watcher, directory_events,
                          PLAINROOT_CORE_FS_WATCH_RENAMED, basename))
    return 6;

  const std::string nested = (root / "nested").native();
  if (!std::filesystem::create_directory(nested)) return 7;
  if (!wait_for_cpp_event(directory_watcher, directory_events,
                          PLAINROOT_CORE_FS_WATCH_CREATED, "nested"))
    return 8;
  if (!drain_cpp_events(directory_watcher, directory_events)) return 9;

  const std::string nested_file =
      (std::filesystem::path(nested) / "child").native();
  if (!write_text(nested_file, "not recursive")) return 10;
  pollfd descriptor{directory_watcher.notification_fd(), POLLIN, 0};
  if (poll(&descriptor, 1, 100) != 0) return 11;

  // Queue both hints before the first dispatch; no further writes wake poll.
  const std::array<std::string, 2> names{std::string(240, 'a'), "short"};
  for (const auto& name : names)
    if (!std::filesystem::create_directory(root / name)) return 18;
  for (const auto& name : names) {
    if (poll(&descriptor, 1, 250) != 1) return 19;
    size_t dispatched = 0;
    std::string observed;
    if (directory_watcher.dispatch(
            [&](const auto& event) { observed = event.name; }, 1,
            &dispatched) != PLAINROOT_CORE_FS_OK ||
        dispatched != 1 || observed != name)
      return 20;
  }
  if (poll(&descriptor, 1, 0) != 0) return 21;

  std::error_code remove_error;
  std::filesystem::remove_all(root, remove_error);
  if (remove_error) return 12;
  if (!wait_for_c_event(file_watcher, file_events,
                        PLAINROOT_CORE_FS_WATCH_ROOT_UNAVAILABLE))
    return 13;
  if (!wait_for_cpp_event(directory_watcher, directory_events,
                          PLAINROOT_CORE_FS_WATCH_ROOT_UNAVAILABLE))
    return 14;

  if (plainroot_core_fs_watcher_release_v1(file_watcher) !=
          PLAINROOT_CORE_FS_OK ||
      directory_watcher.release() != PLAINROOT_CORE_FS_OK)
    return 15;

  std::string missing_directory = (root / "missing").native();
  plainroot_core_fs_path_v1 missing_path = make_path(missing_directory);
  plainroot_core_fs_watcher* invalid_watcher = nullptr;
  if (plainroot_core_fs_watcher_watch_directory_v1(
          &missing_path, &invalid_watcher, &error) !=
          PLAINROOT_CORE_FS_NOT_FOUND ||
      invalid_watcher != nullptr || error.native_code == 0)
    return 16;

  if (!test_queue_overflow()) return 17;

  return 0;
}
