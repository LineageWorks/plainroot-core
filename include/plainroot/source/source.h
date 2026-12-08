/**
 * @file
 * @brief Source language detection, semantic highlighting ranges, and indentation queries.
 *
 * Language detection and indentation queries operate independently of UI
 * widgets. Highlighting reports semantic token byte ranges through a caller
 * callback.
 */

#ifndef PLAINROOT_SOURCE_SOURCE_H
#define PLAINROOT_SOURCE_SOURCE_H

#include <stddef.h>
#include <stdint.h>

#if defined(__GNUC__)
#define PLAINROOT_SOURCE_API __attribute__((visibility("default")))
#else
#define PLAINROOT_SOURCE_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef enum plainroot_source_language_v1 {
  PLAINROOT_SOURCE_TEXT = 0,
  PLAINROOT_SOURCE_C,
  PLAINROOT_SOURCE_CPP,
  PLAINROOT_SOURCE_MESON,
  PLAINROOT_SOURCE_BASH,
  PLAINROOT_SOURCE_PYTHON,
  PLAINROOT_SOURCE_LUA,
  PLAINROOT_SOURCE_JUST,
  PLAINROOT_SOURCE_CSS,
  PLAINROOT_SOURCE_MARKDOWN,
  PLAINROOT_SOURCE_JSON,
  PLAINROOT_SOURCE_GLSL,
  PLAINROOT_SOURCE_XML,
  PLAINROOT_SOURCE_YAML,
  PLAINROOT_SOURCE_GETTEXT,
  PLAINROOT_SOURCE_INI,
  PLAINROOT_SOURCE_MAKE,
  PLAINROOT_SOURCE_CMAKE,
  PLAINROOT_SOURCE_JAVASCRIPT,
  PLAINROOT_SOURCE_TYPESCRIPT,
} plainroot_source_language_v1;

typedef enum plainroot_source_role_v1 {
  PLAINROOT_SOURCE_KEYWORD = 1,
  PLAINROOT_SOURCE_TYPE,
  PLAINROOT_SOURCE_LITERAL,
  PLAINROOT_SOURCE_STRING,
  PLAINROOT_SOURCE_COMMENT,
  PLAINROOT_SOURCE_DIRECTIVE,
  PLAINROOT_SOURCE_PROPERTY,
} plainroot_source_role_v1;

typedef enum plainroot_source_result_v1 {
  PLAINROOT_SOURCE_OK = 0,
  PLAINROOT_SOURCE_INVALID_ARGUMENT,
  PLAINROOT_SOURCE_TOO_LARGE,
  PLAINROOT_SOURCE_CANCELED,
  PLAINROOT_SOURCE_OUT_OF_MEMORY,
} plainroot_source_result_v1;

#define PLAINROOT_SOURCE_MAX_HIGHLIGHT_BYTES (1024u * 1024u)

typedef struct plainroot_source_token_v1 {
  uint32_t struct_size;
  uint32_t role;
  size_t offset;
  size_t length;
} plainroot_source_token_v1;

/** Runs synchronously on the caller's thread. Byte ranges are nonempty,
 * nonoverlapping, and in source order. The token is borrowed until the
 * callback returns. Return zero from the sink to stop scanning. The sink
 * must not throw exceptions. */
typedef int (*plainroot_source_token_sink_v1)(
    const plainroot_source_token_v1 *token, void *user_data);

PLAINROOT_SOURCE_API plainroot_source_language_v1 plainroot_source_language_from_label_v1(
    const char *label, size_t size);
PLAINROOT_SOURCE_API plainroot_source_language_v1 plainroot_source_detect_language_v1(
    const char *path, size_t path_size, const char *source, size_t source_size);

/** Returns a static ASCII language ID. Out-of-range values return "text". */
PLAINROOT_SOURCE_API const char *plainroot_source_language_id_v1(plainroot_source_language_v1 language);

PLAINROOT_SOURCE_API int plainroot_source_supports_highlighting_v1(plainroot_source_language_v1 language);

/** Input is UTF-8 and borrowed for the duration of the call. All functions
 * are reentrant. Producers can call highlighting on a worker thread. */
PLAINROOT_SOURCE_API plainroot_source_result_v1 plainroot_source_highlight_v1(
    plainroot_source_language_v1 language, const char *source, size_t size,
    plainroot_source_token_sink_v1 sink, void *user_data);

typedef struct plainroot_source_indent_v1 {
  uint32_t struct_size;
  uint32_t extra_level;
  size_t prefix_bytes;
} plainroot_source_indent_v1;

/** Recommend indentation for a newline after the supplied logical line prefix.
 * The maximum input is 16 KiB. The result preserves leading spaces and tabs
 * and may request one extra level. Callers choose the width of that level.
 * Unsupported languages return a zero-width recommendation. */
PLAINROOT_SOURCE_API plainroot_source_result_v1 plainroot_source_indent_after_v1(
    plainroot_source_language_v1 language, const char *line, size_t size,
    plainroot_source_indent_v1 *indent);

#ifdef __cplusplus
}
#endif

#endif
