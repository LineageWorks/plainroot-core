project(
  'lattice-core',
  ['c', 'cpp'],
  version: '0.1.0',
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
  'lattice-core',
  'src/log.cpp',
  'src/log_spdlog.cpp',
  dependencies: [spdlog_headers],
  include_directories: include_directories('include'),
  cpp_args: ['-DLATTICE_CORE_BUILD', '-fvisibility-inlines-hidden'],
  version: meson.project_version(),
  soversion: '0',
  gnu_symbol_visibility: 'hidden',
  link_args: ['-Wl,--version-script=' +
    (meson.current_source_dir() / 'lattice-core.map')],
  link_depends: files('lattice-core.map'),
  install: true,
)

install_headers(
  'include/lattice/core/log.h',
  'include/lattice/core/log.hpp',
  subdir: 'lattice/core',
)

pkg = import('pkgconfig')
pkg.generate(
  core_library,
  name: 'lattice-core',
  description: 'LatticeDesktop process-level logging and core utilities',
  version: meson.project_version(),
  subdirs: '.',
)

log_api_test = executable(
  'lattice-core-log-api-test',
  'tests/log_api_test.c',
  link_with: core_library,
  include_directories: include_directories('include', 'tests'),
  install: false,
)
test('C logging API', log_api_test)

log_concurrency_test = executable(
  'lattice-core-log-concurrency-test',
  'tests/log_concurrency_test.cpp',
  link_with: core_library,
  include_directories: include_directories('include', 'tests'),
  dependencies: [threads_dep],
  install: false,
)
test('concurrent logging', log_concurrency_test)
