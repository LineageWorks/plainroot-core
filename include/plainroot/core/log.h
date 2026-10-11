#ifndef PLAINROOT_CORE_LOG_H
#define PLAINROOT_CORE_LOG_H

#include <stddef.h>
#include <stdint.h>

#if defined _WIN32 || defined __CYGWIN__
#  ifdef PLAINROOT_CORE_BUILD
#    define PLAINROOT_CORE_API __declspec(dllexport)
#  else
#    define PLAINROOT_CORE_API __declspec(dllimport)
#  endif
#elif defined __GNUC__
#  define PLAINROOT_CORE_API __attribute__((visibility("default")))
#else
#  define PLAINROOT_CORE_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define PLAINROOT_CORE_ABI_VERSION 1u

typedef enum plainroot_log_level_v1 {
  PLAINROOT_LOG_LEVEL_TRACE = 0,
  PLAINROOT_LOG_LEVEL_DEBUG = 1,
  PLAINROOT_LOG_LEVEL_INFO = 2,
  PLAINROOT_LOG_LEVEL_WARN = 3,
  PLAINROOT_LOG_LEVEL_ERROR = 4,
  PLAINROOT_LOG_LEVEL_CRITICAL = 5,
  PLAINROOT_LOG_LEVEL_OFF = 6,
} plainroot_log_level_v1;

typedef enum plainroot_log_value_type_v1 {
  PLAINROOT_LOG_VALUE_STRING = 0,
  PLAINROOT_LOG_VALUE_INT64 = 1,
  PLAINROOT_LOG_VALUE_UINT64 = 2,
  PLAINROOT_LOG_VALUE_DOUBLE = 3,
  PLAINROOT_LOG_VALUE_BOOL = 4,
} plainroot_log_value_type_v1;

typedef enum plainroot_log_result_v1 {
  PLAINROOT_LOG_RESULT_OK = 0,
  PLAINROOT_LOG_RESULT_INVALID_ARGUMENT = 1,
  PLAINROOT_LOG_RESULT_NOT_CONFIGURED = 2,
  PLAINROOT_LOG_RESULT_BACKEND_ERROR = 3,
  PLAINROOT_LOG_RESULT_OUT_OF_MEMORY = 4,
  PLAINROOT_LOG_RESULT_INTERNAL_ERROR = 5,
} plainroot_log_result_v1;

typedef struct plainroot_log_config_v1 {
  uint32_t struct_size;
  plainroot_log_level_v1 minimum_level;
  const char *application_name;
  uint32_t flags;
} plainroot_log_config_v1;

/* Keys are limited to 128 characters and use ASCII letters, digits, `_`,
 * `-`, or `.`. At most 64 fields may be attached to one record. */
typedef struct plainroot_log_field_v1 {
  uint32_t struct_size;
  const char *key;
  plainroot_log_value_type_v1 type;
  union {
    const char *string_value;
    int64_t int64_value;
    uint64_t uint64_value;
    double double_value;
    uint8_t bool_value;
  } value;
} plainroot_log_field_v1;

PLAINROOT_CORE_API uint32_t plainroot_core_abi_version(void);

/* Configure from the application bootstrap before starting worker
 * threads or dependent libraries. Reconfiguration is supported; invalid
 * configuration leaves the previous backend active. The initial backend
 * writes synchronously to stderr. The application name uses the same
 * identifier character set as field keys. `flags` must be zero in ABI v1. */
PLAINROOT_CORE_API plainroot_log_result_v1 plainroot_log_configure_v1(
    const plainroot_log_config_v1 *config, char *error_buffer,
    size_t error_buffer_size);

PLAINROOT_CORE_API int plainroot_log_should_write_v1(plainroot_log_level_v1 level);

/* `component`, `message`, and field values are borrowed for this call only.
 * Field keys should be stable identifiers (letters, digits, `_`, `-`, `.`).
 * Calls before configuration return NOT_CONFIGURED. */
PLAINROOT_CORE_API plainroot_log_result_v1 plainroot_log_write_v1(
    plainroot_log_level_v1 level, const char *component, const char *message,
    const plainroot_log_field_v1 *fields, size_t field_count);

PLAINROOT_CORE_API plainroot_log_result_v1 plainroot_log_flush_v1(void);
PLAINROOT_CORE_API void plainroot_log_shutdown_v1(void);

#ifdef __cplusplus
}
#endif

#endif
