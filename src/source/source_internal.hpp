#pragma once

#include <plainroot/source/source.h>

#include <string_view>

namespace plainroot::source {

int word_role(plainroot_source_language_v1 language, std::string_view word);

bool has_lexer(plainroot_source_language_v1 language);

struct Sink {
  plainroot_source_token_sink_v1 callback;
  void* user_data;
  bool emit(size_t first, size_t end, uint32_t role) const {
    const plainroot_source_token_v1 token{sizeof(token), role, first, end - first};
    return callback(&token, user_data) != 0;
  }
};

plainroot_source_result_v1 lex(plainroot_source_language_v1 mode,
                              std::string_view text, Sink sink);

plainroot_source_result_v1 highlight_lexer(plainroot_source_language_v1 language,
                                           std::string_view text, Sink sink);

bool just_recipe_header(std::string_view line);
plainroot_source_result_v1 highlight_just(std::string_view text, Sink sink);

#ifdef PLAINROOT_SOURCE_TREE_SITTER_CPP
/* A canceled walk must never be followed by a second token sequence. */
enum class ParseResult { complete, canceled, unavailable };
ParseResult highlight_cpp(std::string_view text, Sink sink);
#endif

}  // namespace plainroot::source
