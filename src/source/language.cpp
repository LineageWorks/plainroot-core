#include "source_internal.hpp"

#include <array>

namespace {
using Language = plainroot_source_language_v1;
using namespace std::string_view_literals;

constexpr std::array ids{
    "text", "c", "cpp", "meson", "bash", "python", "lua", "just", "css",
    "markdown", "json", "glsl", "xml", "yaml", "gettext", "ini", "make", "cmake", "javascript", "typescript",
};

constexpr char lower(char ch) {
  return ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch + 'a' - 'A') : ch;
}

bool equal_ascii(std::string_view left, std::string_view right) {
  if (left.size() != right.size()) return false;
  for (size_t i = 0; i < left.size(); ++i)
    if (lower(left[i]) != lower(right[i])) return false;
  return true;
}

bool whitespace(char value) {
  return value == ' ' || value == '\t' || value == '\r' || value == '\n';
}

struct Alias { std::string_view name; Language language; };
constexpr Alias aliases[]{
    {"js", PLAINROOT_SOURCE_JAVASCRIPT}, {"jsx", PLAINROOT_SOURCE_JAVASCRIPT},
    {"mjs", PLAINROOT_SOURCE_JAVASCRIPT}, {"cjs", PLAINROOT_SOURCE_JAVASCRIPT},
    {"ts", PLAINROOT_SOURCE_TYPESCRIPT}, {"tsx", PLAINROOT_SOURCE_TYPESCRIPT},
    {"mts", PLAINROOT_SOURCE_TYPESCRIPT}, {"cts", PLAINROOT_SOURCE_TYPESCRIPT},
    {"c++", PLAINROOT_SOURCE_CPP}, {"cxx", PLAINROOT_SOURCE_CPP},
    {"cc", PLAINROOT_SOURCE_CPP}, {"h++", PLAINROOT_SOURCE_CPP},
    {"hpp", PLAINROOT_SOURCE_CPP}, {"hh", PLAINROOT_SOURCE_CPP}, {"hxx", PLAINROOT_SOURCE_CPP},
    {"sh", PLAINROOT_SOURCE_BASH}, {"shell", PLAINROOT_SOURCE_BASH},
    {"py", PLAINROOT_SOURCE_PYTHON}, {"pyw", PLAINROOT_SOURCE_PYTHON},
    {"md", PLAINROOT_SOURCE_MARKDOWN}, {"mkd", PLAINROOT_SOURCE_MARKDOWN},
    {"yml", PLAINROOT_SOURCE_YAML}, {"po", PLAINROOT_SOURCE_GETTEXT},
    {"pot", PLAINROOT_SOURCE_GETTEXT}, {"desktop", PLAINROOT_SOURCE_INI},
    {"service", PLAINROOT_SOURCE_INI}, {"socket", PLAINROOT_SOURCE_INI},
    {"timer", PLAINROOT_SOURCE_INI}, {"mount", PLAINROOT_SOURCE_INI},
    {"target", PLAINROOT_SOURCE_INI}, {"path", PLAINROOT_SOURCE_INI}, {"mk", PLAINROOT_SOURCE_MAKE},
    {"vert", PLAINROOT_SOURCE_GLSL}, {"frag", PLAINROOT_SOURCE_GLSL},
    {"comp", PLAINROOT_SOURCE_GLSL}, {"geom", PLAINROOT_SOURCE_GLSL},
    {"tesc", PLAINROOT_SOURCE_GLSL}, {"tese", PLAINROOT_SOURCE_GLSL},
};

Language from_alias(std::string_view label) {
  for (size_t index = 0; index < ids.size(); ++index)
    if (equal_ascii(label, ids[index])) return static_cast<Language>(index);
  for (const auto& alias : aliases)
    if (equal_ascii(label, alias.name)) return alias.language;
  return PLAINROOT_SOURCE_TEXT;
}

Language shebang(std::string_view source) {
  if (!source.starts_with("#!")) return PLAINROOT_SOURCE_TEXT;
  source.remove_prefix(2);
  source = source.substr(0, source.find_first_of("\r\n"));
  while (!source.empty()) {
    const auto end = source.find_first_of(" \t");
    auto argument = source.substr(0, end);
    const auto slash = argument.rfind('/');
    if (slash != argument.npos) argument.remove_prefix(slash + 1);
    if (argument == "bash" || argument == "sh") return PLAINROOT_SOURCE_BASH;
    if (argument == "python" || argument == "python3") return PLAINROOT_SOURCE_PYTHON;
    if (argument == "node" || argument == "nodejs") return PLAINROOT_SOURCE_JAVASCRIPT;
    if (argument == "lua" || argument == "lua5.4" || argument == "lua5.5") return PLAINROOT_SOURCE_LUA;
    if (end == source.npos) break;
    source.remove_prefix(end + 1);
  }
  return PLAINROOT_SOURCE_TEXT;
}

}  // namespace

extern "C" plainroot_source_language_v1 plainroot_source_language_from_label_v1(
    const char* label, size_t size) {
  if (!label) return PLAINROOT_SOURCE_TEXT;
  std::string_view value(label, size);
  while (!value.empty() && whitespace(value.front())) value.remove_prefix(1);
  while (!value.empty() && whitespace(value.back())) value.remove_suffix(1);
  return from_alias(value);
}

extern "C" plainroot_source_language_v1 plainroot_source_detect_language_v1(
    const char* path, size_t path_size, const char* source, size_t source_size) {
  std::string_view base(path ? path : "", path ? path_size : 0);
  const auto slash = base.rfind('/');
  if (slash != base.npos) base.remove_prefix(slash + 1);
  if (equal_ascii(base, "meson.build") || equal_ascii(base, "meson.options") ||
      equal_ascii(base, "meson_options.txt")) return PLAINROOT_SOURCE_MESON;
  if (equal_ascii(base, "Justfile") || equal_ascii(base, ".justfile")) return PLAINROOT_SOURCE_JUST;
  if (equal_ascii(base, "Makefile") || equal_ascii(base, "GNUmakefile")) return PLAINROOT_SOURCE_MAKE;
  if (equal_ascii(base, "CMakeLists.txt")) return PLAINROOT_SOURCE_CMAKE;

  const auto dot = base.rfind('.');
  if (dot != base.npos) {
    const auto extension = base.substr(dot + 1);
    if (extension == "C" || equal_ascii(extension, "h")) return PLAINROOT_SOURCE_CPP;
    const auto language = from_alias(extension);
    if (language != PLAINROOT_SOURCE_TEXT) return language;
  }
  if (dot != base.npos && equal_ascii(base.substr(dot + 1), "in")) {
    const auto target = base.substr(0, dot);
    const auto target_dot = target.rfind('.');
    if (target_dot != target.npos && from_alias(target.substr(target_dot + 1)) == PLAINROOT_SOURCE_INI)
      return PLAINROOT_SOURCE_INI;
  }
  return source ? shebang(std::string_view(source, source_size)) : PLAINROOT_SOURCE_TEXT;
}

extern "C" const char* plainroot_source_language_id_v1(plainroot_source_language_v1 language) {
  const auto index = static_cast<unsigned>(language);
  return index < ids.size() ? ids[index] : ids.front();
}

extern "C" int plainroot_source_supports_highlighting_v1(plainroot_source_language_v1 language) {
  return language == PLAINROOT_SOURCE_JAVASCRIPT ||
         language == PLAINROOT_SOURCE_TYPESCRIPT || language == PLAINROOT_SOURCE_C || language == PLAINROOT_SOURCE_CPP ||
         language == PLAINROOT_SOURCE_MESON || language == PLAINROOT_SOURCE_GLSL ||
         language == PLAINROOT_SOURCE_JUST || plainroot::source::has_lexer(language);
}
