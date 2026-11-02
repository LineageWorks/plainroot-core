#include "filesystem_internal.hpp"

#include <algorithm>
#include <cerrno>
#include <filesystem>
#include <memory>
#include <new>
#include <system_error>
#include <utility>

#include <dirent.h>
#include <sys/stat.h>

namespace {

using plainroot::core::filesystem::detail::kind_from_mode;
using plainroot::core::filesystem::detail::result_from_errno;
using plainroot::core::filesystem::detail::set_error;
using plainroot::core::filesystem::detail::valid_error_output;
using plainroot::core::filesystem::detail::valid_path;
using plainroot::core::filesystem::detail::valid_size;
using plainroot::core::filesystem::detail::OperationControl;
using plainroot::core::filesystem::detail::operation_cancelled;

plainroot_core_fs_result_v1 exception_result() {
  try {
    throw;
  } catch (const std::bad_alloc&) {
    return PLAINROOT_CORE_FS_OUT_OF_MEMORY;
  } catch (...) {
    return PLAINROOT_CORE_FS_IO_ERROR;
  }
}

plainroot_core_fs_entry_kind_v1 kind_from_dirent(unsigned char type) {
  switch (type) {
#ifdef DT_REG
    case DT_REG:
      return PLAINROOT_CORE_FS_ENTRY_REGULAR_FILE;
#endif
#ifdef DT_DIR
    case DT_DIR:
      return PLAINROOT_CORE_FS_ENTRY_DIRECTORY;
#endif
#ifdef DT_LNK
    case DT_LNK:
      return PLAINROOT_CORE_FS_ENTRY_SYMLINK;
#endif
#ifdef DT_UNKNOWN
    case DT_UNKNOWN:
      return PLAINROOT_CORE_FS_ENTRY_UNKNOWN;
#endif
    default:
      return PLAINROOT_CORE_FS_ENTRY_OTHER;
  }
}

bool bytewise_less(const std::string& left, const std::string& right) {
  return std::lexicographical_compare(
      left.begin(), left.end(), right.begin(), right.end(),
      [](char a, char b) {
        return static_cast<unsigned char>(a) < static_cast<unsigned char>(b);
      });
}

}  // namespace

extern "C" plainroot_core_fs_result_v1 plainroot_core_fs_stat_v1(
    const plainroot_core_fs_path_v1* path, uint32_t flags,
    plainroot_core_fs_metadata_v1* output,
    plainroot_core_fs_error_v1* error) {
  plainroot::core::filesystem::detail::clear_error_output(error);
  constexpr uint32_t known_flags = PLAINROOT_CORE_FS_STAT_FOLLOW_SYMLINKS;
  if (!valid_path(path) || output == nullptr ||
      !valid_size(output->struct_size, sizeof(*output)) ||
      (flags & ~known_flags) != 0 || !valid_error_output(error))
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;

  try {
    const std::string native_path(path->data, path->size);
    struct stat metadata {};
    const int status = (flags & PLAINROOT_CORE_FS_STAT_FOLLOW_SYMLINKS) != 0
                           ? stat(native_path.c_str(), &metadata)
                           : lstat(native_path.c_str(), &metadata);
    if (status != 0) {
      const int failure = errno;
      set_error(error, failure);
      return result_from_errno(failure);
    }

    output->struct_size = sizeof(*output);
    output->kind = kind_from_mode(metadata.st_mode);
    output->permissions = static_cast<uint32_t>(metadata.st_mode & 07777);
    output->size_bytes = metadata.st_size < 0
                             ? 0
                             : static_cast<uint64_t>(metadata.st_size);
    output->modified_unix_seconds = metadata.st_mtim.tv_sec;
    output->modified_nanoseconds =
        static_cast<uint32_t>(metadata.st_mtim.tv_nsec);
    return PLAINROOT_CORE_FS_OK;
  } catch (...) {
    return exception_result();
  }
}

extern "C" plainroot_core_fs_result_v1
plainroot_core_fs_create_directories_v1(
    const plainroot_core_fs_path_v1* path,
    plainroot_core_fs_error_v1* error) {
  plainroot::core::filesystem::detail::clear_error_output(error);
  if (!valid_path(path) || !valid_error_output(error))
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;

  try {
    const std::filesystem::path native_path(
        std::string(path->data, path->size));
    std::error_code filesystem_error;
    std::filesystem::create_directories(native_path, filesystem_error);
    if (filesystem_error) {
      set_error(error, filesystem_error.value());
      return result_from_errno(filesystem_error.value());
    }
    if (!std::filesystem::is_directory(native_path, filesystem_error)) {
      if (filesystem_error) {
        set_error(error, filesystem_error.value());
        return result_from_errno(filesystem_error.value());
      }
      return PLAINROOT_CORE_FS_NOT_DIRECTORY;
    }
    return PLAINROOT_CORE_FS_OK;
  } catch (...) {
    return exception_result();
  }
}

extern "C" plainroot_core_fs_result_v1
plainroot_core_fs_create_directory_v1(
    const plainroot_core_fs_path_v1* path,
    plainroot_core_fs_error_v1* error) {
  plainroot::core::filesystem::detail::clear_error_output(error);
  if (!valid_path(path) || !valid_error_output(error))
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;

  try {
    const std::string native_path(path->data, path->size);
    if (mkdir(native_path.c_str(), 0777) == 0)
      return PLAINROOT_CORE_FS_OK;
    const int failure = errno;
    set_error(error, failure);
    return result_from_errno(failure);
  } catch (...) {
    return exception_result();
  }
}

plainroot_core_fs_result_v1
plainroot::core::filesystem::detail::list_directory_controlled(
    const plainroot_core_fs_path_v1* path,
    plainroot_core_fs_listing** output,
    plainroot_core_fs_error_v1* error, size_t maximum_entries,
    const OperationControl* control) {
  plainroot::core::filesystem::detail::clear_error_output(error);
  if (output != nullptr) *output = nullptr;
  if (!valid_path(path) || output == nullptr || !valid_error_output(error))
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  if (operation_cancelled(control)) return PLAINROOT_CORE_FS_CANCELLED;

  try {
    const std::string native_path(path->data, path->size);
    DIR* raw_directory = opendir(native_path.c_str());
    if (raw_directory == nullptr) {
      const int failure = errno;
      set_error(error, failure);
      return result_from_errno(failure);
    }
    const auto close_directory = [](DIR* directory) {
      if (directory != nullptr) closedir(directory);
    };
    std::unique_ptr<DIR, decltype(close_directory)> directory(raw_directory,
                                                               close_directory);
    auto listing = std::make_unique<plainroot_core_fs_listing>();

    errno = 0;
    while (dirent* item = readdir(directory.get())) {
      if (operation_cancelled(control)) return PLAINROOT_CORE_FS_CANCELLED;
      if (item->d_name[0] == '.' &&
          (item->d_name[1] == '\0' ||
           (item->d_name[1] == '.' && item->d_name[2] == '\0'))) {
        errno = 0;
        continue;
      }
      if (maximum_entries != 0 &&
          listing->entries.size() >= maximum_entries)
        return PLAINROOT_CORE_FS_TOO_LARGE;
      listing->entries.push_back(
          {item->d_name, kind_from_dirent(item->d_type)});
      errno = 0;
    }
    if (errno != 0) {
      const int failure = errno;
      set_error(error, failure);
      return result_from_errno(failure);
    }

    std::sort(listing->entries.begin(), listing->entries.end(),
              [](const auto& left, const auto& right) {
                return bytewise_less(left.name, right.name);
              });
    *output = listing.release();
    return PLAINROOT_CORE_FS_OK;
  } catch (...) {
    return exception_result();
  }
}

extern "C" plainroot_core_fs_result_v1 plainroot_core_fs_list_directory_v1(
    const plainroot_core_fs_path_v1* path,
    plainroot_core_fs_listing** output,
    plainroot_core_fs_error_v1* error) {
  return plainroot::core::filesystem::detail::list_directory_controlled(
      path, output, error, 0, nullptr);
}

extern "C" size_t plainroot_core_fs_listing_count_v1(
    const plainroot_core_fs_listing* listing) {
  return listing == nullptr ? 0 : listing->entries.size();
}

extern "C" plainroot_core_fs_result_v1 plainroot_core_fs_listing_get_v1(
    const plainroot_core_fs_listing* listing, size_t index,
    plainroot_core_fs_entry_v1* output) {
  if (listing == nullptr || output == nullptr ||
      !valid_size(output->struct_size, sizeof(*output)))
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  if (index >= listing->entries.size()) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;

  const auto& entry = listing->entries[index];
  output->struct_size = sizeof(*output);
  output->name = entry.name.c_str();
  output->name_size = entry.name.size();
  output->kind = entry.kind;
  return PLAINROOT_CORE_FS_OK;
}

extern "C" void plainroot_core_fs_listing_release_v1(
    plainroot_core_fs_listing* listing) {
  delete listing;
}
