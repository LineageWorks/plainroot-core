#include <plainroot/source/source.h>

#include <stdio.h>
#include <string.h>

struct spans {
  const unsigned char *text;
  size_t length;
  size_t end;
  unsigned char roles[2048];
};

static int boundary(const struct spans *spans, size_t offset) {
  return offset == spans->length || (spans->text[offset] & 0xc0u) != 0x80u;
}

static int collect(const plainroot_source_token_v1 *token, void *data) {
  struct spans *spans = data;
  if (token->struct_size != sizeof(*token) ||
      token->offset < spans->end || token->offset > spans->length ||
      !token->length || token->length > spans->length - token->offset ||
      !boundary(spans, token->offset) || !boundary(spans, token->offset + token->length))
    return 0;
  memset(spans->roles + token->offset, (int)token->role, token->length);
  spans->end = token->offset + token->length;
  return 1;
}

static int has_role(const struct spans *spans, const char *word, plainroot_source_role_v1 role) {
  const size_t length = strlen(word);
  for (size_t pos = 0; pos + length <= spans->length; ++pos) {
    if (memcmp(spans->text + pos, word, length) != 0) continue;
    size_t offset = 0;
    while (offset < length && spans->roles[pos + offset] == role) ++offset;
    if (offset == length) return 1;
  }
  return 0;
}

static int stop(const plainroot_source_token_v1 *token, void *data) {
  (void)token;
  size_t *calls = data;
  ++*calls;
  return 0;
}

struct sample {
  const char *filename;
  const char *label;
  plainroot_source_language_v1 language;
  struct {
    const char *word;
    plainroot_source_role_v1 role;
  } expected[5];
};

static int check_sample(const char *root, const struct sample *sample) {
  char path[4096];
  const int needed = snprintf(path, sizeof(path), "%s/%s", root, sample->filename);
  if (needed < 0 || (size_t)needed >= sizeof(path)) return 0;
  FILE *file = fopen(path, "rb");
  if (!file) return 0;
  char text[2048];
  size_t length = fread(text, 1, sizeof(text), file);
  const int complete = !ferror(file) && feof(file);
  fclose(file);
  if (!complete || !length ||
      plainroot_source_detect_language_v1(sample->filename, strlen(sample->filename), text, length) != sample->language ||
      plainroot_source_language_from_label_v1(sample->label, strlen(sample->label)) != sample->language ||
      !plainroot_source_supports_highlighting_v1(sample->language))
    return 0;
  struct spans spans = {.text = (const unsigned char *)text, .length = length};
  if (plainroot_source_highlight_v1(sample->language, text, length, collect, &spans) != PLAINROOT_SOURCE_OK)
    return 0;
  for (size_t i = 0; i < sizeof(sample->expected) / sizeof(sample->expected[0]); ++i) {
    const char *word = sample->expected[i].word;
    if (word && !has_role(&spans, word, sample->expected[i].role)) {
      fprintf(stderr, "%s expected role %u for %s\n", sample->filename, sample->expected[i].role, word);
      return 0;
    }
  }
  for (size_t prefix = 1; prefix < length; ++prefix) {
    if (!boundary(&spans, prefix)) continue;
    struct spans partial = {.text = spans.text, .length = prefix};
    if (plainroot_source_highlight_v1(sample->language, text, prefix, collect, &partial) !=
        PLAINROOT_SOURCE_OK) {
      fprintf(stderr, "%s failed at the %zu-byte editing prefix\n", sample->filename, prefix);
      return 0;
    }
  }
  size_t calls = 0;
  return plainroot_source_highlight_v1(sample->language, text, length, stop, &calls) ==
             PLAINROOT_SOURCE_CANCELED && calls == 1;
}

int main(int argc, char **argv) {
  if (argc != 2) return 1;
  const struct sample samples[] = {
    {"stage.sh", "shell", PLAINROOT_SOURCE_BASH, {
      {"then", PLAINROOT_SOURCE_KEYWORD}, {"${PWD}", PLAINROOT_SOURCE_PROPERTY},
      {"'EOF_STAGE'", PLAINROOT_SOURCE_DIRECTIVE}, {"café: $value", PLAINROOT_SOURCE_STRING}}},
    {"generate.py", "py", PLAINROOT_SOURCE_PYTHON, {
      {"@fixture", PLAINROOT_SOURCE_DIRECTIVE}, {"def", PLAINROOT_SOURCE_KEYWORD},
      {"staged\nfixture for café", PLAINROOT_SOURCE_STRING}}},
    {"clock.lua", "lua", PLAINROOT_SOURCE_LUA, {
      {"-- Clock", PLAINROOT_SOURCE_COMMENT}, {"local", PLAINROOT_SOURCE_KEYWORD},
      {"label", PLAINROOT_SOURCE_PROPERTY}, {"ساعة", PLAINROOT_SOURCE_STRING},
      {"60", PLAINROOT_SOURCE_LITERAL}}},
    {"Justfile", "just", PLAINROOT_SOURCE_JUST, {
      {"[positional-arguments]", PLAINROOT_SOURCE_DIRECTIVE}, {"run-ide", PLAINROOT_SOURCE_PROPERTY},
      {"{{quote(invocation_directory())}}", PLAINROOT_SOURCE_DIRECTIVE},
      {"$@", PLAINROOT_SOURCE_PROPERTY}}},
    {"showcase.css", "css", PLAINROOT_SOURCE_CSS, {
      {"showcase-button", PLAINROOT_SOURCE_KEYWORD}, {"--accent", PLAINROOT_SOURCE_PROPERTY},
      {"#6750a4", PLAINROOT_SOURCE_LITERAL}, {"8px", PLAINROOT_SOURCE_LITERAL}}},
    {"roadmap.md", "md", PLAINROOT_SOURCE_MARKDOWN, {
      {"#", PLAINROOT_SOURCE_KEYWORD}, {"**Meson**", PLAINROOT_SOURCE_PROPERTY},
      {"`just run-ide`", PLAINROOT_SOURCE_STRING}, {"```cpp", PLAINROOT_SOURCE_STRING}}},
    {"plugin.json", "json", PLAINROOT_SOURCE_JSON, {
      {"\"id\"", PLAINROOT_SOURCE_PROPERTY}, {"org.plainroot.demo", PLAINROOT_SOURCE_STRING},
      {"true", PLAINROOT_SOURCE_LITERAL}}},
    {"image.vert", "vert", PLAINROOT_SOURCE_GLSL, {
      {"#version", PLAINROOT_SOURCE_DIRECTIVE}, {"layout", PLAINROOT_SOURCE_KEYWORD},
      {"vec2", PLAINROOT_SOURCE_TYPE}}},
    {"protocol.xml", "xml", PLAINROOT_SOURCE_XML, {
      {"<protocol", PLAINROOT_SOURCE_KEYWORD}, {"name", PLAINROOT_SOURCE_PROPERTY},
      {"\"fixture\"", PLAINROOT_SOURCE_STRING}, {"<!-- Wayland", PLAINROOT_SOURCE_COMMENT}}},
    {"openai.yaml", "yml", PLAINROOT_SOURCE_YAML, {
      {"display_name", PLAINROOT_SOURCE_PROPERTY}, {"\"Plainroot café\"", PLAINROOT_SOURCE_STRING},
      {"true", PLAINROOT_SOURCE_LITERAL}, {"-", PLAINROOT_SOURCE_DIRECTIVE},
      {"\"Development\"", PLAINROOT_SOURCE_STRING}}},
    {"ar.po", "pot", PLAINROOT_SOURCE_GETTEXT, {
      {"msgid_plural", PLAINROOT_SOURCE_KEYWORD}, {"msgstr[0]", PLAINROOT_SOURCE_KEYWORD},
      {"ملفًا", PLAINROOT_SOURCE_STRING}}},
    {"fixture.service.in", "desktop", PLAINROOT_SOURCE_INI, {
      {"[Service]", PLAINROOT_SOURCE_KEYWORD}, {"ExecStart", PLAINROOT_SOURCE_PROPERTY}}},
    {"Makefile", "mk", PLAINROOT_SOURCE_MAKE, {
      {"demo", PLAINROOT_SOURCE_KEYWORD}, {"$(CC)", PLAINROOT_SOURCE_PROPERTY}}},
    {"CMakeLists.txt", "cmake", PLAINROOT_SOURCE_CMAKE, {
      {"cmake_minimum_required", PLAINROOT_SOURCE_KEYWORD},
      {"add_executable", PLAINROOT_SOURCE_KEYWORD}, {"\"main.c\"", PLAINROOT_SOURCE_STRING}}},
  };
  for (size_t i = 0; i < sizeof(samples) / sizeof(samples[0]); ++i) {
    if (!check_sample(argv[1], &samples[i])) {
      fprintf(stderr, "Source fixture failed: %s\n", samples[i].filename);
      return 1;
    }
  }
  const char mixed[] = "task:\r\n    echo \"{{foo}} ${shell} {{bar}}\"\r"
                       "    echo '{{{{raw}}' # recipe comment\r\n[unfinished # note]\r\n# eof";
  struct spans spans = {.text = (const unsigned char *)mixed, .length = sizeof(mixed) - 1};
  if (plainroot_source_highlight_v1(PLAINROOT_SOURCE_JUST, mixed, sizeof(mixed) - 1, collect, &spans) !=
          PLAINROOT_SOURCE_OK ||
      !has_role(&spans, "{{foo}}", PLAINROOT_SOURCE_DIRECTIVE) ||
      !has_role(&spans, "{{bar}}", PLAINROOT_SOURCE_DIRECTIVE) ||
      !has_role(&spans, "{{{{raw}}", PLAINROOT_SOURCE_STRING) ||
      !has_role(&spans, "# eof", PLAINROOT_SOURCE_COMMENT))
    return 1;
  return 0;
}
