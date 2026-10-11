# plainroot-core

`plainroot-core` provides shared process utilities. Its initial 0.1 API is a
versioned C logging interface with a thin C++ wrapper. The first private
backend adapter uses spdlog and writes synchronously to stderr; public headers
do not expose spdlog types.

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

Consumers use the `plainroot-core` Meson/pkg-config dependency and include
`<plainroot/core/log.h>` from C or `<plainroot/core/log.hpp>` from C++.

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
