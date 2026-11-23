#include "source_internal.hpp"

#include <tree_sitter/api.h>

#include <chrono>
#include <memory>

extern "C" const TSLanguage* tree_sitter_cpp(void);

namespace plainroot::source {
namespace {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

int node_role(std::string_view type, TSNode node) {
  if (type == "comment") return PLAINROOT_SOURCE_COMMENT;
  if (type == "string_literal" || type == "raw_string_literal" ||
      type == "char_literal" || type == "system_lib_string")
    return PLAINROOT_SOURCE_STRING;
  if (type == "number_literal")
    return PLAINROOT_SOURCE_LITERAL;
  if (type == "type_identifier" || type == "primitive_type" || type == "sized_type_specifier")
    return PLAINROOT_SOURCE_TYPE;
  if (type.starts_with('#')) return PLAINROOT_SOURCE_DIRECTIVE;
  const auto children = ts_node_child_count(node);
  return children == 0 ? word_role(PLAINROOT_SOURCE_CPP, type) : 0;
}

}  // namespace

ParseResult highlight_cpp(std::string_view text, Sink sink) {
  const std::unique_ptr<TSParser, decltype(&ts_parser_delete)>
      parser(ts_parser_new(), ts_parser_delete);
  if (!parser || !ts_parser_set_language(parser.get(), tree_sitter_cpp())) return ParseResult::unavailable;
  auto deadline = Clock::now() + 20ms;
  TSInput input{};
  input.payload = &text;
  input.encoding = TSInputEncodingUTF8;
  input.read = [](void* data, uint32_t offset, TSPoint, uint32_t* size) -> const char* {
    const auto bytes = *static_cast<std::string_view*>(data);
    if (offset >= bytes.size()) {
      *size = 0;
      return nullptr;
    }
    *size = static_cast<uint32_t>(bytes.size() - offset);
    return bytes.data() + offset;
  };
  TSParseOptions options{};
  options.payload = &deadline;
  options.progress_callback = [](TSParseState* state) {
    return Clock::now() >= *static_cast<Clock::time_point*>(state->payload);
  };
  const std::unique_ptr<TSTree, decltype(&ts_tree_delete)>
      tree(ts_parser_parse_with_options(parser.get(), nullptr, input, options), ts_tree_delete);
  if (!tree) return ParseResult::unavailable;
  const auto root = ts_tree_root_node(tree.get());
  if (ts_node_has_error(root)) return ParseResult::unavailable;

  auto cursor = ts_tree_cursor_new(root);
  ParseResult result = ParseResult::complete;
  while (true) {
    const auto node = ts_tree_cursor_current_node(&cursor);
    const auto first = ts_node_start_byte(node);
    const auto end = ts_node_end_byte(node);
    const int role = node_role(ts_node_type(node), node);
    if (!role && ts_tree_cursor_goto_first_child(&cursor)) continue;
    if (role && end > first && !sink.emit(first, end, static_cast<uint32_t>(role))) {
      result = ParseResult::canceled;
      break;
    }
    while (!ts_tree_cursor_goto_next_sibling(&cursor)) {
      if (ts_tree_cursor_goto_parent(&cursor)) continue;
      ts_tree_cursor_delete(&cursor);
      return result;
    }
  }
  ts_tree_cursor_delete(&cursor);
  return result;
}

}  // namespace plainroot::source
