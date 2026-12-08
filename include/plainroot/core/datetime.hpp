/**
 * @file
 * @brief C++ convenience functions for Core calendar and date/time operations.
 */

#ifndef PLAINROOT_CORE_DATETIME_HPP
#define PLAINROOT_CORE_DATETIME_HPP

#include <plainroot/core/datetime.h>

#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace plainroot::core::datetime {

using Result = plainroot_core_datetime_result_v1;

struct Instant {
  int64_t unix_seconds = 0;
  uint32_t nanoseconds = 0;
};

struct CivilDate {
  int32_t year = 1970;
  uint32_t month = 1;
  uint32_t day = 1;
};

struct TimeOfDay {
  uint32_t hour = 0;
  uint32_t minute = 0;
  uint32_t second = 0;
  uint32_t nanoseconds = 0;
};

struct LocalDateTime {
  CivilDate date;
  TimeOfDay time;
};

struct ZonedDateTime {
  LocalDateTime local;
  int32_t utc_offset_seconds = 0;
  bool is_daylight_saving = false;
};

enum class AmbiguousTimePolicy : uint32_t {
  reject = PLAINROOT_CORE_AMBIGUOUS_TIME_REJECT,
  earlier = PLAINROOT_CORE_AMBIGUOUS_TIME_EARLIER,
  later = PLAINROOT_CORE_AMBIGUOUS_TIME_LATER,
};

inline Result now(Instant& output) {
  plainroot_core_instant_v1 value{};
  value.struct_size = sizeof(value);
  const Result result = plainroot_core_datetime_now_v1(&value);
  if (result == PLAINROOT_CORE_DATETIME_OK)
    output = {value.unix_seconds, value.nanoseconds};
  return result;
}

inline Result monotonic_now(std::chrono::nanoseconds& output) {
  int64_t value = 0;
  const Result result = plainroot_core_monotonic_now_v1(&value);
  if (result == PLAINROOT_CORE_DATETIME_OK)
    output = std::chrono::nanoseconds(value);
  return result;
}

class TimeZone {
 public:
  TimeZone() = default;
  ~TimeZone() { reset(); }

  TimeZone(const TimeZone&) = delete;
  TimeZone& operator=(const TimeZone&) = delete;

  TimeZone(TimeZone&& other) noexcept
      : handle_(std::exchange(other.handle_, nullptr)) {}

  TimeZone& operator=(TimeZone&& other) noexcept {
    if (this != &other) {
      reset();
      handle_ = std::exchange(other.handle_, nullptr);
    }
    return *this;
  }

  static Result local(TimeZone& output) {
    plainroot_core_time_zone* handle = nullptr;
    const Result result = plainroot_core_time_zone_local_v1(&handle);
    if (result == PLAINROOT_CORE_DATETIME_OK) {
      output.reset();
      output.handle_ = handle;
    }
    return result;
  }

  static Result open(std::string_view id, TimeZone& output) {
    plainroot_core_time_zone* handle = nullptr;
    const Result result = plainroot_core_time_zone_open_v1(
        id.data(), id.size(), &handle);
    if (result == PLAINROOT_CORE_DATETIME_OK) {
      output.reset();
      output.handle_ = handle;
    }
    return result;
  }

  bool valid() const { return handle_ != nullptr; }

  Result id(std::string& output) const {
    if (handle_ == nullptr) return PLAINROOT_CORE_DATETIME_INVALID_ARGUMENT;
    size_t required = 0;
    Result result = plainroot_core_time_zone_get_id_v1(
        handle_, nullptr, 0, &required);
    if (result != PLAINROOT_CORE_DATETIME_OK) return result;
    std::string value(required, '\0');
    result = plainroot_core_time_zone_get_id_v1(
        handle_, value.data(), value.size(), &required);
    if (result != PLAINROOT_CORE_DATETIME_OK) return result;
    value.resize(required - 1);
    output = std::move(value);
    return result;
  }

  Result to_local(const Instant& instant, ZonedDateTime& output) const {
    if (handle_ == nullptr) return PLAINROOT_CORE_DATETIME_INVALID_ARGUMENT;
    plainroot_core_instant_v1 input{};
    input.struct_size = sizeof(input);
    input.unix_seconds = instant.unix_seconds;
    input.nanoseconds = instant.nanoseconds;
    plainroot_core_zoned_datetime_v1 value{};
    value.struct_size = sizeof(value);
    const Result result = plainroot_core_time_zone_to_local_v1(
        handle_, &input, &value);
    if (result == PLAINROOT_CORE_DATETIME_OK) {
      output.local.date = {value.local.date.year, value.local.date.month,
                           value.local.date.day};
      output.local.time = {value.local.time.hour, value.local.time.minute,
                           value.local.time.second,
                           value.local.time.nanoseconds};
      output.utc_offset_seconds = value.utc_offset_seconds;
      output.is_daylight_saving = value.is_daylight_saving != 0;
    }
    return result;
  }

  Result to_instant(const LocalDateTime& local,
                    AmbiguousTimePolicy ambiguity_policy,
                    Instant& output) const {
    if (handle_ == nullptr) return PLAINROOT_CORE_DATETIME_INVALID_ARGUMENT;
    plainroot_core_local_datetime_v1 input{};
    input.struct_size = sizeof(input);
    input.date.struct_size = sizeof(input.date);
    input.date.year = local.date.year;
    input.date.month = local.date.month;
    input.date.day = local.date.day;
    input.time.struct_size = sizeof(input.time);
    input.time.hour = local.time.hour;
    input.time.minute = local.time.minute;
    input.time.second = local.time.second;
    input.time.nanoseconds = local.time.nanoseconds;
    plainroot_core_instant_v1 value{};
    value.struct_size = sizeof(value);
    const Result result = plainroot_core_time_zone_to_instant_v1(
        handle_, &input,
        static_cast<plainroot_core_ambiguous_time_policy_v1>(
            ambiguity_policy),
        &value);
    if (result == PLAINROOT_CORE_DATETIME_OK)
      output = {value.unix_seconds, value.nanoseconds};
    return result;
  }

 private:
  void reset() {
    if (handle_ != nullptr) plainroot_core_time_zone_release_v1(handle_);
    handle_ = nullptr;
  }

  plainroot_core_time_zone* handle_ = nullptr;
};

}  // namespace plainroot::core::datetime

#endif
