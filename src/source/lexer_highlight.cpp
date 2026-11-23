#include "source_internal.hpp"
#include "lexer_document.hpp"

#include <SciLexer.h>
#include <Scintilla.h>

#include <LexerModule.h>

#include <array>
#include <initializer_list>
#include <memory>

extern const Lexilla::LexerModule lmBash, lmPython, lmLua, lmCss, lmMarkdown,
    lmJSON, lmXML, lmYAML, lmPO, lmProps, lmMake, lmCmake;

namespace plainroot::source {
namespace {

using Styles = std::array<plainroot_source_role_v1, 256>;
constexpr auto keyword = PLAINROOT_SOURCE_KEYWORD;
constexpr auto type = PLAINROOT_SOURCE_TYPE;
constexpr auto literal = PLAINROOT_SOURCE_LITERAL;
constexpr auto string = PLAINROOT_SOURCE_STRING;
constexpr auto comment = PLAINROOT_SOURCE_COMMENT;
constexpr auto directive = PLAINROOT_SOURCE_DIRECTIVE;
constexpr auto property = PLAINROOT_SOURCE_PROPERTY;

struct RoleGroup {
  plainroot_source_role_v1 role;
  std::initializer_list<unsigned> styles;
};

constexpr Styles roles(std::initializer_list<RoleGroup> groups) {
  Styles result{};
  for (const auto& group : groups)
    for (auto style : group.styles) result[style] = group.role;
  return result;
}

constexpr auto bash = roles({
    {keyword, {SCE_SH_WORD}},
    {literal, {SCE_SH_NUMBER}},
    {string, {SCE_SH_STRING, SCE_SH_CHARACTER, SCE_SH_HERE_Q}},
    {comment, {SCE_SH_COMMENTLINE}},
    {directive, {SCE_SH_HERE_DELIM}},
    {property, {SCE_SH_SCALAR, SCE_SH_PARAM, SCE_SH_BACKTICKS}},
});

constexpr auto python = roles({
    {keyword, {SCE_P_WORD, SCE_P_WORD2}},
    {type, {SCE_P_CLASSNAME}},
    {literal, {SCE_P_NUMBER}},
    {string, {SCE_P_STRING, SCE_P_CHARACTER, SCE_P_TRIPLE, SCE_P_TRIPLEDOUBLE,
              SCE_P_STRINGEOL, SCE_P_FSTRING, SCE_P_FCHARACTER, SCE_P_FTRIPLE,
              SCE_P_FTRIPLEDOUBLE}},
    {comment, {SCE_P_COMMENTLINE, SCE_P_COMMENTBLOCK}},
    {directive, {SCE_P_DECORATOR}},
    {property, {SCE_P_DEFNAME, SCE_P_ATTRIBUTE}},
});

constexpr auto lua = roles({
    {keyword, {SCE_LUA_WORD}},
    {literal, {SCE_LUA_NUMBER}},
    {string, {SCE_LUA_STRING, SCE_LUA_CHARACTER, SCE_LUA_LITERALSTRING, SCE_LUA_STRINGEOL}},
    {comment, {SCE_LUA_COMMENT, SCE_LUA_COMMENTLINE, SCE_LUA_COMMENTDOC}},
    {directive, {SCE_LUA_PREPROCESSOR, SCE_LUA_LABEL}},
    {property, {SCE_LUA_IDENTIFIER}},
});

constexpr auto css = roles({
    {keyword, {SCE_CSS_TAG, SCE_CSS_CLASS, SCE_CSS_ID, SCE_CSS_PSEUDOCLASS,
               SCE_CSS_UNKNOWN_PSEUDOCLASS, SCE_CSS_PSEUDOELEMENT}},
    {literal, {SCE_CSS_VALUE}},
    {string, {SCE_CSS_DOUBLESTRING, SCE_CSS_SINGLESTRING}},
    {comment, {SCE_CSS_COMMENT}},
    {directive, {SCE_CSS_DIRECTIVE, SCE_CSS_GROUP_RULE, SCE_CSS_IMPORTANT}},
    {property, {SCE_CSS_IDENTIFIER, SCE_CSS_UNKNOWN_IDENTIFIER, SCE_CSS_VARIABLE,
                SCE_CSS_IDENTIFIER2, SCE_CSS_IDENTIFIER3, SCE_CSS_ATTRIBUTE}},
});

constexpr auto markdown = roles({
    {keyword, {SCE_MARKDOWN_HEADER1, SCE_MARKDOWN_HEADER2, SCE_MARKDOWN_HEADER3,
               SCE_MARKDOWN_HEADER4, SCE_MARKDOWN_HEADER5, SCE_MARKDOWN_HEADER6}},
    {string, {SCE_MARKDOWN_CODE, SCE_MARKDOWN_CODE2, SCE_MARKDOWN_CODEBK}},
    {directive, {SCE_MARKDOWN_ULIST_ITEM, SCE_MARKDOWN_OLIST_ITEM,
                 SCE_MARKDOWN_BLOCKQUOTE, SCE_MARKDOWN_HRULE}},
    {property, {SCE_MARKDOWN_LINK, SCE_MARKDOWN_STRONG1, SCE_MARKDOWN_STRONG2,
                SCE_MARKDOWN_EM1, SCE_MARKDOWN_EM2, SCE_MARKDOWN_STRIKEOUT}},
});

constexpr auto json = roles({
    {literal, {SCE_JSON_NUMBER, SCE_JSON_KEYWORD}},
    {string, {SCE_JSON_STRING, SCE_JSON_STRINGEOL, SCE_JSON_URI,
              SCE_JSON_COMPACTIRI, SCE_JSON_ESCAPESEQUENCE}},
    {comment, {SCE_JSON_LINECOMMENT, SCE_JSON_BLOCKCOMMENT}},
    {property, {SCE_JSON_PROPERTYNAME, SCE_JSON_LDKEYWORD}},
});

constexpr auto xml = roles({
    {keyword, {SCE_H_TAG, SCE_H_TAGUNKNOWN, SCE_H_TAGEND}},
    {literal, {SCE_H_NUMBER, SCE_H_ENTITY}},
    {string, {SCE_H_DOUBLESTRING, SCE_H_SINGLESTRING, SCE_H_CDATA, SCE_H_VALUE}},
    {comment, {SCE_H_COMMENT, SCE_H_XCCOMMENT, SCE_H_SGML_COMMENT}},
    {directive, {SCE_H_XMLSTART, SCE_H_XMLEND, SCE_H_SGML_COMMAND, SCE_H_QUESTION}},
    {property, {SCE_H_ATTRIBUTE, SCE_H_ATTRIBUTEUNKNOWN}},
});

constexpr auto yaml = roles({
    {literal, {SCE_YAML_KEYWORD, SCE_YAML_NUMBER}},
    {string, {SCE_YAML_TEXT}},
    {comment, {SCE_YAML_COMMENT}},
    {directive, {SCE_YAML_DOCUMENT, SCE_YAML_REFERENCE, SCE_YAML_OPERATOR}},
    {property, {SCE_YAML_IDENTIFIER}},
});

constexpr auto po = roles({
    {keyword, {SCE_PO_MSGID, SCE_PO_MSGSTR, SCE_PO_MSGCTXT}},
    {string, {SCE_PO_MSGID_TEXT, SCE_PO_MSGSTR_TEXT, SCE_PO_MSGCTXT_TEXT,
              SCE_PO_MSGID_TEXT_EOL, SCE_PO_MSGSTR_TEXT_EOL, SCE_PO_MSGCTXT_TEXT_EOL}},
    {comment, {SCE_PO_COMMENT, SCE_PO_PROGRAMMER_COMMENT, SCE_PO_REFERENCE}},
    {directive, {SCE_PO_FLAGS, SCE_PO_FUZZY}},
});

constexpr auto ini = roles({
    {keyword, {SCE_PROPS_SECTION}},
    {comment, {SCE_PROPS_COMMENT}},
    {property, {SCE_PROPS_KEY}},
});

constexpr auto make = roles({
    {keyword, {SCE_MAKE_TARGET}},
    {comment, {SCE_MAKE_COMMENT}},
    {directive, {SCE_MAKE_PREPROCESSOR}},
    {property, {SCE_MAKE_IDENTIFIER}},
});

constexpr auto cmake = roles({
    {keyword, {SCE_CMAKE_COMMANDS, SCE_CMAKE_WHILEDEF, SCE_CMAKE_FOREACHDEF,
               SCE_CMAKE_IFDEFINEDEF, SCE_CMAKE_MACRODEF}},
    {literal, {SCE_CMAKE_NUMBER}},
    {string, {SCE_CMAKE_STRINGDQ, SCE_CMAKE_STRINGLQ, SCE_CMAKE_STRINGRQ}},
    {comment, {SCE_CMAKE_COMMENT}},
    {property, {SCE_CMAKE_PARAMETERS, SCE_CMAKE_VARIABLE, SCE_CMAKE_STRINGVAR}},
});

size_t yaml_quoted_value_end(std::string_view line, size_t start) {
  const auto quote = line[start];
  for (size_t pos = start + 1; pos < line.size(); ++pos) {
    if (quote == '"' && line[pos] == '\\' && pos + 1 < line.size()) {
      ++pos;
    } else if (line[pos] == quote) {
      if (quote != '\'' || pos + 1 >= line.size() || line[pos + 1] != quote) return pos + 1;
      ++pos;
    }
  }
  return line.size();
}

void complete_yaml_styles(LexerDocument& document, std::string_view text) {
  for (Sci_Position line = 0; document.LineStart(line) < document.Length(); ++line) {
    const auto start = document.LineStart(line);
    const auto code = text.substr(start, document.LineEnd(line) - start);
    size_t value = code.find_first_not_of(" \t");
    if (value == code.npos) continue;
    if (code[value] == '-' && value + 1 < code.size() && code[value + 1] == ' ' &&
        document.StyleAt(start + value) != SCE_YAML_TEXT) {
      document.StartStyling(start + value);
      document.SetStyleFor(1, SCE_YAML_OPERATOR);
      value = code.find_first_not_of(" \t", value + 1);
    }
    // Lexilla marks the mapping separator but leaves quoted scalar values
    // in the default style. Use that separator or a sequence item's start.
    for (size_t pos = 0; pos < code.size(); ++pos) {
      if (code[pos] == ':' && document.StyleAt(start + pos) == SCE_YAML_OPERATOR) {
        value = code.find_first_not_of(" \t", pos + 1);
        break;
      }
    }
    if (value == code.npos || (code[value] != '"' && code[value] != '\'') ||
        document.StyleAt(start + value) != SCE_YAML_DEFAULT)
      continue;
    document.StartStyling(start + value);
    document.SetStyleFor(yaml_quoted_value_end(code, value) - value, SCE_YAML_TEXT);
  }
}

struct Mode {
  const Lexilla::LexerModule* module = nullptr;
  const Styles* styles = nullptr;
  const char* words = nullptr;
};

Mode mode_for(plainroot_source_language_v1 language) {
  switch (language) {
    case PLAINROOT_SOURCE_BASH: return {&lmBash, &bash,
        "case coproc do done elif else esac fi for function if in select then time until while"};
    case PLAINROOT_SOURCE_PYTHON: return {&lmPython, &python,
        "False None True and as assert async await break class continue def del elif else except "
        "finally for from global if import in is lambda nonlocal not or pass raise return try while with yield"};
    case PLAINROOT_SOURCE_LUA: return {&lmLua, &lua,
        "and break do else elseif end false for function goto if in local nil not or repeat return then true until while"};
    case PLAINROOT_SOURCE_CSS: return {&lmCss, &css};
    case PLAINROOT_SOURCE_MARKDOWN: return {&lmMarkdown, &markdown};
    case PLAINROOT_SOURCE_JSON: return {&lmJSON, &json, "true false null"};
    case PLAINROOT_SOURCE_XML: return {&lmXML, &xml};
    case PLAINROOT_SOURCE_YAML: return {&lmYAML, &yaml, "true True TRUE false False FALSE null Null NULL ~"};
    case PLAINROOT_SOURCE_GETTEXT: return {&lmPO, &po};
    case PLAINROOT_SOURCE_INI: return {&lmProps, &ini};
    case PLAINROOT_SOURCE_MAKE: return {&lmMake, &make};
    case PLAINROOT_SOURCE_CMAKE: return {&lmCmake, &cmake,
        "add_compile_definitions add_compile_options add_custom_command add_custom_target "
        "add_executable add_library add_subdirectory add_test cmake_minimum_required configure_file "
        "enable_testing execute_process find_package include install message option project set "
        "target_compile_definitions target_compile_features target_include_directories "
        "target_link_libraries target_sources unset"};
    default: return {};
  }
}

}  // namespace

bool has_lexer(plainroot_source_language_v1 language) {
  return mode_for(language).module != nullptr;
}

plainroot_source_result_v1 highlight_lexer(plainroot_source_language_v1 language,
                                           std::string_view text, Sink sink) {
  const auto mode = mode_for(language);
  if (!mode.module || text.empty()) return PLAINROOT_SOURCE_OK;
  const auto release = [](Scintilla::ILexer5* lexer) { lexer->Release(); };
  const std::unique_ptr<Scintilla::ILexer5, decltype(release)> lexer(mode.module->Create(), release);
  if (mode.words) lexer->WordListSet(0, mode.words);
  if (language == PLAINROOT_SOURCE_BASH) lexer->PropertySet("lexer.bash.styling.inside.string", "1");
  if (language == PLAINROOT_SOURCE_PYTHON) lexer->PropertySet("lexer.python.unicode.identifiers", "1");
  LexerDocument document(text);
  lexer->Lex(0, document.Length(), 0, &document);
  if (document.status() == SC_STATUS_BADALLOC) return PLAINROOT_SOURCE_OUT_OF_MEMORY;
  if (document.status() != SC_STATUS_OK) return PLAINROOT_SOURCE_OK;

  if (language == PLAINROOT_SOURCE_YAML) complete_yaml_styles(document, text);

  Sci_Position span_start = 0;
  auto span_role = (*mode.styles)[static_cast<unsigned char>(document.StyleAt(0))];
  for (Sci_Position pos = 0; pos < document.Length();) {
    const auto role = (*mode.styles)[static_cast<unsigned char>(document.StyleAt(pos))];
    if (role != span_role) {
      if (span_role && !sink.emit(span_start, pos, span_role)) return PLAINROOT_SOURCE_CANCELED;
      span_start = pos;
      span_role = role;
    }
    Sci_Position width = 0;
    document.GetCharacterAndWidth(pos, &width);
    pos += width;
  }
  if (span_role && !sink.emit(span_start, text.size(), span_role)) return PLAINROOT_SOURCE_CANCELED;
  return PLAINROOT_SOURCE_OK;
}

}  // namespace plainroot::source
