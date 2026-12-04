source_includes = include_directories('../../include')
source_files = files(
  'language.cpp',
  'highlight.cpp',
  'indent.cpp',
  'lexer_document.cpp',
  'lexer_highlight.cpp',
  'highlight_just.cpp',
)
source_dependencies = []
source_cpp_args = []

tree_sitter = dependency('tree-sitter', version: '>= 0.25', method: 'pkg-config', required: false)
cpp_grammar = dependency('tree-sitter-cpp', version: '>= 0.23', method: 'pkg-config', required: false)
if tree_sitter.found() and cpp_grammar.found()
  source_files += files('tree_sitter_cpp.cpp')
  source_dependencies += [tree_sitter, cpp_grammar]
  source_cpp_args += ['-DPLAINROOT_SOURCE_TREE_SITTER_CPP']
endif

source_library = library(
  'plainroot-source', source_files,
  include_directories: [source_includes, lexilla_includes],
  link_with: lexilla,
  dependencies: source_dependencies,
  cpp_args: source_cpp_args + ['-fvisibility-inlines-hidden'],
  gnu_symbol_visibility: 'hidden',
  link_args: ['-Wl,--version-script=' + (meson.current_source_dir() / 'plainroot-source.map')],
  link_depends: files('plainroot-source.map'),
  version: '0.2.0',
  soversion: '0',
  install: true,
)
install_headers('../../include/plainroot/source/source.h', subdir: 'plainroot/source')
pkg.generate(
  source_library,
  name: 'plainroot-source',
  description: 'Plainroot source language detection and semantic token ranges',
  version: '0.2.0',
)
source_test = executable(
  'plainroot-source-language-test', '../../tests/source_language_test.c',
  include_directories: source_includes,
  link_with: source_library,
  build_by_default: get_option('build_tests'),
)
test('Source language recognition and UTF-8 highlighting', source_test)

source_modes_test = executable(
  'plainroot-source-modes-test', '../../tests/source_modes_test.c',
  include_directories: source_includes,
  link_with: source_library,
  build_by_default: get_option('build_tests'),
)
test(
  'Source modes for Plainroot development inputs', source_modes_test,
  args: [meson.project_source_root() / 'tests/source-fixtures'],
)
