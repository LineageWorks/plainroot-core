# plainroot-core

`plainroot-core` provides shared process utilities. Its versioned C APIs have
thin C++ wrappers. The logging backend adapter uses spdlog and writes
synchronously to stderr; public headers do not expose spdlog types. The
date/time API provides wall-clock instants, a monotonic clock, civil date/time
values, and timezone conversion without locale-specific formatting.

Applications configure logging once during startup with their application
name and minimum severity. Libraries use the process logger with a stable
component name and up to 64 typed fields per record. Field keys are stable
ASCII identifiers; string values and messages are escaped to keep each record
on one line. Applications should stop logging worker activity before calling
shutdown. Calls from real-time callbacks should be avoided.

The spdlog backend is built in header-only mode because the system package may
provide a static archive without position-independent code. This dependency is
private to the library and does not appear in the consumer pkg-config link
requirements. The backend boundary remains private; ABI v1 does not load
backends dynamically.

## Build

```sh
meson setup builddir --prefix=/usr
meson compile -C builddir
meson test -C builddir --print-errorlogs
meson install -C builddir
```

Consumers use the `plainroot-core` Meson/pkg-config dependency. Include
`<plainroot/core/log.h>`, `<plainroot/core/datetime.h>`, and
`<plainroot/core/filesystem.h>` from C, or their `.hpp` counterparts from C++.

## Filesystem API

The filesystem API is a focused shared utility for owned file buffers, safe
whole-file replacement, metadata, directory creation, and nonrecursive
directory listing. It uses native path bytes rather than assuming filenames
are UTF-8. Text operations validate UTF-8 but preserve the original bytes,
including line endings, BOMs, and embedded NULs. Whole-file reads are capped at
64 MiB by default; callers can choose a different explicit limit.

Writes create a unique temporary file beside the destination and rename it
into place. The default rejects a final symlink instead of following it. The
optional durable mode syncs the file and then its parent directory; if the
rename succeeds but the directory sync fails, the API reports
`PLAINROOT_CORE_FS_COMMITTED_NOT_DURABLE` because the new contents are already
visible. Atomic replacement changes the inode and does not promise to preserve
ownership, ACLs, extended attributes, or hard links. Existing permission bits
can be retained with `PLAINROOT_CORE_FS_WRITE_PRESERVE_PERMISSIONS`. New files
are private (`0600`) by default; a caller can request explicit permission bits
with `file_mode`. Temporary files stay private while their contents are being
written.

### C++ example

```cpp
#include <plainroot/core/filesystem.hpp>

plainroot::core::filesystem::Buffer contents;
auto result = plainroot::core::filesystem::read_utf8(
    "/home/user/.config/plainroot/settings.json", contents);
if (result == PLAINROOT_CORE_FS_OK) {
  // contents.text() is a view valid while contents remains alive.
}

plainroot::core::filesystem::WriteOptions write_options;
write_options.flags = PLAINROOT_CORE_FS_WRITE_PRESERVE_PERMISSIONS |
                      PLAINROOT_CORE_FS_WRITE_DURABLE;
result = plainroot::core::filesystem::write_utf8(
    "/home/user/.config/plainroot/settings.json", "{}\n", write_options);
```

Directory listing is one level deep, excludes `.` and `..`, and sorts names by
their native bytes. Entry type is a hint and may be unknown on filesystems that
do not report it. Recursive traversal, extension filtering, pagination, file
watchers, and asynchronous execution remain application policy or future
phases. The planned asynchronous API will use a bounded worker queue and caller
owned completion dispatch; toolkit consumers will route completion to the UI
thread through the toolkit's existing `application_post` API. Watchers will
deliver coalescible change hints, including an explicit rescan-required event
after backend overflow, rather than promising a complete event history.
The cross-project delivery plan is tracked in
[`plainroot-filesystem-roadmap.md`](https://github.com/LineageWorks/plainroot-docs/blob/main/plainroot-filesystem-roadmap.md).

### C++ date/time example

```cpp
#include <plainroot/core/datetime.hpp>

plainroot::core::datetime::Instant instant;
if (plainroot::core::datetime::now(instant) ==
    PLAINROOT_CORE_DATETIME_OK) {
  plainroot::core::datetime::TimeZone local_zone;
  if (plainroot::core::datetime::TimeZone::local(local_zone) ==
      PLAINROOT_CORE_DATETIME_OK) {
    plainroot::core::datetime::ZonedDateTime local;
    if (local_zone.to_local(instant, local) == PLAINROOT_CORE_DATETIME_OK) {
      // Use local.local.date and local.local.time as calendar fields.
    }
  }
}
```

The instant is POSIX time since the Unix epoch and excludes leap seconds.
Timezone conversion uses the system timezone database. A timezone handle keeps
the selected zone for its lifetime; request a new local-zone handle after a
system timezone change. Gaps caused by forward clock changes are reported as
nonexistent local times, while repeated times can be rejected or resolved to
the earlier or later instant. Locale-aware display formatting belongs in the
internationalization layer.

### C example

```c
#include <plainroot/core/log.h>

plainroot_log_config_v1 config = {0};
config.struct_size = sizeof(config);
config.minimum_level = PLAINROOT_LOG_LEVEL_INFO;
config.application_name = "plainroot-panel";
if (plainroot_log_configure_v1(&config, NULL, 0) != PLAINROOT_LOG_RESULT_OK) {
  /* Handle logger setup failure. */
}

plainroot_log_field_v1 field = {0};
field.struct_size = sizeof(field);
field.key = "output_id";
field.type = PLAINROOT_LOG_VALUE_UINT64;
field.value.uint64_value = 7;
plainroot_log_write_v1(PLAINROOT_LOG_LEVEL_INFO, "panel", "output connected",
                     &field, 1);
plainroot_log_shutdown_v1();
```

### C++ example

```cpp
#include <plainroot/core/log.hpp>

using namespace plainroot::core::logging;
std::string error;
if (configure({"plainroot-panel", PLAINROOT_LOG_LEVEL_INFO}, &error) !=
    PLAINROOT_LOG_RESULT_OK) {
  // Handle logger setup failure.
}
write(PLAINROOT_LOG_LEVEL_INFO, "window", "created application window");
flush();
shutdown();
```

The backend adapter is an internal implementation boundary. A later backend
can replace spdlog without changing the public logging API. The initial API
does not load adapters dynamically.

## License

Copyright © 2026 Alexei Nasra. This project is licensed under the GNU Lesser General Public License, version 3 or any later version. See [LICENSE](LICENSE) and [COPYING](COPYING).
