#include "source_internal.hpp"

namespace {

struct Delimiters {
  std::string_view line;
  size_t scanned;
  unsigned opens = 0;

  void scan_to(size_t end) {
    while (scanned < end) {
      switch (line[scanned++]) {
        case '{': case '[': case '(': ++opens; break;
        case '}': case ']': case ')': if (opens) --opens; break;
        default: break;
      }
    }
  }
};

}  // namespace

extern "C" plainroot_source_result_v1 plainroot_source_indent_after_v1(
    plainroot_source_language_v1 language, const char* line, size_t size,
    plainroot_source_indent_v1* indent) {
  if (!indent || indent->struct_size != sizeof(*indent) || (!line && size))
    return PLAINROOT_SOURCE_INVALID_ARGUMENT;
  if (size > 16u * 1024u) return PLAINROOT_SOURCE_TOO_LARGE;
  *indent = {sizeof(*indent), 0, 0};
  if (!size || (language != PLAINROOT_SOURCE_C && language != PLAINROOT_SOURCE_CPP &&
                language != PLAINROOT_SOURCE_MESON))
    return PLAINROOT_SOURCE_OK;
  const std::string_view input(line, size);
  if (input.find_first_of("\r\n") != input.npos) return PLAINROOT_SOURCE_INVALID_ARGUMENT;
  const auto start = input.find_first_not_of(" \t");
  indent->prefix_bytes = start == input.npos ? input.size() : start;
  if (start == input.npos) return PLAINROOT_SOURCE_OK;
  Delimiters delimiters{input, start};
  const auto sink = [](const plainroot_source_token_v1* token, void* data) -> int {
    auto& stream = *static_cast<Delimiters*>(data);
    stream.scan_to(token->offset);
    stream.scanned = token->offset + token->length;
    return 1;
  };
  plainroot::source::lex(language, input, {sink, &delimiters});
  delimiters.scan_to(input.size());
  const auto first = input.substr(start);
  const auto keyword = first.substr(0, first.find_first_of(" \t(#"));
  const bool meson_block = language == PLAINROOT_SOURCE_MESON &&
      (keyword == "if" || keyword == "elif" || keyword == "else" || keyword == "foreach");
  indent->extra_level = delimiters.opens || meson_block;
  return PLAINROOT_SOURCE_OK;
}
