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
`<plainroot/core/log.h>` and `<plainroot/core/datetime.h>` from C, or
`<plainroot/core/log.hpp>` and `<plainroot/core/datetime.hpp>` from C++.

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
