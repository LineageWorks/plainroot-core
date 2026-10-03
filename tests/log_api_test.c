#include <lattice/core/log.h>

#include "stderr_capture.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fail(const char *message) {
  fprintf(stderr, "C logging API test failed: %s\n", message);
  return 1;
}

static size_t count_newlines(const char *text) {
  size_t count = 0;
  for (const char *cursor = text; *cursor != '\0'; ++cursor)
    if (*cursor == '\n') ++count;
  return count;
}

int main(void) {
  if (lattice_core_abi_version() != LATTICE_CORE_ABI_VERSION)
    return fail("unexpected ABI version");
  if (lattice_log_write_v1(LATTICE_LOG_LEVEL_INFO, "test", "early", NULL, 0) !=
      LATTICE_LOG_RESULT_NOT_CONFIGURED)
    return fail("writes before configuration must be rejected");

  lattice_log_config_v1 config = {0};
  config.struct_size = sizeof(config);
  config.minimum_level = LATTICE_LOG_LEVEL_WARN;
  config.application_name = "lattice-core-test";
  char error[128] = {0};

  if (lattice_log_configure_v1(&config, error, sizeof(error)) !=
      LATTICE_LOG_RESULT_OK)
    return fail("valid configuration was rejected");
  if (lattice_log_should_write_v1(LATTICE_LOG_LEVEL_INFO) != 0 ||
      lattice_log_should_write_v1(LATTICE_LOG_LEVEL_WARN) == 0)
    return fail("minimum severity filter is incorrect");

  stderr_capture capture;
  if (!stderr_capture_begin(&capture))
    return fail("could not capture stderr");

  lattice_log_field_v1 fields[2] = {0};
  fields[0].struct_size = sizeof(fields[0]);
  fields[0].key = "output_id";
  fields[0].type = LATTICE_LOG_VALUE_UINT64;
  fields[0].value.uint64_value = 7;
  fields[1].struct_size = sizeof(fields[1]);
  fields[1].key = "detail";
  fields[1].type = LATTICE_LOG_VALUE_STRING;
  fields[1].value.string_value = "first\nsecond";

  const int filtered = lattice_log_write_v1(
      LATTICE_LOG_LEVEL_INFO, "panel", "filtered", NULL, 0);
  const int warning = lattice_log_write_v1(
      LATTICE_LOG_LEVEL_WARN, "panel", "output connected\nextra", fields, 2);
  const int error_result = lattice_log_write_v1(
      LATTICE_LOG_LEVEL_ERROR, "panel", "output failed", NULL, 0);

  lattice_log_field_v1 invalid_field = fields[0];
  invalid_field.key = "output id";
  const int invalid_key = lattice_log_write_v1(
      LATTICE_LOG_LEVEL_WARN, "panel", "invalid key", &invalid_field, 1);
  invalid_field = fields[0];
  invalid_field.struct_size = 1;
  const int invalid_field_size = lattice_log_write_v1(
      LATTICE_LOG_LEVEL_WARN, "panel", "invalid field size", &invalid_field, 1);
  const int invalid_component = lattice_log_write_v1(
      LATTICE_LOG_LEVEL_WARN, "panel debug", "invalid component", NULL, 0);
  const int too_many_fields = lattice_log_write_v1(
      LATTICE_LOG_LEVEL_WARN, "panel", "too many fields", fields, 65);

  lattice_log_config_v1 invalid = config;
  invalid.flags = 1;
  const int invalid_reconfigure = lattice_log_configure_v1(
      &invalid, error, sizeof(error));
  const int retained_logger =
      lattice_log_should_write_v1(LATTICE_LOG_LEVEL_WARN);

  lattice_log_config_v1 debug_config = config;
  debug_config.minimum_level = LATTICE_LOG_LEVEL_DEBUG;
  debug_config.application_name = "lattice-core-test-next";
  const int reconfigured = lattice_log_configure_v1(
      &debug_config, error, sizeof(error));
  const int debug_enabled =
      lattice_log_should_write_v1(LATTICE_LOG_LEVEL_DEBUG);
  const int debug_result = lattice_log_write_v1(
      LATTICE_LOG_LEVEL_DEBUG, "core", "debug enabled", NULL, 0);
  const int flushed = lattice_log_flush_v1();
  lattice_log_shutdown_v1();
  const int shutdown_result = lattice_log_flush_v1();

  char *output = stderr_capture_end(&capture);
  stderr_capture_dispose(&capture);
  if (output == NULL) return fail("could not read captured stderr");

  const int output_ok =
      strstr(output, "[warning] [lattice-core-test] [panel] ") != NULL &&
      strstr(output, "output connected\\nextra output_id=7 detail=\"first\\nsecond\"") != NULL &&
      strstr(output, "[error] [lattice-core-test] [panel] output failed") != NULL &&
      strstr(output, "[debug] [lattice-core-test-next] [core] debug enabled") != NULL &&
      strstr(output, "filtered") == NULL && count_newlines(output) == 3;
  free(output);

  if (filtered != LATTICE_LOG_RESULT_OK || warning != LATTICE_LOG_RESULT_OK ||
      error_result != LATTICE_LOG_RESULT_OK)
    return fail("write returned an unexpected status");
  if (invalid_key != LATTICE_LOG_RESULT_INVALID_ARGUMENT ||
      invalid_field_size != LATTICE_LOG_RESULT_INVALID_ARGUMENT ||
      invalid_component != LATTICE_LOG_RESULT_INVALID_ARGUMENT ||
      too_many_fields != LATTICE_LOG_RESULT_INVALID_ARGUMENT)
    return fail("malformed fields or component were accepted");
  if (invalid_reconfigure != LATTICE_LOG_RESULT_INVALID_ARGUMENT ||
      retained_logger == 0)
    return fail("invalid reconfiguration did not preserve active logger");
  if (reconfigured != LATTICE_LOG_RESULT_OK || debug_enabled == 0 ||
      debug_result != LATTICE_LOG_RESULT_OK || flushed != LATTICE_LOG_RESULT_OK)
    return fail("reconfiguration, debug write, or flush failed");
  if (shutdown_result != LATTICE_LOG_RESULT_NOT_CONFIGURED)
    return fail("shutdown did not clear active logger");
  if (!output_ok) return fail("severity, fields, escaping, or filtering output is wrong");
  return 0;
}
