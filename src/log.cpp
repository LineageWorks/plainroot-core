#include "log_backend.hpp"

#include <algorithm>
#include <cstring>
#include <exception>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <string_view>

namespace {

using plainroot::core::logging::internal::Backend;

struct LoggerState {
  std::mutex mutex;
  std::shared_ptr<Backend> backend;
  plainroot_log_level_v1 minimum_level = PLAINROOT_LOG_LEVEL_OFF;
};

LoggerState& state() {
  static LoggerState logger_state;
  return logger_state;
}

void set_error(char* output, size_t size, std::string_view message) {
  if (output == nullptr || size == 0) return;
  const size_t count = std::min(size - 1, message.size());
  std::memcpy(output, message.data(), count);
  output[count] = '\0';
}

bool valid_level(plainroot_log_level_v1 level) {
  return plainroot::core::logging::internal::is_valid_level(level);
}

bool valid_fields(const plainroot_log_field_v1* fields, size_t field_count) {
  if (field_count > 64 || (field_count != 0 && fields == nullptr)) return false;
  for (size_t i = 0; i < field_count; ++i) {
    const auto& field = fields[i];
    if (field.struct_size < sizeof(plainroot_log_field_v1) ||
        !plainroot::core::logging::internal::is_valid_identifier(field.key,
                                                                128))
      return false;
    switch (field.type) {
      case PLAINROOT_LOG_VALUE_STRING:
        if (field.value.string_value == nullptr) return false;
        break;
      case PLAINROOT_LOG_VALUE_INT64:
      case PLAINROOT_LOG_VALUE_UINT64:
      case PLAINROOT_LOG_VALUE_DOUBLE:
        break;
      case PLAINROOT_LOG_VALUE_BOOL:
        if (field.value.bool_value > 1) return false;
        break;
      default: return false;
    }
  }
  return true;
}

}  // namespace

extern "C" uint32_t plainroot_core_abi_version(void) {
  return PLAINROOT_CORE_ABI_VERSION;
}

extern "C" plainroot_log_result_v1 plainroot_log_configure_v1(
    const plainroot_log_config_v1* config, char* error_buffer,
    size_t error_buffer_size) {
  if (error_buffer != nullptr && error_buffer_size != 0)
    error_buffer[0] = '\0';
  if (config == nullptr || config->struct_size < sizeof(*config) ||
      !plainroot::core::logging::internal::is_valid_identifier(
          config->application_name, 128) ||
      !valid_level(config->minimum_level) || config->flags != 0) {
    set_error(error_buffer, error_buffer_size, "invalid logging configuration");
    return PLAINROOT_LOG_RESULT_INVALID_ARGUMENT;
  }
  try {
    auto backend = plainroot::core::logging::internal::create_spdlog_backend(
        config->application_name, config->minimum_level);
    auto& logger_state = state();
    std::lock_guard lock(logger_state.mutex);
    logger_state.backend = std::move(backend);
    logger_state.minimum_level = config->minimum_level;
    return PLAINROOT_LOG_RESULT_OK;
  } catch (const std::bad_alloc&) {
    set_error(error_buffer, error_buffer_size,
              "out of memory while configuring logging");
    return PLAINROOT_LOG_RESULT_OUT_OF_MEMORY;
  } catch (const std::exception& exception) {
    set_error(error_buffer, error_buffer_size, exception.what());
    return PLAINROOT_LOG_RESULT_BACKEND_ERROR;
  } catch (...) {
    set_error(error_buffer, error_buffer_size,
              "unexpected error while configuring logging");
    return PLAINROOT_LOG_RESULT_INTERNAL_ERROR;
  }
}

extern "C" int plainroot_log_should_write_v1(plainroot_log_level_v1 level) {
  if (!valid_level(level) || level == PLAINROOT_LOG_LEVEL_OFF) return 0;
  try {
    auto& logger_state = state();
    std::lock_guard lock(logger_state.mutex);
    return logger_state.backend != nullptr &&
           level >= logger_state.minimum_level;
  } catch (...) {
    return 0;
  }
}

extern "C" plainroot_log_result_v1 plainroot_log_write_v1(
    plainroot_log_level_v1 level, const char* component, const char* message,
    const plainroot_log_field_v1* fields, size_t field_count) {
  if (!valid_level(level) || level == PLAINROOT_LOG_LEVEL_OFF ||
      !plainroot::core::logging::internal::is_valid_identifier(component, 128) ||
      message == nullptr ||
      !valid_fields(fields, field_count))
    return PLAINROOT_LOG_RESULT_INVALID_ARGUMENT;

  try {
    std::shared_ptr<Backend> backend;
    {
      auto& logger_state = state();
      std::lock_guard lock(logger_state.mutex);
      if (logger_state.backend == nullptr)
        return PLAINROOT_LOG_RESULT_NOT_CONFIGURED;
      if (level < logger_state.minimum_level) return PLAINROOT_LOG_RESULT_OK;
      backend = logger_state.backend;
    }
    return backend->write(level, component, message, fields, field_count)
               ? PLAINROOT_LOG_RESULT_OK
               : PLAINROOT_LOG_RESULT_BACKEND_ERROR;
  } catch (const std::bad_alloc&) {
    return PLAINROOT_LOG_RESULT_OUT_OF_MEMORY;
  } catch (...) {
    return PLAINROOT_LOG_RESULT_INTERNAL_ERROR;
  }
}

extern "C" plainroot_log_result_v1 plainroot_log_flush_v1(void) {
  try {
    std::shared_ptr<Backend> backend;
    {
      auto& logger_state = state();
      std::lock_guard lock(logger_state.mutex);
      backend = logger_state.backend;
    }
    if (backend == nullptr) return PLAINROOT_LOG_RESULT_NOT_CONFIGURED;
    return backend->flush() ? PLAINROOT_LOG_RESULT_OK
                            : PLAINROOT_LOG_RESULT_BACKEND_ERROR;
  } catch (...) {
    return PLAINROOT_LOG_RESULT_INTERNAL_ERROR;
  }
}

extern "C" void plainroot_log_shutdown_v1(void) {
  try {
    std::shared_ptr<Backend> backend;
    {
      auto& logger_state = state();
      std::lock_guard lock(logger_state.mutex);
      backend = std::move(logger_state.backend);
      logger_state.minimum_level = PLAINROOT_LOG_LEVEL_OFF;
    }
    if (backend != nullptr) backend->flush();
  } catch (...) {
    // Shutdown must not throw across the C ABI.
  }
}
