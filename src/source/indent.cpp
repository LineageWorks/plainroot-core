#include "source_internal.hpp"

#include <new>

namespace {

struct LineSyntax {
  std::string_view line;
  size_t scanned;
  unsigned opens = 0;
  size_t content_end = 0;
  bool ends_in_string = false;

  void scan_to(size_t end) {
    while (scanned < end) {
      const char value = line[scanned++];
      switch (value) {
        case '{': case '[': case '(': ++opens; break;
        case '}': case ']': case ')': if (opens) --opens; break;
        default: break;
      }
      if (value != ' ' && value != '\t') {
        content_end = scanned;
        ends_in_string = false;
      }
    }
  }
};

int inspect_token(const plainroot_source_token_v1* token, void* data) {
  auto& syntax = *static_cast<LineSyntax*>(data);
  syntax.scan_to(token->offset);
  syntax.scanned = token->offset + token->length;
  if (token->role != PLAINROOT_SOURCE_COMMENT) {
    syntax.content_end = syntax.scanned;
    syntax.ends_in_string = token->role == PLAINROOT_SOURCE_STRING;
  }
  return 1;
}

bool supports_indentation(plainroot_source_language_v1 language) {
  switch (language) {
    case PLAINROOT_SOURCE_C:
    case PLAINROOT_SOURCE_CPP:
    case PLAINROOT_SOURCE_MESON:
    case PLAINROOT_SOURCE_BASH:
    case PLAINROOT_SOURCE_PYTHON:
    case PLAINROOT_SOURCE_LUA:
    case PLAINROOT_SOURCE_JUST:
    case PLAINROOT_SOURCE_CSS:
    case PLAINROOT_SOURCE_GLSL:
      return true;
    default: return false;
  }
}

bool one_more_level(plainroot_source_language_v1 language, const LineSyntax& syntax, size_t start) {
  if (syntax.opens) return true;
  if (syntax.content_end <= start || syntax.ends_in_string) return false;
  const auto code = syntax.line.substr(start, syntax.content_end - start);
  const auto first = code.substr(0, code.find_first_of(" \t(#:"));
  const auto final_space = code.find_last_of(" \t;");
  const auto last = final_space == code.npos ? code : code.substr(final_space + 1);
  switch (language) {
    case PLAINROOT_SOURCE_MESON:
      return first == "if" || first == "elif" || first == "else" || first == "foreach";
    case PLAINROOT_SOURCE_BASH:
      return last == "then" || last == "do" || last == "else" || code.ends_with('\\');
    case PLAINROOT_SOURCE_PYTHON:
      return code.ends_with(':') &&
          (first == "if" || first == "elif" || first == "else" || first == "for" ||
           first == "while" || first == "match" || first == "case" || first == "def" ||
           first == "class" || first == "async" || first == "with" || first == "try" ||
           first == "except" || first == "finally" || first == "except*");
    case PLAINROOT_SOURCE_LUA:
      return last == "then" || last == "do" || first == "else" || first == "repeat" ||
             (first == "function" && last != "end") ||
             (code.starts_with("local function ") && last != "end");
    default: return false;
  }
}

}  // namespace

extern "C" plainroot_source_result_v1 plainroot_source_indent_after_v1(
    plainroot_source_language_v1 language, const char* line, size_t size,
    plainroot_source_indent_v1* indent) {
  if (!indent || indent->struct_size != sizeof(*indent) || (!line && size))
    return PLAINROOT_SOURCE_INVALID_ARGUMENT;
  if (size > 16u * 1024u) return PLAINROOT_SOURCE_TOO_LARGE;
  *indent = {sizeof(*indent), 0, 0};
  if (!size || !supports_indentation(language)) return PLAINROOT_SOURCE_OK;
  const std::string_view input(line, size);
  if (input.find_first_of("\r\n") != input.npos) return PLAINROOT_SOURCE_INVALID_ARGUMENT;
  const auto start = input.find_first_not_of(" \t");
  indent->prefix_bytes = start == input.npos ? input.size() : start;
  if (start == input.npos) return PLAINROOT_SOURCE_OK;
  if (language == PLAINROOT_SOURCE_JUST) {
    indent->extra_level = plainroot::source::just_recipe_header(input);
    return PLAINROOT_SOURCE_OK;
  }
  LineSyntax syntax{input, start};
  const plainroot::source::Sink sink{inspect_token, &syntax};
  try {
    const auto result = plainroot::source::has_lexer(language)
        ? plainroot::source::highlight_lexer(language, input, sink)
        : plainroot::source::lex(language, input, sink);
    if (result != PLAINROOT_SOURCE_OK) return result;
  } catch (const std::bad_alloc&) {
    return PLAINROOT_SOURCE_OUT_OF_MEMORY;
  }
  syntax.scan_to(input.size());
  indent->extra_level = one_more_level(language, syntax, start);
  return PLAINROOT_SOURCE_OK;
}
