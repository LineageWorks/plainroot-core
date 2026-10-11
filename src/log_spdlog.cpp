#include "log_backend.hpp"

#include <spdlog/sinks/stdout_sinks.h>
#include <spdlog/spdlog.h>

#include <iterator>
#include <memory>
#include <string>

namespace plainroot::core::logging::internal {

namespace {

spdlog::level::level_enum to_spdlog_level(plainroot_log_level_v1 level) {
  switch (level) {
    case PLAINROOT_LOG_LEVEL_TRACE: return spdlog::level::trace;
    case PLAINROOT_LOG_LEVEL_DEBUG: return spdlog::level::debug;
    case PLAINROOT_LOG_LEVEL_INFO: return spdlog::level::info;
    case PLAINROOT_LOG_LEVEL_WARN: return spdlog::level::warn;
    case PLAINROOT_LOG_LEVEL_ERROR: return spdlog::level::err;
    case PLAINROOT_LOG_LEVEL_CRITICAL: return spdlog::level::critical;
    case PLAINROOT_LOG_LEVEL_OFF: return spdlog::level::off;
  }
  return spdlog::level::off;
}

void append_quoted(std::string* output, const char* value) {
  output->push_back('"');
  for (const unsigned char ch : std::string(value != nullptr ? value : "")) {
    switch (ch) {
      case '\\': output->append("\\\\"); break;
      case '"': output->append("\\\""); break;
      case '\n': output->append("\\n"); break;
      case '\r': output->append("\\r"); break;
      case '\t': output->append("\\t"); break;
      default:
        if (ch < 0x20) {
          fmt::format_to(std::back_inserter(*output), "\\x{:02x}", ch);
        } else {
          output->push_back(static_cast<char>(ch));
        }
    }
  }
  output->push_back('"');
}

void append_message(std::string* output, const char* value) {
  for (const unsigned char ch : std::string(value)) {
    switch (ch) {
      case '\\': output->append("\\\\"); break;
      case '\n': output->append("\\n"); break;
      case '\r': output->append("\\r"); break;
      case '\t': output->append("\\t"); break;
      default:
        if (ch < 0x20) {
          fmt::format_to(std::back_inserter(*output), "\\x{:02x}", ch);
        } else {
          output->push_back(static_cast<char>(ch));
        }
    }
  }
}

class SpdlogBackend final : public Backend {
 public:
  SpdlogBackend(const std::string& application_name,
                plainroot_log_level_v1 minimum_level)
      : logger_(std::make_shared<spdlog::logger>(
            application_name,
            std::make_shared<spdlog::sinks::stderr_sink_mt>())) {
    logger_->set_pattern("%Y-%m-%dT%H:%M:%S.%e%z [%l] [%n] %v");
    logger_->set_level(to_spdlog_level(minimum_level));
    logger_->flush_on(spdlog::level::err);
  }

  bool write(plainroot_log_level_v1 level, const char* component,
             const char* message, const plainroot_log_field_v1* fields,
             size_t field_count) noexcept override {
    try {
      std::string line;
      line.reserve(128);
      line.push_back('[');
      line.append(component);
      line.append("] ");
      append_message(&line, message);
      for (size_t i = 0; i < field_count; ++i) {
        const auto& field = fields[i];
        line.push_back(' ');
        line.append(field.key);
        line.push_back('=');
        switch (field.type) {
          case PLAINROOT_LOG_VALUE_STRING:
            append_quoted(&line, field.value.string_value);
            break;
          case PLAINROOT_LOG_VALUE_INT64:
            fmt::format_to(std::back_inserter(line), "{}",
                           field.value.int64_value);
            break;
          case PLAINROOT_LOG_VALUE_UINT64:
            fmt::format_to(std::back_inserter(line), "{}",
                           field.value.uint64_value);
            break;
          case PLAINROOT_LOG_VALUE_DOUBLE:
            fmt::format_to(std::back_inserter(line), "{}",
                           field.value.double_value);
            break;
          case PLAINROOT_LOG_VALUE_BOOL:
            line.append(field.value.bool_value ? "true" : "false");
            break;
          default: return false;
        }
      }
      logger_->log(to_spdlog_level(level), "{}", line);
      return true;
    } catch (...) {
      return false;
    }
  }

  bool flush() noexcept override {
    try {
      logger_->flush();
      return true;
    } catch (...) {
      return false;
    }
  }

 private:
  std::shared_ptr<spdlog::logger> logger_;
};

}  // namespace

std::shared_ptr<Backend> create_spdlog_backend(
    const std::string& application_name, plainroot_log_level_v1 minimum_level) {
  return std::make_shared<SpdlogBackend>(application_name, minimum_level);
}

bool is_valid_level(plainroot_log_level_v1 level) {
  return level >= PLAINROOT_LOG_LEVEL_TRACE && level <= PLAINROOT_LOG_LEVEL_OFF;
}

bool is_valid_identifier(const char* value, size_t maximum_length) {
  if (value == nullptr || value[0] == '\0') return false;
  size_t length = 0;
  for (const unsigned char* ch =
           reinterpret_cast<const unsigned char*>(value);
       *ch != '\0'; ++ch) {
    if (++length > maximum_length ||
        !((*ch >= 'a' && *ch <= 'z') || (*ch >= 'A' && *ch <= 'Z') ||
          (*ch >= '0' && *ch <= '9') || *ch == '_' || *ch == '-' ||
          *ch == '.'))
      return false;
  }
  return true;
}

}  // namespace plainroot::core::logging::internal
