#pragma once

#include <ILexer.h>

#include <string>
#include <string_view>
#include <vector>

namespace plainroot::source {

class LexerDocument final : public Scintilla::IDocument {
 public:
  explicit LexerDocument(std::string_view text);

  int SCI_METHOD Version() const override;
  void SCI_METHOD SetErrorStatus(int status) override;
  Sci_Position SCI_METHOD Length() const override;
  void SCI_METHOD GetCharRange(char* buffer, Sci_Position start, Sci_Position length) const override;
  char SCI_METHOD StyleAt(Sci_Position position) const override;
  Sci_Position SCI_METHOD LineFromPosition(Sci_Position position) const override;
  Sci_Position SCI_METHOD LineStart(Sci_Position line) const override;
  int SCI_METHOD GetLevel(Sci_Position line) const override;
  int SCI_METHOD SetLevel(Sci_Position line, int level) override;
  int SCI_METHOD GetLineState(Sci_Position line) const override;
  int SCI_METHOD SetLineState(Sci_Position line, int state) override;
  void SCI_METHOD StartStyling(Sci_Position position) override;
  bool SCI_METHOD SetStyleFor(Sci_Position length, char style) override;
  bool SCI_METHOD SetStyles(Sci_Position length, const char* styles) override;
  void SCI_METHOD DecorationSetCurrentIndicator(int) override {}
  void SCI_METHOD DecorationFillRange(Sci_Position, int, Sci_Position) override {}
  void SCI_METHOD ChangeLexerState(Sci_Position, Sci_Position) override {}
  int SCI_METHOD CodePage() const override;
  bool SCI_METHOD IsDBCSLeadByte(char) const override { return false; }
  const char* SCI_METHOD BufferPointer() override;
  int SCI_METHOD GetLineIndentation(Sci_Position line) override;
  Sci_Position SCI_METHOD LineEnd(Sci_Position line) const override;
  Sci_Position SCI_METHOD GetRelativePosition(Sci_Position position, Sci_Position offset) const override;
  int SCI_METHOD GetCharacterAndWidth(Sci_Position position, Sci_Position* width) const override;

  int status() const { return status_; }

 private:
  struct Line {
    Sci_Position start;
    int state = 0;
    int level;
  };

  std::string text_;
  std::string styles_;
  std::vector<Line> lines_;
  Sci_Position styled_ = 0;
  int status_ = 0;
};

}  // namespace plainroot::source
