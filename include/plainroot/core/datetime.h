/**
 * @file
 * @brief Calendar values, clock and date conversion, and date/time formatting for C callers.
 *
 * Use POSIX instants for wall-clock timestamps and the monotonic clock for
 * elapsed intervals. A time-zone handle identifies a local or named zone for
 * conversion between instants and civil values.
 */

#ifndef PLAINROOT_CORE_DATETIME_H
#define PLAINROOT_CORE_DATETIME_H

#include <plainroot/core/export.h>

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum plainroot_core_datetime_result_v1 {
  PLAINROOT_CORE_DATETIME_OK = 0,
  PLAINROOT_CORE_DATETIME_INVALID_ARGUMENT = 1,
  PLAINROOT_CORE_DATETIME_OUT_OF_RANGE = 2,
  PLAINROOT_CORE_DATETIME_TIME_ZONE_NOT_FOUND = 3,
  PLAINROOT_CORE_DATETIME_TIME_ZONE_DATABASE_UNAVAILABLE = 4,
  PLAINROOT_CORE_DATETIME_AMBIGUOUS_LOCAL_TIME = 5,
  PLAINROOT_CORE_DATETIME_NONEXISTENT_LOCAL_TIME = 6,
  PLAINROOT_CORE_DATETIME_BUFFER_TOO_SMALL = 7,
  PLAINROOT_CORE_DATETIME_OUT_OF_MEMORY = 8,
  PLAINROOT_CORE_DATETIME_INTERNAL_ERROR = 9,
} plainroot_core_datetime_result_v1;

typedef enum plainroot_core_ambiguous_time_policy_v1 {
  PLAINROOT_CORE_AMBIGUOUS_TIME_REJECT = 0,
  PLAINROOT_CORE_AMBIGUOUS_TIME_EARLIER = 1,
  PLAINROOT_CORE_AMBIGUOUS_TIME_LATER = 2,
} plainroot_core_ambiguous_time_policy_v1;

typedef struct plainroot_core_instant_v1 {
  uint32_t struct_size;
  int64_t unix_seconds;
  uint32_t nanoseconds;
} plainroot_core_instant_v1;

typedef struct plainroot_core_civil_date_v1 {
  uint32_t struct_size;
  int32_t year;
  uint32_t month;
  uint32_t day;
} plainroot_core_civil_date_v1;

typedef struct plainroot_core_time_of_day_v1 {
  uint32_t struct_size;
  uint32_t hour;
  uint32_t minute;
  uint32_t second;
  uint32_t nanoseconds;
} plainroot_core_time_of_day_v1;

typedef struct plainroot_core_local_datetime_v1 {
  uint32_t struct_size;
  plainroot_core_civil_date_v1 date;
  plainroot_core_time_of_day_v1 time;
} plainroot_core_local_datetime_v1;

typedef struct plainroot_core_zoned_datetime_v1 {
  uint32_t struct_size;
  plainroot_core_local_datetime_v1 local;
  int32_t utc_offset_seconds;
  uint32_t is_daylight_saving;
} plainroot_core_zoned_datetime_v1;

typedef struct plainroot_core_time_zone plainroot_core_time_zone;

/** The instant uses POSIX time since 1970-01-01 UTC and does not represent
 * leap seconds. The monotonic value has an unspecified epoch and is only
 * suitable for measuring intervals within the current process. */
PLAINROOT_CORE_API plainroot_core_datetime_result_v1
plainroot_core_datetime_now_v1(plainroot_core_instant_v1 *output);
PLAINROOT_CORE_API plainroot_core_datetime_result_v1
plainroot_core_monotonic_now_v1(int64_t *monotonic_nanoseconds);

/** `local` resolves the process's current local zone at call time. `open`
 * accepts an IANA time zone ID. A handle keeps that zone selection for its
 * lifetime; call `local` again after the system zone changes. */
PLAINROOT_CORE_API plainroot_core_datetime_result_v1
plainroot_core_time_zone_local_v1(plainroot_core_time_zone **output);
PLAINROOT_CORE_API plainroot_core_datetime_result_v1
plainroot_core_time_zone_open_v1(const char *id, size_t id_size,
                                 plainroot_core_time_zone **output);
PLAINROOT_CORE_API plainroot_core_datetime_result_v1
plainroot_core_time_zone_get_id_v1(const plainroot_core_time_zone *time_zone,
                                   char *buffer, size_t buffer_size,
                                   size_t *required_size);
PLAINROOT_CORE_API void plainroot_core_time_zone_release_v1(
    plainroot_core_time_zone *time_zone);

/** Initialize every input struct_size to sizeof(the struct). Initialize the
 * output struct_size before calling. The local date range is years 1 through
 * 9999. */
PLAINROOT_CORE_API plainroot_core_datetime_result_v1
plainroot_core_time_zone_to_local_v1(
    const plainroot_core_time_zone *time_zone,
    const plainroot_core_instant_v1 *instant,
    plainroot_core_zoned_datetime_v1 *output);

/** A nonexistent local time (inside a forward clock jump) is always rejected.
 * During a backward clock jump, REJECT reports AMBIGUOUS_LOCAL_TIME; EARLIER
 * and LATER select the first or second matching instant. Initialize the
 * struct_size fields on local, local.date, local.time, and output. */
PLAINROOT_CORE_API plainroot_core_datetime_result_v1
plainroot_core_time_zone_to_instant_v1(
    const plainroot_core_time_zone *time_zone,
    const plainroot_core_local_datetime_v1 *local,
    plainroot_core_ambiguous_time_policy_v1 ambiguity_policy,
    plainroot_core_instant_v1 *output);

#ifdef __cplusplus
}
#endif

#endif
