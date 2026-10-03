#ifndef LATTICE_CORE_LOG_HPP
#define LATTICE_CORE_LOG_HPP

#include <lattice/core/log.h>

#include <span>
#include <string>
#include <string_view>

namespace lattice::core::logging {

using Level = lattice_log_level_v1;
using Result = lattice_log_result_v1;

struct Configuration {
  std::string_view application_name;
  Level minimum_level = LATTICE_LOG_LEVEL_INFO;
};

inline Result configure(const Configuration& configuration,
                        std::string* error = nullptr) {
  const std::string application_name(configuration.application_name);
  lattice_log_config_v1 config{};
  config.struct_size = sizeof(config);
  config.minimum_level = configuration.minimum_level;
  config.application_name = application_name.c_str();

  char message[512]{};
  const Result result = lattice_log_configure_v1(
      &config, message, sizeof(message));
  if (error != nullptr) *error = message;
  return result;
}

inline bool should_write(Level level) {
  return lattice_log_should_write_v1(level) != 0;
}

inline Result write(Level level, const char* component, const char* message) {
  return lattice_log_write_v1(level, component, message, nullptr, 0);
}

inline Result write(Level level, std::string_view component,
                    std::string_view message) {
  const std::string component_copy(component);
  const std::string message_copy(message);
  return lattice_log_write_v1(level, component_copy.c_str(),
                              message_copy.c_str(), nullptr, 0);
}

inline Result write(Level level, std::string_view component,
                    std::string_view message,
                    std::span<const lattice_log_field_v1> fields) {
  const std::string component_copy(component);
  const std::string message_copy(message);
  return lattice_log_write_v1(level, component_copy.c_str(),
                              message_copy.c_str(), fields.data(),
                              fields.size());
}

inline Result flush() { return lattice_log_flush_v1(); }
inline void shutdown() { lattice_log_shutdown_v1(); }

}  // namespace lattice::core::logging

#endif
