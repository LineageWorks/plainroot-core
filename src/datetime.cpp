#include <plainroot/core/datetime.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <memory>
#include <new>
#include <stdexcept>
#include <string>

struct plainroot_core_time_zone {
  const std::chrono::time_zone* zone = nullptr;
  std::string id;
};

namespace {

using namespace std::chrono;

constexpr int64_t kMinimumLocalUnixSeconds = -62135596800LL;
constexpr int64_t kMaximumLocalUnixSeconds = 253402300800LL;
constexpr int64_t kMaximumUtcOffsetSeconds = 86400LL;

bool valid_size(uint32_t provided, size_t expected) {
  return provided >= expected;
}

bool valid_instant(const plainroot_core_instant_v1* instant) {
  return instant != nullptr &&
         valid_size(instant->struct_size, sizeof(*instant)) &&
         instant->nanoseconds < 1000000000U;
}

bool valid_date_shape(const plainroot_core_civil_date_v1& date) {
  if (date.year < 1 || date.year > 9999 || date.month < 1 || date.month > 12 ||
      date.day < 1 || date.day > 31)
    return false;
  return year_month_day{year{date.year}, month{date.month}, day{date.day}}.ok();
}

bool valid_time_shape(const plainroot_core_time_of_day_v1& time) {
  return time.hour <= 23 && time.minute <= 59 && time.second <= 59 &&
         time.nanoseconds < 1000000000U;
}

plainroot_core_datetime_result_v1 exception_result() {
  try {
    throw;
  } catch (const std::bad_alloc&) {
    return PLAINROOT_CORE_DATETIME_OUT_OF_MEMORY;
  } catch (...) {
    return PLAINROOT_CORE_DATETIME_INTERNAL_ERROR;
  }
}

void write_instant(sys_seconds value, uint32_t nanoseconds,
                   plainroot_core_instant_v1* output) {
  output->struct_size = sizeof(*output);
  output->unix_seconds = value.time_since_epoch().count();
  output->nanoseconds = nanoseconds;
}

local_seconds make_local_seconds(
    const plainroot_core_local_datetime_v1* local) {
  const year_month_day date{year{local->date.year}, month{local->date.month},
                            day{local->date.day}};
  const local_days day_point{date};
  return local_seconds{day_point.time_since_epoch()} +
         hours{local->time.hour} + minutes{local->time.minute} +
         seconds{local->time.second};
}

}  // namespace

extern "C" plainroot_core_datetime_result_v1
plainroot_core_datetime_now_v1(plainroot_core_instant_v1* output) {
  if (output == nullptr || !valid_size(output->struct_size, sizeof(*output)))
    return PLAINROOT_CORE_DATETIME_INVALID_ARGUMENT;
  try {
    const auto wall_clock_now = system_clock::now();
    const auto now = floor<seconds>(wall_clock_now);
    const auto fractional = duration_cast<nanoseconds>(wall_clock_now - now);
    write_instant(sys_seconds{now.time_since_epoch()},
                  static_cast<uint32_t>(fractional.count()), output);
    return PLAINROOT_CORE_DATETIME_OK;
  } catch (...) {
    return exception_result();
  }
}

extern "C" plainroot_core_datetime_result_v1
plainroot_core_monotonic_now_v1(int64_t* monotonic_nanoseconds) {
  if (monotonic_nanoseconds == nullptr)
    return PLAINROOT_CORE_DATETIME_INVALID_ARGUMENT;
  try {
    const auto value = duration_cast<nanoseconds>(
        steady_clock::now().time_since_epoch());
    *monotonic_nanoseconds = value.count();
    return PLAINROOT_CORE_DATETIME_OK;
  } catch (...) {
    return exception_result();
  }
}

extern "C" plainroot_core_datetime_result_v1
plainroot_core_time_zone_local_v1(plainroot_core_time_zone** output) {
  if (output == nullptr) return PLAINROOT_CORE_DATETIME_INVALID_ARGUMENT;
  *output = nullptr;
  try {
    const auto* zone = current_zone();
    auto handle = std::make_unique<plainroot_core_time_zone>();
    handle->zone = zone;
    handle->id = zone->name();
    *output = handle.release();
    return PLAINROOT_CORE_DATETIME_OK;
  } catch (const std::bad_alloc&) {
    return PLAINROOT_CORE_DATETIME_OUT_OF_MEMORY;
  } catch (...) {
    return PLAINROOT_CORE_DATETIME_TIME_ZONE_DATABASE_UNAVAILABLE;
  }
}

extern "C" plainroot_core_datetime_result_v1
plainroot_core_time_zone_open_v1(const char* id, size_t id_size,
                                 plainroot_core_time_zone** output) {
  if (output == nullptr) return PLAINROOT_CORE_DATETIME_INVALID_ARGUMENT;
  *output = nullptr;
  if (id == nullptr || id_size == 0 || id_size > 255 ||
      std::memchr(id, '\0', id_size) != nullptr)
    return PLAINROOT_CORE_DATETIME_INVALID_ARGUMENT;
  try {
    (void)get_tzdb();
  } catch (const std::bad_alloc&) {
    return PLAINROOT_CORE_DATETIME_OUT_OF_MEMORY;
  } catch (...) {
    return PLAINROOT_CORE_DATETIME_TIME_ZONE_DATABASE_UNAVAILABLE;
  }
  try {
    std::string zone_id(id, id_size);
    const auto* zone = locate_zone(zone_id);
    auto handle = std::make_unique<plainroot_core_time_zone>();
    handle->zone = zone;
    handle->id = zone->name();
    *output = handle.release();
    return PLAINROOT_CORE_DATETIME_OK;
  } catch (const std::bad_alloc&) {
    return PLAINROOT_CORE_DATETIME_OUT_OF_MEMORY;
  } catch (const std::runtime_error&) {
    return PLAINROOT_CORE_DATETIME_TIME_ZONE_NOT_FOUND;
  } catch (...) {
    return PLAINROOT_CORE_DATETIME_TIME_ZONE_DATABASE_UNAVAILABLE;
  }
}

extern "C" plainroot_core_datetime_result_v1
plainroot_core_time_zone_get_id_v1(const plainroot_core_time_zone* time_zone,
                                   char* buffer, size_t buffer_size,
                                   size_t* required_size) {
  if (time_zone == nullptr || time_zone->zone == nullptr ||
      required_size == nullptr || (buffer == nullptr && buffer_size != 0))
    return PLAINROOT_CORE_DATETIME_INVALID_ARGUMENT;
  try {
    *required_size = time_zone->id.size() + 1;
    if (buffer == nullptr) return PLAINROOT_CORE_DATETIME_OK;
    if (buffer != nullptr && buffer_size != 0) {
      const size_t copied = std::min(buffer_size - 1, time_zone->id.size());
      std::memcpy(buffer, time_zone->id.data(), copied);
      buffer[copied] = '\0';
    }
    if (buffer_size < *required_size)
      return PLAINROOT_CORE_DATETIME_BUFFER_TOO_SMALL;
    return PLAINROOT_CORE_DATETIME_OK;
  } catch (...) {
    return exception_result();
  }
}

extern "C" void plainroot_core_time_zone_release_v1(
    plainroot_core_time_zone* time_zone) {
  delete time_zone;
}

extern "C" plainroot_core_datetime_result_v1
plainroot_core_time_zone_to_local_v1(
    const plainroot_core_time_zone* time_zone,
    const plainroot_core_instant_v1* instant,
    plainroot_core_zoned_datetime_v1* output) {
  if (time_zone == nullptr || time_zone->zone == nullptr ||
      !valid_instant(instant) || output == nullptr ||
      !valid_size(output->struct_size, sizeof(*output)))
    return PLAINROOT_CORE_DATETIME_INVALID_ARGUMENT;

  const int64_t lower =
      kMinimumLocalUnixSeconds - kMaximumUtcOffsetSeconds;
  const int64_t upper =
      kMaximumLocalUnixSeconds + kMaximumUtcOffsetSeconds;
  if (instant->unix_seconds < lower || instant->unix_seconds >= upper)
    return PLAINROOT_CORE_DATETIME_OUT_OF_RANGE;

  try {
    const sys_seconds system_time{seconds{instant->unix_seconds}};
    const local_seconds local_time = time_zone->zone->to_local(system_time);
    const local_days local_day = floor<days>(local_time);
    const year_month_day date{local_day};
    const int32_t year_value = static_cast<int>(date.year());
    if (!date.ok() || year_value < 1 || year_value > 9999)
      return PLAINROOT_CORE_DATETIME_OUT_OF_RANGE;

    const hh_mm_ss time{local_time - local_day};
    const sys_info info = time_zone->zone->get_info(system_time);
    output->struct_size = sizeof(*output);
    output->local.struct_size = sizeof(output->local);
    output->local.date.struct_size = sizeof(output->local.date);
    output->local.date.year = year_value;
    output->local.date.month = static_cast<unsigned>(date.month());
    output->local.date.day = static_cast<unsigned>(date.day());
    output->local.time.struct_size = sizeof(output->local.time);
    output->local.time.hour = static_cast<uint32_t>(time.hours().count());
    output->local.time.minute = static_cast<uint32_t>(time.minutes().count());
    output->local.time.second = static_cast<uint32_t>(time.seconds().count());
    output->local.time.nanoseconds = instant->nanoseconds;
    output->utc_offset_seconds = static_cast<int32_t>(info.offset.count());
    output->is_daylight_saving = info.save != minutes{0} ? 1U : 0U;
    return PLAINROOT_CORE_DATETIME_OK;
  } catch (const std::bad_alloc&) {
    return PLAINROOT_CORE_DATETIME_OUT_OF_MEMORY;
  } catch (...) {
    return PLAINROOT_CORE_DATETIME_TIME_ZONE_DATABASE_UNAVAILABLE;
  }
}

extern "C" plainroot_core_datetime_result_v1
plainroot_core_time_zone_to_instant_v1(
    const plainroot_core_time_zone* time_zone,
    const plainroot_core_local_datetime_v1* local,
    plainroot_core_ambiguous_time_policy_v1 ambiguity_policy,
    plainroot_core_instant_v1* output) {
  if (time_zone == nullptr || time_zone->zone == nullptr || local == nullptr ||
      !valid_size(local->struct_size, sizeof(*local)) ||
      !valid_size(local->date.struct_size, sizeof(local->date)) ||
      !valid_size(local->time.struct_size, sizeof(local->time)) ||
      output == nullptr || !valid_size(output->struct_size, sizeof(*output)) ||
      (ambiguity_policy != PLAINROOT_CORE_AMBIGUOUS_TIME_REJECT &&
       ambiguity_policy != PLAINROOT_CORE_AMBIGUOUS_TIME_EARLIER &&
       ambiguity_policy != PLAINROOT_CORE_AMBIGUOUS_TIME_LATER))
    return PLAINROOT_CORE_DATETIME_INVALID_ARGUMENT;
  if (!valid_date_shape(local->date) || !valid_time_shape(local->time))
    return PLAINROOT_CORE_DATETIME_OUT_OF_RANGE;

  try {
    const local_seconds local_time = make_local_seconds(local);
    const local_info info = time_zone->zone->get_info(local_time);
    if (info.result == local_info::nonexistent)
      return PLAINROOT_CORE_DATETIME_NONEXISTENT_LOCAL_TIME;
    if (info.result == local_info::ambiguous &&
        ambiguity_policy == PLAINROOT_CORE_AMBIGUOUS_TIME_REJECT)
      return PLAINROOT_CORE_DATETIME_AMBIGUOUS_LOCAL_TIME;

    const choose selection =
        ambiguity_policy == PLAINROOT_CORE_AMBIGUOUS_TIME_LATER
            ? choose::latest
            : choose::earliest;
    const sys_seconds system_time = info.result == local_info::ambiguous
        ? time_zone->zone->to_sys(local_time, selection)
        : time_zone->zone->to_sys(local_time);
    write_instant(system_time, local->time.nanoseconds, output);
    return PLAINROOT_CORE_DATETIME_OK;
  } catch (const std::bad_alloc&) {
    return PLAINROOT_CORE_DATETIME_OUT_OF_MEMORY;
  } catch (...) {
    return PLAINROOT_CORE_DATETIME_TIME_ZONE_DATABASE_UNAVAILABLE;
  }
}
