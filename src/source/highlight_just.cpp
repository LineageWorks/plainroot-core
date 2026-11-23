#include "source_internal.hpp"

#include <vector>

namespace plainroot::source {
namespace {

bool name_byte(char value) {
  return (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z') ||
         (value >= '0' && value <= '9') || value == '_' || value == '-';
}

size_t name_end(std::string_view line) {
  size_t end = line.starts_with('@') ? 1 : 0;
  const auto first = end;
  while (end < line.size() && name_byte(line[end])) ++end;
  return end > first ? end : 0;
}

size_t unquoted(std::string_view text, std::string_view delimiter) {
  char quote = 0;
  for (size_t pos = 0; pos < text.size(); ++pos) {
    const char value = text[pos];
    if (quote) {
      if (quote == '"' && value == '\\' && pos + 1 < text.size()) ++pos;
      else if (value == quote) quote = 0;
    } else if (text.substr(pos).starts_with(delimiter)) {
      return pos;
    } else if (value == '"' || value == '\'') {
      quote = value;
    }
  }
  return text.npos;
}

bool is_directive(std::string_view name) {
  return name == "alias" || name == "export" || name == "import" ||
         name == "mod" || name == "set";
}

struct Interpolation {
  size_t start;
  size_t end;
};

std::vector<Interpolation> interpolations(std::string_view body) {
  std::vector<Interpolation> ranges;
  size_t pos = 0;
  while ((pos = body.find("{{", pos)) != body.npos) {
    if (body.substr(pos).starts_with("{{{{")) {
      pos += 4;
      continue;
    }
    const auto tail = body.substr(pos + 2);
    const auto close = unquoted(tail, "}}");
    if (close == tail.npos) break;
    const auto end = pos + close + 4;
    ranges.push_back({pos, end});
    pos = end;
  }
  return ranges;
}

struct RecipeBody {
  Sink sink;
  size_t offset;
  std::vector<Interpolation> ranges;
  size_t next = 0;

  bool emit_interpolation() {
    const auto span = ranges[next++];
    return sink.emit(offset + span.start, offset + span.end, PLAINROOT_SOURCE_DIRECTIVE);
  }

  static int shell_token(const plainroot_source_token_v1* token, void* data) {
    auto& body = *static_cast<RecipeBody*>(data);
    auto start = token->offset;
    const auto end = start + token->length;
    if (body.next && start < body.ranges[body.next - 1].end)
      start = body.ranges[body.next - 1].end;
    while (body.next < body.ranges.size() && body.ranges[body.next].start < end) {
      const auto span = body.ranges[body.next];
      if (span.start > start && !body.sink.emit(body.offset + start, body.offset + span.start, token->role))
        return 0;
      if (!body.emit_interpolation()) return 0;
      start = span.end;
    }
    return start >= end || body.sink.emit(body.offset + start, body.offset + end, token->role);
  }
};

plainroot_source_result_v1 highlight_body(std::string_view text, size_t offset, Sink sink) {
  RecipeBody body{sink, offset, interpolations(text)};
  const auto result = highlight_lexer(PLAINROOT_SOURCE_BASH, text, {RecipeBody::shell_token, &body});
  if (result != PLAINROOT_SOURCE_OK) return result;
  while (body.next < body.ranges.size())
    if (!body.emit_interpolation()) return PLAINROOT_SOURCE_CANCELED;
  return PLAINROOT_SOURCE_OK;
}

size_t next_line(std::string_view text, size_t pos) {
  const auto end = text.find_first_of("\r\n", pos);
  if (end == text.npos) return text.size();
  return end + (text.substr(end).starts_with("\r\n") ? 2 : 1);
}

bool indented(char value) { return value == ' ' || value == '\t'; }

}  // namespace

bool just_recipe_header(std::string_view line) {
  const auto end = name_end(line);
  if (!end || is_directive(line.substr(0, end))) return false;
  const auto tail = line.substr(end);
  const auto colon = unquoted(tail, ":");
  const auto comment = unquoted(tail, "#");
  return colon != tail.npos && colon < comment && !tail.substr(colon).starts_with(":=");
}

plainroot_source_result_v1 highlight_just(std::string_view text, Sink sink) {
  bool recipe = false;
  for (size_t start = 0; start < text.size();) {
    auto end = next_line(text, start);
    if (recipe && indented(text[start])) {
      while (end < text.size() && (indented(text[end]) || text[end] == '\r' || text[end] == '\n'))
        end = next_line(text, end);
      const auto result = highlight_body(text.substr(start, end - start), start, sink);
      if (result != PLAINROOT_SOURCE_OK) return result;
    } else {
      auto line = text.substr(start, end - start);
      line = line.substr(0, line.find_first_of("\r\n"));
      if (line.empty()) {
        start = end;
        continue;
      }
      const auto name = name_end(line);
      const auto note = unquoted(line, "#");
      recipe = just_recipe_header(line);
      if (recipe || (name && is_directive(line.substr(0, name)))) {
        if (!sink.emit(start, start + name, recipe ? PLAINROOT_SOURCE_PROPERTY : PLAINROOT_SOURCE_KEYWORD))
          return PLAINROOT_SOURCE_CANCELED;
      } else if (line.starts_with('[')) {
        const auto close = unquoted(line, "]");
        if (close != line.npos && close < note && !sink.emit(start, start + close + 1, PLAINROOT_SOURCE_DIRECTIVE))
          return PLAINROOT_SOURCE_CANCELED;
      }
      if (note != line.npos &&
          !sink.emit(start + note, start + line.size(), PLAINROOT_SOURCE_COMMENT))
        return PLAINROOT_SOURCE_CANCELED;
    }
    start = end;
  }
  return PLAINROOT_SOURCE_OK;
}

}  // namespace plainroot::source
