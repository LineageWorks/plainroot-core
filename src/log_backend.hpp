#pragma once

#include <plainroot/core/log.h>

#include <memory>
#include <string>

namespace plainroot::core::logging::internal {

class Backend {
 public:
  virtual ~Backend() = default;
  virtual bool write(plainroot_log_level_v1 level, const char* component,
                     const char* message,
                     const plainroot_log_field_v1* fields,
                     size_t field_count) noexcept = 0;
  virtual bool flush() noexcept = 0;
};

std::shared_ptr<Backend> create_spdlog_backend(
    const std::string& application_name, plainroot_log_level_v1 minimum_level);

bool is_valid_level(plainroot_log_level_v1 level);
bool is_valid_identifier(const char* value, size_t maximum_length);

}  // namespace plainroot::core::logging::internal
