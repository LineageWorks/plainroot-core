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
Path operations use `<plainroot/core/path.h>` and
`<plainroot/core/path.hpp>`.
The C++ asynchronous filesystem wrapper is
`<plainroot/core/filesystem_async.hpp>`, and the watcher wrapper is
`<plainroot/core/filesystem_watch.hpp>`. The streaming reader uses
`<plainroot/core/stream.h>` from C and `<plainroot/core/stream.hpp>` from C++.
Incremental atomic file writes use the C API in `filesystem.h` or the
move-only `<plainroot/core/filesystem_atomic_writer.hpp>` wrapper.

## Source languages

The `plainroot-source` library and pkg-config module provide filename, label,
and shebang detection and semantic syntax ranges through
`<plainroot/source/source.h>`. Consumers receive ordered UTF-8 byte ranges
independent of editor widgets and colors. The synchronous analyzer accepts up to
1 MiB per call, and consumers can stop the token stream from the callback.

Highlighting is available for C, C++, Meson, Bash, Python, Lua, Just, CSS,
Markdown, JSON, GLSL, XML, YAML, gettext, INI, Make, CMake, JavaScript,
and TypeScript. Consumers can
query availability with `plainroot_source_supports_highlighting_v1`. Detection
treats lowercase `.c` as C and `.C` or ambiguous `.h` as C++.

`plainroot_source_indent_after_v1` preserves leading whitespace and may add
one level after a block opener or delimiter in C, C++, Meson, Bash, Python,
Lua, Just, CSS, and GLSL. It examines a single logical line prefix. The
caller chooses the width of an extra level.

A private, pinned [Lexilla subset](third_party/README.md) supplies Bash,
Python, Lua, CSS, Markdown, JSON, XML, YAML, gettext, INI, Make, and CMake.
The Just lexer combines first-party recipe and interpolation handling with
the Bash lexer inside recipes. GLSL, JavaScript, and TypeScript use the
first-party lexical scanner. JavaScript and TypeScript template literals are
highlighted as whole strings; interpolation, JSX/TSX markup, and regular
expression literals are not parsed as syntax trees.

Meson enables the C++ grammar when pkg-config finds both Tree-sitter 0.25 or
newer and tree-sitter-cpp 0.23 or newer. The C++ analyzer uses the first-party
lexical scanner when the optional grammar is unavailable, parsing times out, or
the tree contains syntax errors. C and Meson use first-party lexers. The
optional runtime and grammar are MIT-licensed. The qualification fixture passed
with the lexer and with Tree-sitter 0.26.3 and tree-sitter-cpp 0.23.4.
[Tree-sitter](https://github.com/tree-sitter/tree-sitter)
[C++ grammar](https://github.com/tree-sitter/tree-sitter-cpp/tree/v0.23.4)

```sh
meson test -C builddir --print-errorlogs \
  'Source language recognition and UTF-8 highlighting' \
  'Source modes for Plainroot development inputs'
(cd tests/source-fixtures && sha256sum --check ../source-fixtures.sha256)
```

## Filesystem API

The filesystem API is a focused shared utility for owned file buffers, safe
whole-file replacement, metadata, directory creation, and nonrecursive
directory listing. It also provides bounded asynchronous versions of read,
write, stat, list, and single-directory creation operations. It uses native
path bytes rather than assuming filenames are UTF-8. Text operations validate
UTF-8 but preserve the original bytes, including line endings, BOMs, and
embedded NULs. Whole-file reads are capped at 64 MiB by default; callers can
choose a different explicit limit.

Core 0.12.0 adds `DirectoryRoot` and `read_bytes_at()` for bounded reads from
an open directory. A root continues to refer to the granted directory when
its original path is renamed or replaced. Reads accept relative paths and
relative symlinks that stay beneath the root. They return regular-file bytes
and can also report the file's device and inode from the descriptor used for
that read. The API requires Linux `openat2` support and reports unsupported
when the kernel lacks it.

Core 0.9.0 adds a synchronous incremental atomic writer. Callers append bounded
byte spans to a private same-directory temporary file and explicitly commit or
abort the replacement. No complete output buffer is retained by the API. The
writer shares whole-file write permissions, symlink, and optional durable
commit semantics; releasing an uncommitted writer aborts it. This is a
filesystem-specific atomic replacement API, not a seekable or generic network
sink. Its first planned large-document consumer is the editor prototype; the
editor's existing 64 MiB limit remains until its source model, virtual UI, and
workload profile are validated.

Core 0.10.0 adds a file-reader version stamp with device and file identity,
size, and nanosecond modification/change times. It lets file-backed consumers
detect ordinary in-place edits and path replacement before committing a
streamed save. Core 0.11.0 adds an atomic no-replace commit option for paths
that were absent when a save began. It prevents a file created during the save
from being overwritten. The version stamp remains best-effort metadata, not a
content digest or an atomic compare-and-replace guarantee for an existing
destination; that check/replace race remains for explicit overwrites.

Core 0.7.0 adds lexical path operations and filesystem-backed predicates.
`normalize()` and `absolute()` are lexical: they do not access the target or
resolve symlinks. `resolve()` expands a leading `~`, `~/`, or `~./`, then
expands `$NAME` and `${NAME}` once, and returns a normalized absolute path.
Expansion values are copied without recursive expansion. A missing or empty
`HOME`, or an unset referenced variable, returns a distinct result. The
expansion grammar is deliberately not a shell: command substitutions, globs,
and default-value expressions are not evaluated. `canonical()` is separate,
follows symlinks, and requires an existing target. Existence and type queries
reuse the metadata API and can either inspect the final symlink entry or follow
it explicitly.

Core 0.8.0 adds `create_directory()` for creating one directory entry without
creating missing parents. It reports `ALREADY_EXISTS` for any existing entry,
and applies the conventional `0777` mode through the process umask. The async
executor also provides `create_directory()`; cancellation is no longer possible
once its filesystem side effect begins. The existing `create_directories()`
helper remains available when recursive parent creation is intended.

```cpp
#include <plainroot/core/path.hpp>

plainroot::core::path::Path resolved;
const auto result = plainroot::core::path::resolve(
    "~./Documents/notes.txt", resolved);
if (result == PLAINROOT_CORE_FS_OK) {
  // resolved.bytes() is a native-byte view owned by resolved.
}
```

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
do not report it. Recursive traversal, extension filtering, and pagination
remain application policy or later phases.

### Sequential byte readers

Core 0.6.0 adds a synchronous reader for regular files and borrowed immutable
memory. Reads fill caller-provided buffers and report the byte count. The
reader does not accumulate the entire source or retain the destination buffer.
The memory source borrows its input; keep that storage alive and unchanged
until the reader is released. File size and seek support are reported as
capabilities, and file size is queried each time info is requested.

Readers are not safe for concurrent calls. Serialize read, info, seek, and
release. Handles may move between threads while idle. The current file adapter
follows symlinks and accepts regular files only. `END_OF_STREAM` and
`WOULD_BLOCK` are distinct results; successful reads always transfer at least
one byte. A zero-capacity read is invalid.

```cpp
#include <plainroot/core/stream.hpp>

#include <array>
#include <cstddef>
#include <string_view>

const std::string_view path = "/path/to/file";
plainroot::core::stream::Reader reader;
auto result = plainroot::core::stream::Reader::open_file(path, reader);
if (result == PLAINROOT_CORE_STREAM_OK) {
  std::array<std::byte, 16 * 1024> chunk{};
  std::size_t bytes_read = 0;
  do {
    result = reader.read(chunk, bytes_read);
    if (result == PLAINROOT_CORE_STREAM_OK) {
      // Consume chunk[0..bytes_read], then reuse the same storage.
    }
  } while (result == PLAINROOT_CORE_STREAM_OK);
  // END_OF_STREAM is normal completion; other results report failure.
}
```

The C++ memory reader accepts a `std::span<const std::byte>` and borrows it for
the reader lifetime. `Reader::c_handle()` returns a borrowed opaque handle for
interoperating with C APIs; keep the `Reader` alive and continue to serialize
operations while the handle is in use. Async chunk ownership, write sinks,
network adapters, buffer pools, and content caches remain later phases; the
[`streaming roadmap`](https://github.com/LineageWorks/plainroot-docs/blob/main/plainroot-streaming-roadmap.md)
records their contracts and gates.

### Asynchronous operations

`plainroot-core` 0.4.0 adds a bounded worker executor for byte and UTF-8 reads
and writes, metadata lookup, and nonrecursive directory listing. Submission
copies the path and write payload before it returns. A successful submission
returns a request handle; every accepted request reaches one terminal result
and invokes its callback if supplied, including requests canceled during
shutdown. Excess queue,
request-count, or byte-budget submissions return `PLAINROOT_CORE_FS_BUSY`, and
requests that cannot fit the configured byte budget return
`PLAINROOT_CORE_FS_TOO_LARGE`.

The executor defaults to two workers, 32 queued requests, 64 accepted requests,
256 MiB of reserved in-flight data, a 64 MiB per-request read/write limit, and
4,096 entries per asynchronous listing. Paths are limited to 4,096 bytes.
Limits can be lowered or raised within library safety bounds when the executor
is created. The reservation budget includes input copies and a conservative
bound for result data. Input reservations end when work completes; a retained
read buffer or listing keeps its reservation until the result is taken or the
request is released. The budget is also held through completion dispatch.

The executor exposes a borrowed Linux `eventfd` for polling. Applications
dispatch completions explicitly on the thread that created the executor; the
optional wakeup callback is only a thread-safe signal and must not touch UI
state. A toolkit adapter can use `plainroot_toolkit_application_post_v1` to
schedule owner-thread dispatch. A callback borrows its request handle; retain
the handle if it must outlive the callback. Read buffers and directory listings
can be transferred from a completed request with the matching `take` function.

Queued work can be canceled immediately. Running reads, writes, stats, and
listings observe cancellation at their operation checkpoints. A write that has
entered its commit phase cannot be canceled; after rename it reports the
committed result, including `PLAINROOT_CORE_FS_COMMITTED_NOT_DURABLE` if the
requested directory sync fails. Shutdown cancels queued requests, requests
cancellation for running work, joins workers, and leaves callbacks for explicit
dispatch. The caller must dispatch all completions before releasing the
executor. Dispatch, shutdown, and release are owner-thread operations.
Recursive dispatch, shutdown, and release from a completion callback return
`PLAINROOT_CORE_FS_BUSY`; defer executor teardown until dispatch returns, and
keep the executor alive through dispatch and callback execution. The C++
`AsyncExecutor` follows the same rule: `close()` drains accepted callbacks
before release, and its destructor calls `close()`. Call
`AsyncRequest::retain()` in a callback to keep a request handle afterward.

### File and directory watchers

`plainroot-core` 0.5.0 adds Linux file and nonrecursive directory watchers.
Each watcher observes one directory or one file path. A file watch monitors
its parent directory and filters by the requested basename, so it continues to
observe atomic-save replacement and can also watch a file that does not exist
yet when its parent exists. Directory watches report immediate children only.

The borrowed notification fd is pollable; callers consume events through
`Watcher::dispatch` on the creating thread. The API reports created, removed,
modified, attribute-changed, renamed, root-unavailable, and rescan-required
hints. Event names are native path bytes and are borrowed only during the
callback. Rename notices report one side at a time; consumers that need the
current state should rescan. Kernel queue overflow produces a rescan-required
event. A removed, moved, or unmounted watch root produces one terminal
root-unavailable event; create a new watcher to observe a replacement root.

Events may be coalesced by the kernel and are not a complete history. Network
and other remote filesystems may not report external changes. The library caps
itself at 64 live watcher handles per process, while Linux kernel resource
limits may impose a lower cap. The implementation uses inotify privately and
does not expose its types or constants.

The cross-project delivery plan is tracked in
[`plainroot-filesystem-roadmap.md`](https://github.com/LineageWorks/plainroot-docs/blob/main/plainroot-filesystem-roadmap.md).
The planned transport-neutral streaming contract and its staged implementation
are tracked in the
[`plainroot-streaming-roadmap.md`](https://github.com/LineageWorks/plainroot-docs/blob/main/plainroot-streaming-roadmap.md).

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
