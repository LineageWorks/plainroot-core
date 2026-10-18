#ifndef PLAINROOT_CORE_FILESYSTEM_H
#define PLAINROOT_CORE_FILESYSTEM_H

#include <plainroot/core/export.h>

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PLAINROOT_CORE_FS_DEFAULT_MAX_READ_BYTES (64u * 1024u * 1024u)

typedef enum plainroot_core_fs_result_v1 {
  PLAINROOT_CORE_FS_OK = 0,
  PLAINROOT_CORE_FS_INVALID_ARGUMENT = 1,
  PLAINROOT_CORE_FS_NOT_FOUND = 2,
  PLAINROOT_CORE_FS_ALREADY_EXISTS = 3,
  PLAINROOT_CORE_FS_PERMISSION_DENIED = 4,
  PLAINROOT_CORE_FS_NOT_DIRECTORY = 5,
  PLAINROOT_CORE_FS_IS_DIRECTORY = 6,
  PLAINROOT_CORE_FS_SYMLINK_REJECTED = 7,
  PLAINROOT_CORE_FS_TOO_LARGE = 8,
  PLAINROOT_CORE_FS_INVALID_UTF8 = 9,
  PLAINROOT_CORE_FS_NO_SPACE = 10,
  PLAINROOT_CORE_FS_READ_ONLY = 11,
  PLAINROOT_CORE_FS_OUT_OF_MEMORY = 12,
  PLAINROOT_CORE_FS_IO_ERROR = 13,
  /* The rename committed, but requested directory durability could not be
   * confirmed. Callers must not report that the previous file is intact. */
  PLAINROOT_CORE_FS_COMMITTED_NOT_DURABLE = 14,
  PLAINROOT_CORE_FS_NOT_SUPPORTED = 15,
} plainroot_core_fs_result_v1;

typedef enum plainroot_core_fs_entry_kind_v1 {
  PLAINROOT_CORE_FS_ENTRY_UNKNOWN = 0,
  PLAINROOT_CORE_FS_ENTRY_REGULAR_FILE = 1,
  PLAINROOT_CORE_FS_ENTRY_DIRECTORY = 2,
  PLAINROOT_CORE_FS_ENTRY_SYMLINK = 3,
  PLAINROOT_CORE_FS_ENTRY_OTHER = 4,
} plainroot_core_fs_entry_kind_v1;

typedef struct plainroot_core_fs_path_v1 {
  uint32_t struct_size;
  /* Native filesystem path bytes. They need not be UTF-8 and must not contain
   * NUL. Relative paths are resolved from the process working directory. */
  const char *data;
  size_t size;
} plainroot_core_fs_path_v1;

typedef struct plainroot_core_fs_error_v1 {
  uint32_t struct_size;
  /* Native errno value on Linux, or zero when the result has no OS error. */
  int32_t native_code;
} plainroot_core_fs_error_v1;

typedef struct plainroot_core_fs_read_options_v1 {
  uint32_t struct_size;
  /* Zero selects PLAINROOT_CORE_FS_DEFAULT_MAX_READ_BYTES. */
  uint64_t maximum_bytes;
  uint32_t flags;
} plainroot_core_fs_read_options_v1;

enum {
  PLAINROOT_CORE_FS_WRITE_CREATE_PARENTS = 1u << 0,
  PLAINROOT_CORE_FS_WRITE_PRESERVE_PERMISSIONS = 1u << 1,
  PLAINROOT_CORE_FS_WRITE_DURABLE = 1u << 2,
  /* Replaces a final symlink entry itself; it never follows the link. */
  PLAINROOT_CORE_FS_WRITE_REPLACE_SYMLINK = 1u << 3,
};

typedef struct plainroot_core_fs_write_options_v1 {
  uint32_t struct_size;
  uint32_t flags;
  /* New-file permission bits. Zero means a private 0600 file; a nonzero value
   * is applied exactly after the complete contents have been written. */
  uint32_t file_mode;
} plainroot_core_fs_write_options_v1;

enum {
  PLAINROOT_CORE_FS_STAT_FOLLOW_SYMLINKS = 1u << 0,
};

typedef struct plainroot_core_fs_metadata_v1 {
  uint32_t struct_size;
  plainroot_core_fs_entry_kind_v1 kind;
  uint32_t permissions;
  uint64_t size_bytes;
  int64_t modified_unix_seconds;
  uint32_t modified_nanoseconds;
} plainroot_core_fs_metadata_v1;

typedef struct plainroot_core_fs_entry_v1 {
  uint32_t struct_size;
  /* Borrowed from the listing; valid until that listing is released. */
  const char *name;
  size_t name_size;
  plainroot_core_fs_entry_kind_v1 kind;
} plainroot_core_fs_entry_v1;

typedef struct plainroot_core_fs_buffer plainroot_core_fs_buffer;
typedef struct plainroot_core_fs_listing plainroot_core_fs_listing;

/* Set every input/output struct_size to sizeof(the struct). The error output is
 * optional; if supplied, initialize its struct_size. Unknown option flags are
 * rejected. Initialize options structs to zero before setting fields. */

/* Read a regular file into an owned immutable buffer. A trailing NUL byte is
 * available for convenience but is not included in the reported size. Text
 * reads validate UTF-8 without changing bytes, newlines, BOMs, or NUL bytes.
 * Reads follow symlinks to regular files; special files are rejected. */
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_fs_read_bytes_v1(
    const plainroot_core_fs_path_v1 *path,
    const plainroot_core_fs_read_options_v1 *options,
    plainroot_core_fs_buffer **output, plainroot_core_fs_error_v1 *error);
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_fs_read_utf8_v1(
    const plainroot_core_fs_path_v1 *path,
    const plainroot_core_fs_read_options_v1 *options,
    plainroot_core_fs_buffer **output, plainroot_core_fs_error_v1 *error);
PLAINROOT_CORE_API const uint8_t *plainroot_core_fs_buffer_data_v1(
    const plainroot_core_fs_buffer *buffer);
PLAINROOT_CORE_API size_t plainroot_core_fs_buffer_size_v1(
    const plainroot_core_fs_buffer *buffer);
PLAINROOT_CORE_API void plainroot_core_fs_buffer_release_v1(
    plainroot_core_fs_buffer *buffer);

/* Writes atomically replace the destination using a unique temporary file in
 * its parent directory. The final path is never followed through a symlink;
 * by default an observed final symlink is rejected. Without DURABLE, rename
 * gives atomic visibility but not crash durability. PRESERVE_PERMISSIONS keeps
 * the existing regular file's permission bits; otherwise file_mode applies.
 * DURABLE syncs file data before rename and the parent directory afterward. */
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_fs_write_bytes_v1(
    const plainroot_core_fs_path_v1 *path, const void *data, size_t size,
    const plainroot_core_fs_write_options_v1 *options,
    plainroot_core_fs_error_v1 *error);
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_fs_write_utf8_v1(
    const plainroot_core_fs_path_v1 *path, const char *text, size_t size,
    const plainroot_core_fs_write_options_v1 *options,
    plainroot_core_fs_error_v1 *error);

/* Metadata lookup does not follow symlinks unless requested. Directory listing
 * is nonrecursive, excludes dot entries, preserves native filename bytes, and
 * returns entries sorted by bytewise name order. Entry kinds are hints; call
 * stat when current metadata is required. */
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_fs_stat_v1(const plainroot_core_fs_path_v1 *path,
                          uint32_t flags,
                          plainroot_core_fs_metadata_v1 *output,
                          plainroot_core_fs_error_v1 *error);
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_fs_create_directories_v1(
    const plainroot_core_fs_path_v1 *path,
    plainroot_core_fs_error_v1 *error);
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_fs_list_directory_v1(
    const plainroot_core_fs_path_v1 *path,
    plainroot_core_fs_listing **output, plainroot_core_fs_error_v1 *error);
PLAINROOT_CORE_API size_t plainroot_core_fs_listing_count_v1(
    const plainroot_core_fs_listing *listing);
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_fs_listing_get_v1(const plainroot_core_fs_listing *listing,
                                 size_t index,
                                 plainroot_core_fs_entry_v1 *output);
PLAINROOT_CORE_API void plainroot_core_fs_listing_release_v1(
    plainroot_core_fs_listing *listing);

#ifdef __cplusplus
}
#endif

#endif
