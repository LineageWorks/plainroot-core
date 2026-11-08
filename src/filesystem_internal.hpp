#ifndef PLAINROOT_CORE_FILESYSTEM_INTERNAL_HPP
#define PLAINROOT_CORE_FILESYSTEM_INTERNAL_HPP

#include <plainroot/core/filesystem.h>

#include <cerrno>
#include <cstring>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <sys/types.h>
#include <vector>

struct plainroot_core_fs_buffer {
  std::vector<uint8_t> storage;
  size_t size = 0;
};

struct plainroot_core_fs_listing_entry {
  std::string name;
  plainroot_core_fs_entry_kind_v1 kind = PLAINROOT_CORE_FS_ENTRY_UNKNOWN;
};

struct plainroot_core_fs_listing {
  std::vector<plainroot_core_fs_listing_entry> entries;
};

namespace plainroot::core::filesystem::detail {

enum class TestCommitCheckpoint { BeforeBeginCommit, EnteredCommit };

struct TestWriteSyscalls {
  void *user_data = nullptr;
  ssize_t (*write)(void *user_data, int fd, const void *data, size_t size) =
      nullptr;
  int (*fsync)(void *user_data, int fd) = nullptr;
  int (*unlinkat)(void *user_data, int directory_fd, const char *path,
                  int flags) = nullptr;
};

struct OperationControl {
  void *user_data = nullptr;
  bool (*is_cancelled)(void *user_data) = nullptr;
  bool (*begin_commit)(void *user_data) = nullptr;
  void *test_checkpoint_user_data = nullptr;
  void (*test_commit_checkpoint)(
      void *user_data, TestCommitCheckpoint checkpoint) noexcept = nullptr;
  const TestWriteSyscalls *test_write_syscalls = nullptr;
};

inline bool valid_size(uint32_t provided, size_t expected) {
  return provided >= expected;
}

inline bool valid_path(const plainroot_core_fs_path_v1 *path) {
  return path != nullptr && valid_size(path->struct_size, sizeof(*path)) &&
         path->data != nullptr && path->size != 0 &&
         std::memchr(path->data, '\0', path->size) == nullptr;
}

inline std::string path_string(const plainroot_core_fs_path_v1 *path) {
  return std::string(path->data, path->size);
}

inline bool valid_error_output(const plainroot_core_fs_error_v1 *error) {
  return error == nullptr || valid_size(error->struct_size, sizeof(*error));
}

inline void clear_error_output(plainroot_core_fs_error_v1 *error) {
  if (error != nullptr && valid_error_output(error)) error->native_code = 0;
}

inline void set_error(plainroot_core_fs_error_v1 *error, int native_code) {
  if (error != nullptr) {
    error->struct_size = sizeof(*error);
    error->native_code = native_code;
  }
}

inline bool operation_cancelled(const OperationControl *control) {
  return control != nullptr && control->is_cancelled != nullptr &&
         control->is_cancelled(control->user_data);
}

inline plainroot_core_fs_result_v1 result_from_errno(int error) {
  switch (error) {
    case 0:
      return PLAINROOT_CORE_FS_OK;
    case ENOENT:
      return PLAINROOT_CORE_FS_NOT_FOUND;
    case EEXIST:
      return PLAINROOT_CORE_FS_ALREADY_EXISTS;
    case EACCES:
    case EPERM:
      return PLAINROOT_CORE_FS_PERMISSION_DENIED;
    case ENOTDIR:
      return PLAINROOT_CORE_FS_NOT_DIRECTORY;
    case EISDIR:
      return PLAINROOT_CORE_FS_IS_DIRECTORY;
    case ENOSPC:
      return PLAINROOT_CORE_FS_NO_SPACE;
    case EROFS:
      return PLAINROOT_CORE_FS_READ_ONLY;
    case ENOMEM:
      return PLAINROOT_CORE_FS_OUT_OF_MEMORY;
#ifdef ENOTSUP
    case ENOTSUP:
      return PLAINROOT_CORE_FS_NOT_SUPPORTED;
#endif
#if defined(EOPNOTSUPP) && (!defined(ENOTSUP) || EOPNOTSUPP != ENOTSUP)
    case EOPNOTSUPP:
      return PLAINROOT_CORE_FS_NOT_SUPPORTED;
#endif
    default:
      return PLAINROOT_CORE_FS_IO_ERROR;
  }
}

inline plainroot_core_fs_entry_kind_v1 kind_from_mode(mode_t mode) {
  if (S_ISREG(mode)) return PLAINROOT_CORE_FS_ENTRY_REGULAR_FILE;
  if (S_ISDIR(mode)) return PLAINROOT_CORE_FS_ENTRY_DIRECTORY;
  if (S_ISLNK(mode)) return PLAINROOT_CORE_FS_ENTRY_SYMLINK;
  return PLAINROOT_CORE_FS_ENTRY_OTHER;
}

bool valid_utf8(const uint8_t *data, size_t size);

plainroot_core_fs_result_v1 read_file_controlled(
    const plainroot_core_fs_path_v1 *path,
    const plainroot_core_fs_read_options_v1 *options,
    plainroot_core_fs_buffer **output, plainroot_core_fs_error_v1 *error,
    bool require_utf8, const OperationControl *control);
plainroot_core_fs_result_v1 write_file_controlled(
    const plainroot_core_fs_path_v1 *path, const void *data, size_t size,
    const plainroot_core_fs_write_options_v1 *options,
    plainroot_core_fs_error_v1 *error, bool require_utf8,
    const OperationControl *control);
plainroot_core_fs_result_v1 write_file_transaction_controlled(
    const plainroot_core_fs_path_v1 *path, const void *data, size_t size,
    const plainroot_core_fs_write_options_v1 *options,
    plainroot_core_fs_error_v1 *error, bool require_utf8,
    const OperationControl *control);
plainroot_core_fs_result_v1 list_directory_controlled(
    const plainroot_core_fs_path_v1 *path,
    plainroot_core_fs_listing **output, plainroot_core_fs_error_v1 *error,
    size_t maximum_entries, const OperationControl *control);

}  // namespace plainroot::core::filesystem::detail

#endif
