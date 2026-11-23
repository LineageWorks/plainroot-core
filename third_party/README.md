# Source lexer provenance

The private source highlighter compiles a subset of Lexilla at
`23a08726504e955e9536f02c8bc50655780aa1fc` (upstream version 5.4.7).
The subset contains the selected lexer modules, their common implementation,
and `SciLexer.h`. Scintilla 5.6.9 supplies the three interface headers.
The release archive SHA-256 is
`1622546ce1d3804b589292f1adae98ad1d87fa8c43bb401edc098adae12dcacb`.

Both subsets retain their upstream copyright and permissive license notices.
The installed SDK includes those notices under
`share/licenses/plainroot-source/`. The lexer modules build into the source
library privately. Consumers use byte ranges from the Plainroot C API.
Scoped whitespace attributes preserve two upstream files byte for byte.

- [Lexilla source](https://github.com/ScintillaOrg/lexilla/tree/23a08726504e955e9536f02c8bc50655780aa1fc)
- [Scintilla release archive](https://www.scintilla.org/scintilla569.tgz)
