#include "lexer_document.hpp"

#include <Scintilla.h>

#include <algorithm>
#include <cstring>

namespace plainroot::source {
namespace {

bool continuation(unsigned char value) { return (value & 0xc0) == 0x80; }

}  // namespace

LexerDocument::LexerDocument(std::string_view text)
    : text_(text), styles_(text.size(), '\0'), lines_{{0, 0, SC_FOLDLEVELBASE}} {
  for (Sci_Position pos = 0; pos < Length(); ++pos) {
    if (text_[pos] == '\r' && pos + 1 < Length() && text_[pos + 1] == '\n') ++pos;
    if (text_[pos] == '\n' || text_[pos] == '\r')
      lines_.push_back({pos + 1, 0, SC_FOLDLEVELBASE});
  }
}

int LexerDocument::Version() const { return Scintilla::dvRelease4; }
void LexerDocument::SetErrorStatus(int status) { status_ = status; }
Sci_Position LexerDocument::Length() const { return static_cast<Sci_Position>(text_.size()); }
int LexerDocument::CodePage() const { return SC_CP_UTF8; }
const char* LexerDocument::BufferPointer() { return text_.c_str(); }

void LexerDocument::GetCharRange(char* buffer, Sci_Position start, Sci_Position length) const {
  if (start >= 0 && length > 0 && start <= Length() && length <= Length() - start)
    std::memcpy(buffer, text_.data() + start, length);
}

char LexerDocument::StyleAt(Sci_Position position) const {
  return position >= 0 && position < Length() ? styles_[position] : 0;
}

Sci_Position LexerDocument::LineFromPosition(Sci_Position position) const {
  const auto found = std::upper_bound(lines_.begin(), lines_.end(), std::max(position, Sci_Position{0}),
      [](Sci_Position pos, const Line& line) { return pos < line.start; });
  return found - lines_.begin() - 1;
}

Sci_Position LexerDocument::LineStart(Sci_Position line) const {
  if (line < 0) return 0;
  const auto index = static_cast<size_t>(line);
  return index < lines_.size() ? lines_[index].start : Length();
}

Sci_Position LexerDocument::LineEnd(Sci_Position line) const {
  if (line < 0) return 0;
  const auto start = LineStart(line);
  auto end = LineStart(line + 1);
  while (end > start && (text_[end - 1] == '\r' || text_[end - 1] == '\n')) --end;
  return end;
}

int LexerDocument::GetLineIndentation(Sci_Position line) {
  int width = 0;
  const auto end = LineEnd(line);
  for (auto pos = LineStart(line); pos < end; ++pos) {
    if (text_[pos] == ' ') ++width;
    else if (text_[pos] == '\t') width += 8 - width % 8;
    else break;
  }
  return width;
}

int LexerDocument::GetLevel(Sci_Position line) const {
  const auto index = static_cast<size_t>(line);
  return index < lines_.size() ? lines_[index].level : SC_FOLDLEVELBASE;
}

int LexerDocument::SetLevel(Sci_Position line, int level) {
  const auto previous = GetLevel(line);
  const auto index = static_cast<size_t>(line);
  if (index < lines_.size()) lines_[index].level = level;
  return previous;
}

int LexerDocument::GetLineState(Sci_Position line) const {
  const auto index = static_cast<size_t>(line);
  return index < lines_.size() ? lines_[index].state : 0;
}

int LexerDocument::SetLineState(Sci_Position line, int state) {
  const auto previous = GetLineState(line);
  const auto index = static_cast<size_t>(line);
  if (index < lines_.size()) lines_[index].state = state;
  return previous;
}

void LexerDocument::StartStyling(Sci_Position position) {
  styled_ = std::clamp(position, Sci_Position{0}, Length());
}

bool LexerDocument::SetStyleFor(Sci_Position length, char style) {
  if (length < 0 || length > Length() - styled_) return false;
  std::fill_n(styles_.data() + styled_, length, style);
  styled_ += length;
  return true;
}

bool LexerDocument::SetStyles(Sci_Position length, const char* styles) {
  if (length < 0 || length > Length() - styled_) return false;
  std::copy_n(styles, length, styles_.data() + styled_);
  styled_ += length;
  return true;
}

int LexerDocument::GetCharacterAndWidth(Sci_Position position, Sci_Position* width) const {
  if (width) *width = 1;
  if (position < 0 || position >= Length()) return 0;
  const auto lead = static_cast<unsigned char>(text_[position]);
  if (lead < 0xc2 || lead > 0xf4) return lead;
  const Sci_Position bytes = lead < 0xe0 ? 2 : lead < 0xf0 ? 3 : 4;
  if (bytes > Length() - position) return lead;
  int codepoint = lead & (0x7f >> bytes);
  for (Sci_Position offset = 1; offset < bytes; ++offset) {
    const auto next = static_cast<unsigned char>(text_[position + offset]);
    if (!continuation(next)) return lead;
    codepoint = (codepoint << 6) | (next & 0x3f);
  }
  if (width) *width = bytes;
  return codepoint;
}

Sci_Position LexerDocument::GetRelativePosition(Sci_Position position, Sci_Position offset) const {
  if (position < 0 || position > Length()) return -1;
  while (offset > 0 && position < Length()) {
    Sci_Position width = 0;
    GetCharacterAndWidth(position, &width);
    position += width;
    --offset;
  }
  while (offset < 0 && position > 0) {
    --position;
    while (position > 0 && continuation(text_[position])) --position;
    ++offset;
  }
  return offset == 0 ? position : -1;
}

}  // namespace plainroot::source
