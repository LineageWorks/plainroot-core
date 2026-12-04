#include "source_internal.hpp"

#include <new>

namespace plainroot::source {
namespace {

bool digit(char value) { return value >= '0' && value <= '9'; }

bool identifier_start(char value) {
  return (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z') ||
         value == '_' || static_cast<unsigned char>(value) >= 128;
}

bool identifier(char value) { return identifier_start(value) || digit(value); }

bool listed(std::string_view name, std::string_view words) {
  for (size_t match = words.find(name); match != words.npos; match = words.find(name, match + 1)) {
    if ((match == 0 || words[match - 1] == ' ') &&
        (match + name.size() == words.size() || words[match + name.size()] == ' ')) return true;
  }
  return false;
}

size_t through_line(std::string_view text, size_t pos) {
  const auto end = text.find_first_of("\r\n", pos);
  return end == text.npos ? text.size() : end;
}

size_t through_delimiter(std::string_view text, size_t pos, std::string_view delimiter) {
  const auto end = text.find(delimiter, pos);
  return end == text.npos ? text.size() : end + delimiter.size();
}

size_t quoted(std::string_view text, size_t pos) {
  const char delimiter = text[pos++];
  while (pos < text.size()) {
    const char current = text[pos];
    if (current == '\r' || current == '\n') break;
    ++pos;
    if (current == delimiter) break;
    if (current == '\\' && pos < text.size()) {
      if (text.substr(pos).starts_with("\r\n")) ++pos;
      ++pos;
    }
  }
  return pos;
}

size_t template_string(std::string_view text, size_t pos) {
  ++pos;
  while (pos < text.size()) {
    const char value = text[pos++];
    if (value == '\x60') break;
    if (value == '\\' && pos < text.size()) ++pos;
  }
  return pos;
}

size_t number(std::string_view text, size_t pos, bool meson) {
  while (pos < text.size()) {
    const char next = text[pos];
    if (next == '+' || next == '-') {
      const char previous = text[pos - 1];
      if (previous != 'e' && previous != 'E' && previous != 'p' && previous != 'P') break;
    } else if (next != '.' && (meson || next != '\'') && !identifier(next)) {
      break;
    }
    ++pos;
  }
  return pos;
}

size_t cpp_raw_string(std::string_view text, size_t quote) {
  const size_t start = quote + 1;
  const auto candidate = text.substr(start, 17);
  const auto open = candidate.find_first_of("( \t\r\n\\)");
  if (open == candidate.npos || candidate[open] != '(') return quoted(text, quote);
  const size_t end = start + open;
  const auto delimiter = text.substr(start, end - start);
  for (auto close = text.find(')', end + 1); close != text.npos; close = text.find(')', close + 1)) {
    const auto tail = text.substr(close + 1);
    if (tail.starts_with(delimiter) && tail.size() > delimiter.size() &&
        tail[delimiter.size()] == '"') return close + delimiter.size() + 2;
  }
  return text.size();
}

bool raw_string_prefix(std::string_view prefix) {
  return prefix == "R" || prefix == "u8R" || prefix == "uR" ||
         prefix == "UR" || prefix == "LR";
}

}  // namespace

int word_role(plainroot_source_language_v1 mode, std::string_view word) {
  if (word.empty()) return 0;
  if (mode == PLAINROOT_SOURCE_JAVASCRIPT || mode == PLAINROOT_SOURCE_TYPESCRIPT) {
    if (listed(word, "true false null undefined NaN Infinity")) return PLAINROOT_SOURCE_LITERAL;
    if (mode == PLAINROOT_SOURCE_TYPESCRIPT &&
        listed(word, "any bigint boolean never number object string symbol unknown void"))
      return PLAINROOT_SOURCE_TYPE;
    if (listed(word, "async await break case catch class const continue debugger default delete do "
                     "else export extends finally for function if import in instanceof let new of "
                     "return static super switch this throw try typeof var void while with yield") ||
        (mode == PLAINROOT_SOURCE_TYPESCRIPT &&
         listed(word, "abstract as asserts declare enum implements infer interface is keyof module "
                      "namespace override private protected public readonly satisfies type")))
      return PLAINROOT_SOURCE_KEYWORD;
    return 0;
  }
  if (listed(word, "true false") || (mode == PLAINROOT_SOURCE_CPP && word == "nullptr"))
    return PLAINROOT_SOURCE_LITERAL;
  if (mode == PLAINROOT_SOURCE_MESON) {
    if (listed(word, "if elif else endif foreach endforeach break continue in not and or"))
      return PLAINROOT_SOURCE_KEYWORD;
    return 0;
  }
  if (mode == PLAINROOT_SOURCE_GLSL) {
    if (listed(word, "void bool int uint float double vec2 vec3 vec4 ivec2 ivec3 ivec4 "
                     "uvec2 uvec3 uvec4 bvec2 bvec3 bvec4 dvec2 dvec3 dvec4 mat2 mat3 mat4 "
                     "mat2x2 mat2x3 mat2x4 mat3x2 mat3x3 mat3x4 mat4x2 mat4x3 mat4x4 "
                     "sampler2D sampler2DArray sampler3D samplerCube sampler2DShadow image2D atomic_uint"))
      return PLAINROOT_SOURCE_TYPE;
    if (listed(word, "layout const uniform buffer shared coherent volatile restrict readonly writeonly "
                     "in out inout attribute varying centroid flat smooth noperspective patch sample "
                     "invariant precise highp mediump lowp precision struct if else switch case default "
                     "while do for continue break return discard"))
      return PLAINROOT_SOURCE_KEYWORD;
    return 0;
  }
  if (listed(word, "void char short int long float double signed unsigned _Bool _Complex") ||
      (mode == PLAINROOT_SOURCE_CPP &&
       listed(word, "bool wchar_t char8_t char16_t char32_t decltype auto")))
    return PLAINROOT_SOURCE_TYPE;
  if (listed(word, "auto break case const continue default do else enum extern for goto if inline "
                   "register restrict return sizeof static struct switch typedef union volatile while "
                   "_Alignas _Alignof _Atomic _Generic _Noreturn _Static_assert _Thread_local"))
    return PLAINROOT_SOURCE_KEYWORD;
  if (mode == PLAINROOT_SOURCE_CPP &&
      listed(word, "alignas alignof asm catch class concept consteval constexpr constinit const_cast "
                   "co_await co_return co_yield delete dynamic_cast explicit export friend import "
                   "mutable namespace new noexcept operator private protected public reinterpret_cast "
                   "requires static_assert static_cast template this thread_local throw try typeid "
                   "typename using virtual override final module"))
    return PLAINROOT_SOURCE_KEYWORD;
  return 0;
}

plainroot_source_result_v1 lex(plainroot_source_language_v1 mode, std::string_view text, Sink sink) {
  const bool meson = mode == PLAINROOT_SOURCE_MESON;
  const bool javascript = mode == PLAINROOT_SOURCE_JAVASCRIPT ||
                          mode == PLAINROOT_SOURCE_TYPESCRIPT;
  bool leading = true;
  for (size_t pos = 0; pos < text.size();) {
    const auto start = pos;
    const auto rest = text.substr(pos);
    const char value = text[pos++];
    if (value == '\r' || value == '\n') {
      leading = true;
      continue;
    }
    if (value == ' ' || value == '\t') continue;
    int role = 0;
    if (javascript && start == 0 && rest.starts_with("#!")) {
      pos = through_line(text, pos);
      role = PLAINROOT_SOURCE_COMMENT;
    } else if ((meson && value == '#') || (!meson && rest.starts_with("//"))) {
      pos = through_line(text, pos);
      role = PLAINROOT_SOURCE_COMMENT;
    } else if (!meson && rest.starts_with("/*")) {
      pos = through_delimiter(text, start + 2, "*/");
      role = PLAINROOT_SOURCE_COMMENT;
    } else if (!meson && !javascript && leading && value == '#') {
      while (pos < text.size() && (text[pos] == ' ' || text[pos] == '\t')) ++pos;
      while (pos < text.size() && identifier(text[pos])) ++pos;
      role = PLAINROOT_SOURCE_DIRECTIVE;
    } else if (meson && rest.starts_with("'''")) {
      pos = through_delimiter(text, start + 3, "'''");
      role = PLAINROOT_SOURCE_STRING;
    } else if (javascript && value == '\x60') {
      pos = template_string(text, start);
      role = PLAINROOT_SOURCE_STRING;
    } else if (value == '\'' || (!meson && value == '"')) {
      pos = quoted(text, start);
      role = PLAINROOT_SOURCE_STRING;
    } else if (digit(value) || (!meson && value == '.' && pos < text.size() && digit(text[pos]))) {
      pos = number(text, pos, meson);
      role = PLAINROOT_SOURCE_LITERAL;
    } else if (identifier_start(value)) {
      while (pos < text.size() && identifier(text[pos])) ++pos;
      const auto word = text.substr(start, pos - start);
      if (mode == PLAINROOT_SOURCE_CPP && pos < text.size() && text[pos] == '"' &&
          raw_string_prefix(word)) {
        pos = cpp_raw_string(text, pos);
        role = PLAINROOT_SOURCE_STRING;
      } else if ((meson && word == "f" && text.substr(pos).starts_with("'''"))) {
        pos = through_delimiter(text, pos + 3, "'''");
        role = PLAINROOT_SOURCE_STRING;
      } else {
        role = word_role(mode, word);
        if (meson && role == 0) {
          auto after = text.find_first_not_of(" \t", pos);
          if (after != text.npos && text[after] == ':') role = PLAINROOT_SOURCE_PROPERTY;
        }
      }
    }
    leading = false;
    if (role && !sink.emit(start, pos, static_cast<uint32_t>(role)))
      return PLAINROOT_SOURCE_CANCELED;
  }
  return PLAINROOT_SOURCE_OK;
}

}  // namespace plainroot::source

extern "C" plainroot_source_result_v1 plainroot_source_highlight_v1(
    plainroot_source_language_v1 language, const char* source, size_t size,
    plainroot_source_token_sink_v1 callback, void* user_data) {
  if ((!source && size) || !callback) return PLAINROOT_SOURCE_INVALID_ARGUMENT;
  if (size > PLAINROOT_SOURCE_MAX_HIGHLIGHT_BYTES) return PLAINROOT_SOURCE_TOO_LARGE;
  if (!size || !plainroot_source_supports_highlighting_v1(language)) return PLAINROOT_SOURCE_OK;
  const std::string_view text(source, size);
  const plainroot::source::Sink sink{callback, user_data};
  try {
#ifdef PLAINROOT_SOURCE_TREE_SITTER_CPP
    if (language == PLAINROOT_SOURCE_CPP) {
      using plainroot::source::ParseResult;
      const auto result = plainroot::source::highlight_cpp(text, sink);
      if (result == ParseResult::complete) return PLAINROOT_SOURCE_OK;
      if (result == ParseResult::canceled) return PLAINROOT_SOURCE_CANCELED;
    }
#endif
    if (language == PLAINROOT_SOURCE_JUST) return plainroot::source::highlight_just(text, sink);
    if (plainroot::source::has_lexer(language))
      return plainroot::source::highlight_lexer(language, text, sink);
    return plainroot::source::lex(language, text, sink);
  } catch (const std::bad_alloc&) {
    return PLAINROOT_SOURCE_OUT_OF_MEMORY;
  }
}
