/**
 * @file
 * @brief Filesystem metadata, directory iteration, file I/O, atomic writes, async execution, and change notifications.
 *
 * Native path bytes are distinct from display text. Use the directory-root
 * operations for root-relative reads. The async executor and watcher expose
 * borrowed notification descriptors for owner-thread dispatch.
 */

#ifndef PLAINROOT_CORE_FILESYSTEM_H
#define PLAINROOT_CORE_FILESYSTEM_H

#include <plainroot/core/export.h>

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PLAINROOT_CORE_FS_DEFAULT_MAX_READ_BYTES (64u * 1024u * 1024u)
#define PLAINROOT_CORE_FS_ASYNC_DEFAULT_MAX_PENDING_BYTES (256u * 1024u * 1024u)
#define PLAINROOT_CORE_FS_ASYNC_DEFAULT_MAX_REQUEST_BYTES (64u * 1024u * 1024u)
#define PLAINROOT_CORE_FS_ASYNC_DEFAULT_MAX_QUEUED_REQUESTS 32u
#define PLAINROOT_CORE_FS_ASYNC_DEFAULT_MAX_PENDING_REQUESTS 64u
#define PLAINROOT_CORE_FS_ASYNC_DEFAULT_MAX_DIRECTORY_ENTRIES 4096u
#define PLAINROOT_CORE_FS_ASYNC_MAX_PATH_BYTES 4096u
#define PLAINROOT_CORE_FS_WATCH_DEFAULT_MAX_EVENTS 256u
#define PLAINROOT_CORE_FS_WATCH_MAX_EVENTS 4096u
#define PLAINROOT_CORE_FS_WATCH_MAX_ACTIVE 64u
#define PLAINROOT_CORE_FS_WATCH_MAX_PATH_BYTES 4096u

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
  /** The rename committed, but requested directory durability could not be
   * confirmed. Callers must not report that the previous file is intact. */
  PLAINROOT_CORE_FS_COMMITTED_NOT_DURABLE = 14,
  PLAINROOT_CORE_FS_NOT_SUPPORTED = 15,
  PLAINROOT_CORE_FS_BUSY = 16,
  PLAINROOT_CORE_FS_CANCELLED = 17,
  PLAINROOT_CORE_FS_SHUTTING_DOWN = 18,
  PLAINROOT_CORE_FS_WRONG_THREAD = 19,
  PLAINROOT_CORE_FS_NOT_READY = 20,
  PLAINROOT_CORE_FS_TOO_LATE = 21,
  PLAINROOT_CORE_FS_ALREADY_CONSUMED = 22,
  /** Home expansion was requested but HOME is unset or empty. */
  PLAINROOT_CORE_FS_HOME_UNAVAILABLE = 23,
  /** Environment expansion referenced a variable that is not set. */
  PLAINROOT_CORE_FS_ENVIRONMENT_VARIABLE_UNSET = 24,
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
  /** Native filesystem path bytes. They need not be UTF-8 and must not contain
   * NUL. Relative paths are resolved from the process working directory. */
  const char *data;
  size_t size;
} plainroot_core_fs_path_v1;

typedef struct plainroot_core_fs_error_v1 {
  uint32_t struct_size;
  /** Native errno value on Linux, or zero when the result has no OS error. */
  int32_t native_code;
} plainroot_core_fs_error_v1;

typedef struct plainroot_core_fs_read_options_v1 {
  uint32_t struct_size;
  /** Zero selects PLAINROOT_CORE_FS_DEFAULT_MAX_READ_BYTES. */
  uint64_t maximum_bytes;
  uint32_t flags;
} plainroot_core_fs_read_options_v1;

typedef struct plainroot_core_fs_root plainroot_core_fs_root;

/** Identity sampled from the same open file as the returned bytes. */
typedef struct plainroot_core_fs_file_identity_v1 {
  uint32_t struct_size;
  uint64_t device;
  uint64_t file_id;
} plainroot_core_fs_file_identity_v1;

enum {
  PLAINROOT_CORE_FS_WRITE_CREATE_PARENTS = 1u << 0,
  PLAINROOT_CORE_FS_WRITE_PRESERVE_PERMISSIONS = 1u << 1,
  PLAINROOT_CORE_FS_WRITE_DURABLE = 1u << 2,
  /** Replaces a final symlink entry itself; it never follows the link. */
  PLAINROOT_CORE_FS_WRITE_REPLACE_SYMLINK = 1u << 3,
  /** Atomically installs a new file only when the final path is absent. */
  PLAINROOT_CORE_FS_WRITE_NO_REPLACE = 1u << 4,
};

typedef struct plainroot_core_fs_write_options_v1 {
  uint32_t struct_size;
  uint32_t flags;
  /** New-file permission bits. Zero means a private 0600 file; a nonzero value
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
  /** Borrowed from the listing; valid until that listing is released. */
  const char *name;
  size_t name_size;
  plainroot_core_fs_entry_kind_v1 kind;
} plainroot_core_fs_entry_v1;

typedef struct plainroot_core_fs_buffer plainroot_core_fs_buffer;
typedef struct plainroot_core_fs_listing plainroot_core_fs_listing;
typedef struct plainroot_core_fs_atomic_writer
    plainroot_core_fs_atomic_writer;
typedef struct plainroot_core_fs_async_executor
    plainroot_core_fs_async_executor;
typedef struct plainroot_core_fs_async_request plainroot_core_fs_async_request;
typedef struct plainroot_core_fs_watcher plainroot_core_fs_watcher;

typedef enum plainroot_core_fs_async_request_state_v1 {
  PLAINROOT_CORE_FS_ASYNC_QUEUED = 0,
  PLAINROOT_CORE_FS_ASYNC_RUNNING = 1,
  PLAINROOT_CORE_FS_ASYNC_COMMITTING = 2,
  PLAINROOT_CORE_FS_ASYNC_COMPLETED = 3,
} plainroot_core_fs_async_request_state_v1;

typedef struct plainroot_core_fs_async_executor_options_v1 {
  uint32_t struct_size;
  /** Zero selects the library default (2 workers). */
  uint32_t worker_count;
  /** Bounds jobs waiting for a worker; zero selects the library default. */
  uint32_t maximum_queued_requests;
  /** Bounds accepted jobs until completion dispatch; zero selects the default. */
  uint32_t maximum_pending_requests;
  /** Zero selects the library default. Directory entries have a separate cap. */
  uint64_t maximum_pending_bytes;
  /** Maximum read limit or copied write payload for one request. */
  uint64_t maximum_request_bytes;
  /** Async directory listing limit; zero selects the library default. */
  uint32_t maximum_directory_entries;
} plainroot_core_fs_async_executor_options_v1;

typedef void (*plainroot_core_fs_async_completion_fn_v1)(
    plainroot_core_fs_async_request *request,
    plainroot_core_fs_result_v1 result, int32_t native_code, void *user_data);

typedef void (*plainroot_core_fs_async_wakeup_fn_v1)(void *user_data);

typedef enum plainroot_core_fs_watch_event_kind_v1 {
  PLAINROOT_CORE_FS_WATCH_CREATED = 1,
  PLAINROOT_CORE_FS_WATCH_REMOVED = 2,
  PLAINROOT_CORE_FS_WATCH_MODIFIED = 3,
  PLAINROOT_CORE_FS_WATCH_ATTRIBUTES_CHANGED = 4,
  PLAINROOT_CORE_FS_WATCH_RENAMED = 5,
  PLAINROOT_CORE_FS_WATCH_ROOT_UNAVAILABLE = 6,
  PLAINROOT_CORE_FS_WATCH_RESCAN_REQUIRED = 7,
} plainroot_core_fs_watch_event_kind_v1;

typedef struct plainroot_core_fs_watch_event_v1 {
  uint32_t struct_size;
  plainroot_core_fs_watch_event_kind_v1 kind;
  /** Borrowed native filename bytes, valid only during the callback. Empty for
   * root-unavailable and rescan-required events. Rename notices identify one
   * side only; callers should rescan when they need a complete rename pair. */
  const char *name;
  size_t name_size;
} plainroot_core_fs_watch_event_v1;

typedef void (*plainroot_core_fs_watch_callback_v1)(
    const plainroot_core_fs_watch_event_v1 *event, void *user_data);

/** A watcher observes one directory or one file path. File watches monitor the
 * parent/name relationship, so atomic replacement remains visible. Directory
 * watches are nonrecursive. Both report best-effort change hints. */
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_fs_watcher_watch_directory_v1(
    const plainroot_core_fs_path_v1 *path,
    plainroot_core_fs_watcher **output,
    plainroot_core_fs_error_v1 *error);
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_fs_watcher_watch_file_v1(
    const plainroot_core_fs_path_v1 *path,
    plainroot_core_fs_watcher **output,
    plainroot_core_fs_error_v1 *error);
/** The borrowed Linux notification fd is pollable. Do not read from or close it;
 * consume events through dispatch. */
PLAINROOT_CORE_API int plainroot_core_fs_watcher_notification_fd_v1(
    const plainroot_core_fs_watcher *watcher);
/** maximum_events==0 uses the library default. Event names are borrowed for the
 * callback. Dispatch and release belong to the creating thread. */
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_fs_watcher_dispatch_v1(
    plainroot_core_fs_watcher *watcher, size_t maximum_events,
    plainroot_core_fs_watch_callback_v1 callback, void *user_data,
    size_t *dispatched, plainroot_core_fs_error_v1 *error);
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_fs_watcher_release_v1(plainroot_core_fs_watcher *watcher);

/** The request is borrowed for the duration of the callback. Retain it to keep
 * its result beyond the callback. The callback always runs from dispatch on
 * the thread that created the executor. */
PLAINROOT_CORE_API void plainroot_core_fs_async_request_retain_v1(
    plainroot_core_fs_async_request *request);
PLAINROOT_CORE_API void plainroot_core_fs_async_request_release_v1(
    plainroot_core_fs_async_request *request);
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_fs_async_request_get_status_v1(
    const plainroot_core_fs_async_request *request,
    plainroot_core_fs_async_request_state_v1 *state,
    plainroot_core_fs_result_v1 *result, int32_t *native_code);
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_fs_async_request_cancel_v1(
    plainroot_core_fs_async_request *request);
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_fs_async_request_take_buffer_v1(
    plainroot_core_fs_async_request *request,
    plainroot_core_fs_buffer **output);
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_fs_async_request_get_metadata_v1(
    const plainroot_core_fs_async_request *request,
    plainroot_core_fs_metadata_v1 *output);
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_fs_async_request_take_listing_v1(
    plainroot_core_fs_async_request *request,
    plainroot_core_fs_listing **output);

/** A wakeup callback is a thread-safe notification only; it may run on a worker
 * or caller thread and must not touch UI state or call blocking executor
 * methods. The pollable fd is borrowed until executor release; callers must
 * not read from it or close it. A completion is delivered only by explicitly
 * calling dispatch on the creating thread. */
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_fs_async_executor_create_v1(
    const plainroot_core_fs_async_executor_options_v1 *options,
    plainroot_core_fs_async_wakeup_fn_v1 wakeup, void *wakeup_user_data,
    plainroot_core_fs_async_executor **output, int32_t *native_error);
PLAINROOT_CORE_API int plainroot_core_fs_async_executor_notification_fd_v1(
    const plainroot_core_fs_async_executor *executor);
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_fs_async_executor_dispatch_v1(
    plainroot_core_fs_async_executor *executor, size_t maximum_completions,
    size_t *dispatched);
/** Dispatch, shutdown, and release must run on the creating thread. Recursive
 * dispatch and shutdown or release from a completion callback return BUSY;
 * finish executor teardown after dispatch returns. Shutdown cancels queued
 * work, requests cancellation of running work, waits for workers, and leaves
 * terminal callbacks queued for owner-thread dispatch. */
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_fs_async_executor_shutdown_v1(
    plainroot_core_fs_async_executor *executor);
/** Release requires shutdown and all completion dispatch to finish. Retained
 * request handles may outlive the executor and keep their result data. */
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_fs_async_executor_release_v1(
    plainroot_core_fs_async_executor *executor);

PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_fs_async_read_bytes_v1(
    plainroot_core_fs_async_executor *executor,
    const plainroot_core_fs_path_v1 *path,
    const plainroot_core_fs_read_options_v1 *options,
    plainroot_core_fs_async_completion_fn_v1 completion, void *user_data,
    plainroot_core_fs_async_request **output);
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_fs_async_read_utf8_v1(
    plainroot_core_fs_async_executor *executor,
    const plainroot_core_fs_path_v1 *path,
    const plainroot_core_fs_read_options_v1 *options,
    plainroot_core_fs_async_completion_fn_v1 completion, void *user_data,
    plainroot_core_fs_async_request **output);
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_fs_async_write_bytes_v1(
    plainroot_core_fs_async_executor *executor,
    const plainroot_core_fs_path_v1 *path, const void *data, size_t size,
    const plainroot_core_fs_write_options_v1 *options,
    plainroot_core_fs_async_completion_fn_v1 completion, void *user_data,
    plainroot_core_fs_async_request **output);
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_fs_async_write_utf8_v1(
    plainroot_core_fs_async_executor *executor,
    const plainroot_core_fs_path_v1 *path, const char *text, size_t size,
    const plainroot_core_fs_write_options_v1 *options,
    plainroot_core_fs_async_completion_fn_v1 completion, void *user_data,
    plainroot_core_fs_async_request **output);
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_fs_async_stat_v1(
    plainroot_core_fs_async_executor *executor,
    const plainroot_core_fs_path_v1 *path, uint32_t flags,
    plainroot_core_fs_async_completion_fn_v1 completion, void *user_data,
    plainroot_core_fs_async_request **output);
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_fs_async_list_directory_v1(
    plainroot_core_fs_async_executor *executor,
    const plainroot_core_fs_path_v1 *path,
    plainroot_core_fs_async_completion_fn_v1 completion, void *user_data,
    plainroot_core_fs_async_request **output);
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_fs_async_create_directory_v1(
    plainroot_core_fs_async_executor *executor,
    const plainroot_core_fs_path_v1 *path,
    plainroot_core_fs_async_completion_fn_v1 completion, void *user_data,
    plainroot_core_fs_async_request **output);

/* Set every input/output struct_size to sizeof(the struct). The error output is
 * optional; if supplied, initialize its struct_size. Unknown option flags are
 * rejected. Initialize options structs to zero before setting fields. */

/** Read a regular file into an owned immutable buffer. A trailing NUL byte is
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

/** The supplied directory is the grant. Keep the returned handle alive while
 * reading from it. Renaming the granted directory does not change the grant.
 * Kernels without the required directory resolution support return
 * NOT_SUPPORTED. There is no path-based fallback. */
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_fs_root_open_v1(const plainroot_core_fs_path_v1 *directory,
    plainroot_core_fs_root **output, plainroot_core_fs_error_v1 *error);
PLAINROOT_CORE_API void plainroot_core_fs_root_release_v1(plainroot_core_fs_root *root);

/** Read a regular file using a native path relative to the open directory.
 * Relative links and parent components may resolve only within that directory.
 * Absolute paths and magic links are rejected. A path that leaves the grant
 * returns PERMISSION_DENIED. BUSY means resolution could not establish
 * containment during concurrent directory changes. Identity is optional.
 * The returned buffer is immutable and independent of the root handle. */
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_fs_root_read_bytes_v1(const plainroot_core_fs_root *root,
    const plainroot_core_fs_path_v1 *path,
    const plainroot_core_fs_read_options_v1 *options,
    plainroot_core_fs_buffer **output,
    plainroot_core_fs_file_identity_v1 *identity, plainroot_core_fs_error_v1 *error);

PLAINROOT_CORE_API const uint8_t *plainroot_core_fs_buffer_data_v1(
    const plainroot_core_fs_buffer *buffer);
PLAINROOT_CORE_API size_t plainroot_core_fs_buffer_size_v1(
    const plainroot_core_fs_buffer *buffer);
PLAINROOT_CORE_API void plainroot_core_fs_buffer_release_v1(
    plainroot_core_fs_buffer *buffer);

/** Writes atomically replace the destination using a unique temporary file in
 * its parent directory. The final path is never followed through a symlink;
 * by default an observed final symlink is rejected. Without DURABLE, rename
 * gives atomic visibility but not crash durability. PRESERVE_PERMISSIONS keeps
 * the existing regular file's permission bits; otherwise file_mode applies.
 * NO_REPLACE atomically creates only an absent destination and returns
 * ALREADY_EXISTS if another writer creates it first. DURABLE syncs file data
 * before commit and the parent directory afterward. */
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

/** Incremental atomic writer. Writes append bytes to a private temporary file
 * beside the destination. commit atomically replaces the destination using
 * the same symlink, permission, and durability rules as write_bytes. With
 * WRITE_NO_REPLACE, commit atomically installs the file only if the final path
 * is absent; a destination created during the write is preserved and returns
 * ALREADY_EXISTS. A failed write aborts the transaction. Release automatically
 * aborts an uncommitted transaction. Calls on one writer must be serialized by
 * its owner. */
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_fs_atomic_writer_open_v1(
    const plainroot_core_fs_path_v1 *path,
    const plainroot_core_fs_write_options_v1 *options,
    plainroot_core_fs_atomic_writer **output,
    plainroot_core_fs_error_v1 *error);
/** bytes_written reports the prefix appended by this call, including when an
 * I/O error occurs. An I/O failure aborts and consumes the transaction;
 * invalid arguments leave it open. */
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_fs_atomic_writer_write_v1(
    plainroot_core_fs_atomic_writer *writer, const void *data, size_t size,
    size_t *bytes_written, plainroot_core_fs_error_v1 *error);
PLAINROOT_CORE_API uint64_t plainroot_core_fs_atomic_writer_size_v1(
    const plainroot_core_fs_atomic_writer *writer);
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_fs_atomic_writer_commit_v1(
    plainroot_core_fs_atomic_writer *writer,
    plainroot_core_fs_error_v1 *error);
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_fs_atomic_writer_abort_v1(
    plainroot_core_fs_atomic_writer *writer,
    plainroot_core_fs_error_v1 *error);
PLAINROOT_CORE_API void plainroot_core_fs_atomic_writer_release_v1(
    plainroot_core_fs_atomic_writer *writer);

/** Metadata lookup does not follow symlinks unless requested. Directory listing
 * is nonrecursive, excludes dot entries, preserves native filename bytes, and
 * returns entries sorted by bytewise name order. A listing owns the names it
 * returns, but is not an atomic filesystem snapshot: entries can disappear or
 * change before they are used. Entry kinds are hints; call stat when current
 * metadata is required, and handle NOT_FOUND if the entry has disappeared. */
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_fs_stat_v1(const plainroot_core_fs_path_v1 *path,
                          uint32_t flags,
                          plainroot_core_fs_metadata_v1 *output,
                          plainroot_core_fs_error_v1 *error);
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_fs_create_directories_v1(
    const plainroot_core_fs_path_v1 *path,
    plainroot_core_fs_error_v1 *error);
/** Creates exactly one directory at path, using mode 0777 filtered by the
 * process umask. Parent directories are not created. An existing entry returns
 * ALREADY_EXISTS, including when it is already a directory. */
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_fs_create_directory_v1(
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
