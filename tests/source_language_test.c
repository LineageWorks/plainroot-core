#include <plainroot/source/source.h>

#include <stdio.h>
#include <string.h>

struct tokens {
  plainroot_source_token_v1 values[32];
  size_t count;
};

static int collect(const plainroot_source_token_v1 *token, void *data) {
  struct tokens *result = data;
  if (result->count == 32u || !token->length ||
      (result->count > 0 &&
       result->values[result->count - 1].offset + result->values[result->count - 1].length >
           token->offset))
    return 0;
  result->values[result->count++] = *token;
  return 1;
}

static int stop(const plainroot_source_token_v1 *token, void *data) {
  (void)token;
  (void)data;
  return 0;
}

static int contains(const struct tokens *tokens, const char *source, const char *word,
                    plainroot_source_role_v1 role) {
  for (size_t i = 0; i < tokens->count; ++i) {
    const plainroot_source_token_v1 *token = &tokens->values[i];
    if (token->role == (uint32_t)role && token->length == strlen(word) &&
        strncmp(source + token->offset, word, token->length) == 0)
      return 1;
  }
  return 0;
}

#define CHECK(condition) do {                                                  \
  if (!(condition)) {                                                          \
    fprintf(stderr, "Line %d: %s\n", __LINE__, #condition);                       \
    return 1;                                                                  \
  }                                                                            \
} while (0)

int main(void) {
  CHECK(plainroot_source_language_from_label_v1(" C++\n", 5) == PLAINROOT_SOURCE_CPP);
  CHECK(plainroot_source_detect_language_v1("src/probe.c", 11, NULL, 0) == PLAINROOT_SOURCE_C);
  CHECK(plainroot_source_detect_language_v1("dsl/meson.build", 15, NULL, 0) == PLAINROOT_SOURCE_MESON);
  CHECK(plainroot_source_detect_language_v1("Justfile", 8, NULL, 0) == PLAINROOT_SOURCE_JUST);
  const char script[] = "#!/usr/bin/env -S python3 -u\n";
  CHECK(plainroot_source_detect_language_v1("sample", 6, script, strlen(script)) == PLAINROOT_SOURCE_PYTHON);
  const char lua_script[] = "#!/usr/bin/env lua5.5\n";
  CHECK(plainroot_source_detect_language_v1("sample", 6, lua_script, strlen(lua_script)) == PLAINROOT_SOURCE_LUA);
  CHECK(strcmp(plainroot_source_language_id_v1(PLAINROOT_SOURCE_GETTEXT), "gettext") == 0);
  CHECK(!plainroot_source_supports_highlighting_v1(PLAINROOT_SOURCE_TEXT));

  const char *js_paths[] = {"index.js", "component.jsx", "module.mjs", "module.cjs"};
  const char *ts_paths[] = {"index.ts", "component.tsx", "module.mts", "module.cts"};
  for (size_t i = 0; i < sizeof(js_paths) / sizeof(js_paths[0]); ++i) {
    CHECK(plainroot_source_detect_language_v1(js_paths[i], strlen(js_paths[i]), NULL, 0) ==
          PLAINROOT_SOURCE_JAVASCRIPT);
    CHECK(plainroot_source_detect_language_v1(ts_paths[i], strlen(ts_paths[i]), NULL, 0) ==
          PLAINROOT_SOURCE_TYPESCRIPT);
  }
  CHECK(plainroot_source_language_from_label_v1("typescript", 10) == PLAINROOT_SOURCE_TYPESCRIPT);
  CHECK(plainroot_source_language_from_label_v1("JS", 2) == PLAINROOT_SOURCE_JAVASCRIPT);
  CHECK(strcmp(plainroot_source_language_id_v1(PLAINROOT_SOURCE_JAVASCRIPT), "javascript") == 0);
  CHECK(plainroot_source_supports_highlighting_v1(PLAINROOT_SOURCE_TYPESCRIPT));
  const char js[] = "#!/usr/bin/env node\n// café\nconst result = true;\n"
                    "let n = 42; const label = `hello\nworld`; /* done */\n";
  struct tokens js_tokens = {0};
  CHECK(plainroot_source_highlight_v1(PLAINROOT_SOURCE_JAVASCRIPT, js, strlen(js),
                                     collect, &js_tokens) == PLAINROOT_SOURCE_OK);
  CHECK(contains(&js_tokens, js, "#!/usr/bin/env node", PLAINROOT_SOURCE_COMMENT));
  CHECK(contains(&js_tokens, js, "// café", PLAINROOT_SOURCE_COMMENT));
  CHECK(contains(&js_tokens, js, "const", PLAINROOT_SOURCE_KEYWORD));
  CHECK(contains(&js_tokens, js, "true", PLAINROOT_SOURCE_LITERAL));
  CHECK(contains(&js_tokens, js, "42", PLAINROOT_SOURCE_LITERAL));
  CHECK(contains(&js_tokens, js, "`hello\nworld`", PLAINROOT_SOURCE_STRING));
  CHECK(contains(&js_tokens, js, "/* done */", PLAINROOT_SOURCE_COMMENT));
  const char ts[] = "interface Value { name: string }\nlet value: number = 1;\n";
  struct tokens ts_tokens = {0};
  CHECK(plainroot_source_highlight_v1(PLAINROOT_SOURCE_TYPESCRIPT, ts, strlen(ts),
                                     collect, &ts_tokens) == PLAINROOT_SOURCE_OK);
  CHECK(contains(&ts_tokens, ts, "interface", PLAINROOT_SOURCE_KEYWORD));
  CHECK(contains(&ts_tokens, ts, "string", PLAINROOT_SOURCE_TYPE));
  CHECK(contains(&ts_tokens, ts, "number", PLAINROOT_SOURCE_TYPE));
  CHECK(plainroot_source_highlight_v1(PLAINROOT_SOURCE_JAVASCRIPT, js, strlen(js),
                                     stop, NULL) == PLAINROOT_SOURCE_CANCELED);

  const char cpp[] = "/* café */\nconstexpr int width = 42;\nauto text = R\"doc(hello)doc\";\n";
  struct tokens cpp_tokens = {0};
  CHECK(plainroot_source_highlight_v1(PLAINROOT_SOURCE_CPP, cpp, strlen(cpp),
                                    collect, &cpp_tokens) == PLAINROOT_SOURCE_OK);
  CHECK(cpp_tokens.values[0].offset == 0 && cpp_tokens.values[0].length == strlen("/* café */"));
  CHECK(contains(&cpp_tokens, cpp, "constexpr", PLAINROOT_SOURCE_KEYWORD));
  CHECK(contains(&cpp_tokens, cpp, "int", PLAINROOT_SOURCE_TYPE));
  CHECK(contains(&cpp_tokens, cpp, "42", PLAINROOT_SOURCE_LITERAL));
  CHECK(contains(&cpp_tokens, cpp, "R\"doc(hello)doc\"", PLAINROOT_SOURCE_STRING));
  CHECK(plainroot_source_highlight_v1(PLAINROOT_SOURCE_CPP, cpp, strlen(cpp),
                                    stop, NULL) == PLAINROOT_SOURCE_CANCELED);

  const char incomplete[] = "const char* text = \"unfinished\n#include <example.h>\n";
  struct tokens incomplete_tokens = {0};
  CHECK(plainroot_source_highlight_v1(PLAINROOT_SOURCE_CPP, incomplete, strlen(incomplete),
                                    collect, &incomplete_tokens) == PLAINROOT_SOURCE_OK);
  CHECK(contains(&incomplete_tokens, incomplete, "\"unfinished", PLAINROOT_SOURCE_STRING));
  CHECK(contains(&incomplete_tokens, incomplete, "#include", PLAINROOT_SOURCE_DIRECTIVE));

  const char c[] = "#include <stdio.h>\nint main(void) { return 0; }\n";
  struct tokens c_tokens = {0};
  CHECK(plainroot_source_highlight_v1(PLAINROOT_SOURCE_C, c, strlen(c),
                                    collect, &c_tokens) == PLAINROOT_SOURCE_OK);
  CHECK(contains(&c_tokens, c, "#include", PLAINROOT_SOURCE_DIRECTIVE));
  CHECK(contains(&c_tokens, c, "return", PLAINROOT_SOURCE_KEYWORD));

  const char meson[] = "project('demo', 'cpp', version: '1') # détail\n";
  struct tokens meson_tokens = {0};
  CHECK(plainroot_source_highlight_v1(PLAINROOT_SOURCE_MESON, meson, strlen(meson),
                                    collect, &meson_tokens) == PLAINROOT_SOURCE_OK);
  CHECK(contains(&meson_tokens, meson, "version", PLAINROOT_SOURCE_PROPERTY));
  CHECK(contains(&meson_tokens, meson, "'demo'", PLAINROOT_SOURCE_STRING));
  CHECK(contains(&meson_tokens, meson, "# détail", PLAINROOT_SOURCE_COMMENT));
  const struct {
    plainroot_source_language_v1 language;
    const char *line;
    size_t prefix;
    uint32_t extra;
  } indents[] = {
    {PLAINROOT_SOURCE_C, "  if (ready) { // }", 2, 1},
    {PLAINROOT_SOURCE_CPP, "\treturn R\"({)\";", 1, 0},
    {PLAINROOT_SOURCE_CPP, "    } else {", 4, 1},
    {PLAINROOT_SOURCE_MESON, "  foreach thing : things", 2, 1},
    {PLAINROOT_SOURCE_MESON, "  value = ['(']", 2, 0},
    {PLAINROOT_SOURCE_BASH, "  if [ -d dir ]; then # shell comment", 2, 1},
    {PLAINROOT_SOURCE_BASH, "  printf \"%s\" \"then\"", 2, 0},
    {PLAINROOT_SOURCE_PYTHON, "    def run(path): # fixture", 4, 1},
    {PLAINROOT_SOURCE_PYTHON, "    return f\"{path}\"", 4, 0},
    {PLAINROOT_SOURCE_PYTHON, "    if \"unfinished:", 4, 0},
    {PLAINROOT_SOURCE_PYTHON, "    value = [", 4, 1},
    {PLAINROOT_SOURCE_LUA, "  if active then -- clock", 2, 1},
    {PLAINROOT_SOURCE_LUA, "  local label = \"{\"", 2, 0},
    {PLAINROOT_SOURCE_JUST, "run-ide *args: # launch", 0, 1},
    {PLAINROOT_SOURCE_JUST, "    @just _run {{path}}", 4, 0},
    {PLAINROOT_SOURCE_JUST, "value := 'https://fixture'", 0, 0},
    {PLAINROOT_SOURCE_CSS, ".showcase { /* } */", 0, 1},
    {PLAINROOT_SOURCE_GLSL, "void main() {", 0, 1},
    {PLAINROOT_SOURCE_TEXT, "  plain {", 0, 0},
  };
  for (size_t i = 0; i < sizeof(indents) / sizeof(indents[0]); ++i) {
    plainroot_source_indent_v1 indent = {sizeof(indent), 0, 0};
    CHECK(plainroot_source_indent_after_v1(indents[i].language, indents[i].line,
                                      strlen(indents[i].line), &indent) == PLAINROOT_SOURCE_OK);
    CHECK(indent.prefix_bytes == indents[i].prefix && indent.extra_level == indents[i].extra);
  }
  CHECK(plainroot_source_highlight_v1(PLAINROOT_SOURCE_CPP, cpp,
                                    PLAINROOT_SOURCE_MAX_HIGHLIGHT_BYTES + 1U, stop, NULL) ==
        PLAINROOT_SOURCE_TOO_LARGE);
  return 0;
}
