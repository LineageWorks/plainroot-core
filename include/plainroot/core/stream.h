/**
 * @file
 * @brief Byte stream interfaces for reading, writing, seeking, and managing stream resources.
 *
 * A memory reader borrows its immutable byte span until reader release. Check
 * capabilities before seeking or querying size. Readers can move between
 * threads while idle and require serialization during use.
 */

#ifndef PLAINROOT_CORE_STREAM_H
#define PLAINROOT_CORE_STREAM_H

#include <plainroot/core/filesystem.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PLAINROOT_CORE_STREAM_ABI_VERSION 1u

typedef struct plainroot_core_stream_reader plainroot_core_stream_reader;

typedef enum plainroot_core_stream_result_v1 {
  PLAINROOT_CORE_STREAM_OK = 0,
  PLAINROOT_CORE_STREAM_INVALID_ARGUMENT = 1,
  PLAINROOT_CORE_STREAM_NOT_FOUND = 2,
  PLAINROOT_CORE_STREAM_PERMISSION_DENIED = 3,
  PLAINROOT_CORE_STREAM_NOT_DIRECTORY = 4,
  PLAINROOT_CORE_STREAM_OUT_OF_MEMORY = 5,
  PLAINROOT_CORE_STREAM_IO_ERROR = 6,
  PLAINROOT_CORE_STREAM_NOT_SUPPORTED = 7,
  PLAINROOT_CORE_STREAM_TOO_LARGE = 8,
  PLAINROOT_CORE_STREAM_END_OF_STREAM = 9,
  PLAINROOT_CORE_STREAM_WOULD_BLOCK = 10,
} plainroot_core_stream_result_v1;

enum {
  PLAINROOT_CORE_STREAM_CAPABILITY_SIZE_KNOWN = 1u << 0,
  PLAINROOT_CORE_STREAM_CAPABILITY_SEEKABLE = 1u << 1,
};

typedef struct plainroot_core_stream_info_v1 {
  uint32_t struct_size;
  uint32_t capabilities;
  /** Meaningful only with SIZE_KNOWN. File size is queried at call time. */
  uint64_t size_bytes;
} plainroot_core_stream_info_v1;

/** Best-effort version stamp for a regular file reader's opened object. Device
 * and file_id identify the opened inode on POSIX filesystems; size and
 * nanosecond timestamps detect ordinary in-place edits. This is not a
 * cryptographic content digest or a filesystem transaction token. */
typedef struct plainroot_core_stream_file_version_v1 {
  uint32_t struct_size;
  uint64_t device;
  uint64_t file_id;
  uint64_t size_bytes;
  int64_t modified_unix_seconds;
  uint32_t modified_nanoseconds;
  int64_t changed_unix_seconds;
  uint32_t changed_nanoseconds;
} plainroot_core_stream_file_version_v1;

typedef enum plainroot_core_stream_seek_origin_v1 {
  PLAINROOT_CORE_STREAM_SEEK_BEGIN = 0,
  PLAINROOT_CORE_STREAM_SEEK_CURRENT = 1,
  PLAINROOT_CORE_STREAM_SEEK_END = 2,
} plainroot_core_stream_seek_origin_v1;

/** Open a regular file for sequential reading. The path uses the native path
 * contract from filesystem.h; final symlinks are followed, as with whole-file
 * reads. The output is set to NULL on failure. */
PLAINROOT_CORE_API plainroot_core_stream_result_v1
plainroot_core_stream_reader_open_file_v1(
    const plainroot_core_fs_path_v1 *path,
    plainroot_core_stream_reader **output, int32_t *native_error);

/** Create a reader that borrows immutable memory. The caller keeps the bytes
 * alive and unchanged until the reader is released. data may be NULL only when
 * size is zero. */
PLAINROOT_CORE_API plainroot_core_stream_result_v1
plainroot_core_stream_reader_open_memory_v1(
    const void *data, size_t size, plainroot_core_stream_reader **output);

/** A successful read transfers at least one byte. END_OF_STREAM and
 * WOULD_BLOCK transfer no bytes. Capacity must be nonzero. The call does not
 * retain or modify the caller's destination buffer. Handles are not safe for
 * concurrent calls; callers must serialize reads, info, seek, and release. */
PLAINROOT_CORE_API plainroot_core_stream_result_v1
plainroot_core_stream_reader_read_v1(
    plainroot_core_stream_reader *reader, void *destination, size_t capacity,
    size_t *bytes_read, int32_t *native_error);

/** File size is queried when this function is called. Memory source size is
 * fixed. Capability bits must be checked before using size_bytes or seeking. */
PLAINROOT_CORE_API plainroot_core_stream_result_v1
plainroot_core_stream_reader_get_info_v1(
    const plainroot_core_stream_reader *reader,
    plainroot_core_stream_info_v1 *output, int32_t *native_error);

/** Returns a best-effort stamp for the file object held by reader. Memory
 * readers return NOT_SUPPORTED. The handle's operations remain serialized by
 * its owner. */
PLAINROOT_CORE_API plainroot_core_stream_result_v1
plainroot_core_stream_reader_get_file_version_v1(
    const plainroot_core_stream_reader *reader,
    plainroot_core_stream_file_version_v1 *output, int32_t *native_error);

PLAINROOT_CORE_API plainroot_core_stream_result_v1
plainroot_core_stream_reader_tell_v1(
    const plainroot_core_stream_reader *reader, uint64_t *position,
    int32_t *native_error);

/** Seeking is supported only when the reader advertises SEEKABLE. Seeking past
 * the current end is allowed; subsequent reads report END_OF_STREAM until the
 * source provides more data or the reader is repositioned. */
PLAINROOT_CORE_API plainroot_core_stream_result_v1
plainroot_core_stream_reader_seek_v1(
    plainroot_core_stream_reader *reader, int64_t offset,
    plainroot_core_stream_seek_origin_v1 origin, uint64_t *position,
    int32_t *native_error);

PLAINROOT_CORE_API void plainroot_core_stream_reader_release_v1(
    plainroot_core_stream_reader *reader);

#ifdef __cplusplus
}
#endif

#endif
