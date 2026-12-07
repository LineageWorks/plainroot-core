project(
  'plainroot-core',
  ['c', 'cpp'],
  version: '0.12.0',
  license: 'LGPL-3.0-or-later',
  license_files: ['LICENSE', 'COPYING'],
  meson_version: '>= 1.3.0',
  default_options: [
    'warning_level=3',
    'cpp_std=c++23',
    'default_library=shared',
  ],
)

threads_dep = dependency('threads')
spdlog_headers = dependency(
  'spdlog',
  version: '>= 1.12.0',
  method: 'cmake',
  modules: ['spdlog::spdlog_header_only'],
)

core_library = library(
  'plainroot-core',
  'src/log.cpp',
  'src/log_spdlog.cpp',
  'src/datetime.cpp',
  'src/filesystem_io.cpp',
  'src/filesystem_transaction.cpp',
  'src/filesystem_directory.cpp',
  'src/filesystem_async.cpp',
  'src/filesystem_async_requests.cpp',
  'src/filesystem_async_workers.cpp',
  'src/filesystem_watch.cpp',
  'src/path.cpp',
  'src/stream.cpp',
  dependencies: [spdlog_headers, threads_dep],
  include_directories: include_directories('include'),
  cpp_args: ['-DPLAINROOT_CORE_BUILD', '-fvisibility-inlines-hidden'],
  version: meson.project_version(),
  soversion: '0',
  gnu_symbol_visibility: 'hidden',
  link_args: ['-Wl,--version-script=' +
    (meson.current_source_dir() / 'plainroot-core.map')],
  link_depends: files('plainroot-core.map'),
  install: true,
)

install_headers(
  'include/plainroot/core/export.h',
  'include/plainroot/core/filesystem.h',
  'include/plainroot/core/filesystem.hpp',
  'include/plainroot/core/filesystem_atomic_writer.hpp',
  'include/plainroot/core/path.h',
  'include/plainroot/core/path.hpp',
  'include/plainroot/core/filesystem_async.hpp',
  'include/plainroot/core/filesystem_watch.hpp',
  'include/plainroot/core/stream.h',
  'include/plainroot/core/stream.hpp',
  'include/plainroot/core/datetime.h',
  'include/plainroot/core/datetime.hpp',
  'include/plainroot/core/log.h',
  'include/plainroot/core/log.hpp',
  subdir: 'plainroot/core',
)

pkg = import('pkgconfig')
pkg.generate(
  core_library,
  name: 'plainroot-core',
  description: 'PlainrootDE process-level logging and core utilities',
  version: meson.project_version(),
  subdirs: '.',
)

log_api_test = executable(
  'plainroot-core-log-api-test',
  'tests/log_api_test.c',
  link_with: core_library,
  include_directories: include_directories('include', 'tests'),
  install: false,
  build_by_default: get_option('build_tests'),
)
test('C logging API', log_api_test)

log_concurrency_test = executable(
  'plainroot-core-log-concurrency-test',
  'tests/log_concurrency_test.cpp',
  link_with: core_library,
  include_directories: include_directories('include', 'tests'),
  dependencies: [threads_dep],
  install: false,
  build_by_default: get_option('build_tests'),
)
test('concurrent logging', log_concurrency_test)

filesystem_async_test = executable(
  'plainroot-core-filesystem-async-test',
  'tests/filesystem_async_test.cpp',
  link_with: core_library,
  include_directories: include_directories('include'),
  dependencies: [threads_dep],
  install: false,
  build_by_default: get_option('build_tests'),
)
test('async filesystem API', filesystem_async_test)

filesystem_async_queue_test = executable(
  'plainroot-core-filesystem-async-queue-test',
  'tests/filesystem_async_queue_test.cpp',
  link_with: core_library,
  include_directories: include_directories('include'),
  dependencies: [threads_dep],
  install: false,
  build_by_default: get_option('build_tests'),
)
test('async filesystem queued cancellation and shutdown',
     filesystem_async_queue_test)

filesystem_async_running_cancel_test = executable(
  'plainroot-core-filesystem-async-running-cancel-test',
  'tests/filesystem_async_running_cancel_test.cpp',
  link_with: core_library,
  include_directories: include_directories('include'),
  dependencies: [threads_dep],
  install: false,
  build_by_default: get_option('build_tests'),
)
test('async filesystem running cancellation',
     filesystem_async_running_cancel_test)

filesystem_async_callback_test = executable(
  'plainroot-core-filesystem-async-callback-test',
  'tests/filesystem_async_callback_test.cpp',
  link_with: core_library,
  include_directories: include_directories('include'),
  dependencies: [threads_dep],
  install: false,
  build_by_default: get_option('build_tests'),
)
test('async filesystem callback teardown', filesystem_async_callback_test)

filesystem_async_commit_boundary_test = executable(
  'plainroot-core-filesystem-async-commit-boundary-test',
  'tests/filesystem_async_commit_boundary_test.cpp',
  link_with: core_library,
  include_directories: include_directories('include', 'src'),
  dependencies: [threads_dep],
  install: false,
  build_by_default: get_option('build_tests'),
)
test('async filesystem write commit boundary',
     filesystem_async_commit_boundary_test)

filesystem_sync_test = executable(
  'plainroot-core-filesystem-sync-test',
  'tests/filesystem_sync_test.cpp',
  link_with: core_library,
  include_directories: include_directories('include'),
  install: false,
  build_by_default: get_option('build_tests'),
)
test('synchronous filesystem API', filesystem_sync_test)

filesystem_root_test = executable(
  'plainroot-core-filesystem-root-test',
  'tests/filesystem_root_test.cpp',
  link_with: core_library,
  include_directories: include_directories('include'),
  dependencies: [threads_dep],
  install: false,
  build_by_default: get_option('build_tests'),
)
test('confined regular-file reads', filesystem_root_test)

path_api_test = executable(
  'plainroot-core-path-api-test',
  'tests/path_api_test.cpp',
  link_with: core_library,
  include_directories: include_directories('include'),
  install: false,
  build_by_default: get_option('build_tests'),
)
test('path API', path_api_test)

path_api_c_test = executable(
  'plainroot-core-path-api-c-test',
  'tests/path_api_c_test.c',
  link_with: core_library,
  include_directories: include_directories('include'),
  install: false,
  build_by_default: get_option('build_tests'),
)
test('C path API', path_api_c_test)

filesystem_sync_disappearance_test = executable(
  'plainroot-core-filesystem-sync-disappearance-test',
  'tests/filesystem_sync_disappearance_test.cpp',
  link_with: core_library,
  include_directories: include_directories('include'),
  install: false,
  build_by_default: get_option('build_tests'),
)
test('filesystem listing entry disappearance',
     filesystem_sync_disappearance_test)

filesystem_sync_fault_test = executable(
  'plainroot-core-filesystem-sync-fault-test',
  'tests/filesystem_sync_fault_test.cpp',
  'src/filesystem_io.cpp',
  'src/filesystem_transaction.cpp',
  include_directories: include_directories('include', 'src'),
  install: false,
  build_by_default: get_option('build_tests'),
)
test('synchronous filesystem write fault handling',
     filesystem_sync_fault_test)

filesystem_atomic_writer_test = executable(
  'plainroot-core-filesystem-atomic-writer-test',
  'tests/filesystem_atomic_writer_test.cpp',
  link_with: core_library,
  include_directories: include_directories('include', 'src', 'tests'),
  install: false,
  build_by_default: get_option('build_tests'),
)
test('incremental atomic filesystem writer', filesystem_atomic_writer_test)

filesystem_watch_test = executable(
  'plainroot-core-filesystem-watch-test',
  'tests/filesystem_watch_test.cpp',
  link_with: core_library,
  include_directories: include_directories('include'),
  install: false,
  build_by_default: get_option('build_tests'),
)
test('filesystem watcher API', filesystem_watch_test)

stream_reader_c_test = executable(
  'plainroot-core-stream-reader-c-test',
  'tests/stream_reader_c_test.c',
  link_with: core_library,
  include_directories: include_directories('include'),
  install: false,
  build_by_default: get_option('build_tests'),
)
test('C stream reader API', stream_reader_c_test)

stream_reader_cpp_test = executable(
  'plainroot-core-stream-reader-cpp-test',
  'tests/stream_reader_cpp_test.cpp',
  link_with: core_library,
  include_directories: include_directories('include'),
  install: false,
  build_by_default: get_option('build_tests'),
)
test('C++ stream reader API', stream_reader_cpp_test)

subdir('third_party')
subdir('src/source')
