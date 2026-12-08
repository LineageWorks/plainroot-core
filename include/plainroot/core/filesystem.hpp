/**
 * @file
 * @brief C++ wrappers for synchronous Core filesystem operations and their result values.
 */

#ifndef PLAINROOT_CORE_FILESYSTEM_HPP
#define PLAINROOT_CORE_FILESYSTEM_HPP

#include <plainroot/core/filesystem.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <utility>

namespace plainroot::core::filesystem {

using Result = plainroot_core_fs_result_v1;
using EntryKind = plainroot_core_fs_entry_kind_v1;

struct ReadOptions {
  uint64_t maximum_bytes = PLAINROOT_CORE_FS_DEFAULT_MAX_READ_BYTES;
};

struct WriteOptions {
  uint32_t flags = 0;
  /* Zero creates a private 0600 file. Nonzero permission bits apply exactly. */
  uint32_t file_mode = 0;
};

struct Metadata {
  EntryKind kind = PLAINROOT_CORE_FS_ENTRY_UNKNOWN;
  uint32_t permissions = 0;
  uint64_t size_bytes = 0;
  int64_t modified_unix_seconds = 0;
  uint32_t modified_nanoseconds = 0;
};

struct Entry {
  /* The view remains valid while its DirectoryListing remains alive. */
  std::string_view name;
  EntryKind kind = PLAINROOT_CORE_FS_ENTRY_UNKNOWN;
};

class Buffer {
 public:
  Buffer() = default;
  ~Buffer() { reset(); }
  Buffer(const Buffer&) = delete;
  Buffer& operator=(const Buffer&) = delete;

  Buffer(Buffer&& other) noexcept
      : handle_(std::exchange(other.handle_, nullptr)) {}

  Buffer& operator=(Buffer&& other) noexcept {
    if (this != &other) {
      reset();
      handle_ = std::exchange(other.handle_, nullptr);
    }
    return *this;
  }

  std::span<const std::byte> bytes() const {
    if (handle_ == nullptr) return {};
    return {reinterpret_cast<const std::byte*>(
                plainroot_core_fs_buffer_data_v1(handle_)),
            plainroot_core_fs_buffer_size_v1(handle_)};
  }

  std::string_view text() const {
    if (handle_ == nullptr) return {};
    const auto contents = bytes();
    return {reinterpret_cast<const char*>(contents.data()), contents.size()};
  }

  explicit operator bool() const { return handle_ != nullptr; }

 private:
  void reset() {
    plainroot_core_fs_buffer_release_v1(handle_);
    handle_ = nullptr;
  }

  plainroot_core_fs_buffer* handle_ = nullptr;
  friend class AsyncRequest;
  friend Result read_bytes(std::string_view, Buffer&, ReadOptions,
                           int32_t*);
  friend Result read_utf8(std::string_view, Buffer&, ReadOptions, int32_t*);
  friend Result read_bytes_at(const plainroot_core_fs_root*, std::string_view,
                              Buffer&, ReadOptions, plainroot_core_fs_file_identity_v1*, int32_t*);
};

class DirectoryListing {
 public:
  DirectoryListing() = default;
  ~DirectoryListing() { reset(); }
  DirectoryListing(const DirectoryListing&) = delete;
  DirectoryListing& operator=(const DirectoryListing&) = delete;

  DirectoryListing(DirectoryListing&& other) noexcept
      : handle_(std::exchange(other.handle_, nullptr)) {}

  DirectoryListing& operator=(DirectoryListing&& other) noexcept {
    if (this != &other) {
      reset();
      handle_ = std::exchange(other.handle_, nullptr);
    }
    return *this;
  }

  size_t size() const { return plainroot_core_fs_listing_count_v1(handle_); }

  Result get(size_t index, Entry& output) const {
    if (handle_ == nullptr) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
    plainroot_core_fs_entry_v1 value{};
    value.struct_size = sizeof(value);
    const Result result =
        plainroot_core_fs_listing_get_v1(handle_, index, &value);
    if (result == PLAINROOT_CORE_FS_OK)
      output = {std::string_view(value.name, value.name_size), value.kind};
    return result;
  }

  explicit operator bool() const { return handle_ != nullptr; }

 private:
  void reset() {
    plainroot_core_fs_listing_release_v1(handle_);
    handle_ = nullptr;
  }

  plainroot_core_fs_listing* handle_ = nullptr;
  friend class AsyncRequest;
  friend Result list_directory(std::string_view, DirectoryListing&,
                               int32_t*);
};

inline bool make_path(std::string_view path,
                      plainroot_core_fs_path_v1& output) {
  if (path.empty() || path.find('\0') != std::string_view::npos) return false;
  output = {};
  output.struct_size = sizeof(output);
  output.data = path.data();
  output.size = path.size();
  return true;
}

class DirectoryRoot {
 public:
  DirectoryRoot() = default;
  ~DirectoryRoot() { plainroot_core_fs_root_release_v1(handle_); }
  DirectoryRoot(const DirectoryRoot&) = delete;
  DirectoryRoot& operator=(const DirectoryRoot&) = delete;
  DirectoryRoot(DirectoryRoot&& other) noexcept
      : handle_(std::exchange(other.handle_, nullptr)) {}

  DirectoryRoot& operator=(DirectoryRoot&& other) noexcept {
    if (this != &other) {
      plainroot_core_fs_root_release_v1(handle_);
      handle_ = std::exchange(other.handle_, nullptr);
    }
    return *this;
  }

  Result open(std::string_view directory, int32_t* native_error = nullptr) {
    if (native_error != nullptr) *native_error = 0;
    plainroot_core_fs_path_v1 path{};
    if (!make_path(directory, path)) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
    plainroot_core_fs_error_v1 error{.struct_size = sizeof(error), .native_code = 0};
    plainroot_core_fs_root* candidate = nullptr;
    const auto result = plainroot_core_fs_root_open_v1(&path, &candidate, &error);
    if (result == PLAINROOT_CORE_FS_OK) {
      plainroot_core_fs_root_release_v1(handle_);
      handle_ = candidate;
    }
    if (native_error != nullptr) *native_error = error.native_code;
    return result;
  }

  const plainroot_core_fs_root* c_handle() const noexcept { return handle_; }

 private:
  plainroot_core_fs_root* handle_ = nullptr;
};

inline Result read_bytes_at(const plainroot_core_fs_root* root, std::string_view path,
                            Buffer& output, ReadOptions options = {},
                            plainroot_core_fs_file_identity_v1* identity = nullptr,
                            int32_t* native_error = nullptr) {
  if (native_error != nullptr) *native_error = 0;
  plainroot_core_fs_path_v1 native_path{};
  if (!make_path(path, native_path)) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  plainroot_core_fs_read_options_v1 native_options{};
  native_options.struct_size = sizeof(native_options);
  native_options.maximum_bytes = options.maximum_bytes;
  plainroot_core_fs_error_v1 error{.struct_size = sizeof(error), .native_code = 0};
  plainroot_core_fs_file_identity_v1 observed{};
  observed.struct_size = sizeof(observed);
  plainroot_core_fs_buffer* handle = nullptr;
  const Result result = plainroot_core_fs_root_read_bytes_v1(
      root, &native_path, &native_options, &handle,
      identity == nullptr ? nullptr : &observed, &error);
  if (result == PLAINROOT_CORE_FS_OK) {
    output.reset();
    output.handle_ = handle;
    if (identity != nullptr) *identity = observed;
  }
  if (native_error != nullptr) *native_error = error.native_code;
  return result;
}

inline Result read_bytes(std::string_view path, Buffer& output,
                         ReadOptions options = {},
                         int32_t* native_error = nullptr) {
  if (native_error != nullptr) *native_error = 0;
  plainroot_core_fs_path_v1 native_path{};
  if (!make_path(path, native_path)) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  plainroot_core_fs_read_options_v1 native_options{};
  native_options.struct_size = sizeof(native_options);
  native_options.maximum_bytes = options.maximum_bytes;
  plainroot_core_fs_error_v1 error{};
  error.struct_size = sizeof(error);
  plainroot_core_fs_buffer* handle = nullptr;
  const Result result = plainroot_core_fs_read_bytes_v1(
      &native_path, &native_options, &handle, &error);
  if (result == PLAINROOT_CORE_FS_OK) {
    output.reset();
    output.handle_ = handle;
  }
  if (native_error != nullptr) *native_error = error.native_code;
  return result;
}

inline Result read_utf8(std::string_view path, Buffer& output,
                        ReadOptions options = {},
                        int32_t* native_error = nullptr) {
  if (native_error != nullptr) *native_error = 0;
  plainroot_core_fs_path_v1 native_path{};
  if (!make_path(path, native_path)) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  plainroot_core_fs_read_options_v1 native_options{};
  native_options.struct_size = sizeof(native_options);
  native_options.maximum_bytes = options.maximum_bytes;
  plainroot_core_fs_error_v1 error{};
  error.struct_size = sizeof(error);
  plainroot_core_fs_buffer* handle = nullptr;
  const Result result = plainroot_core_fs_read_utf8_v1(
      &native_path, &native_options, &handle, &error);
  if (result == PLAINROOT_CORE_FS_OK) {
    output.reset();
    output.handle_ = handle;
  }
  if (native_error != nullptr) *native_error = error.native_code;
  return result;
}

inline Result write_bytes(std::string_view path,
                          std::span<const std::byte> contents,
                          WriteOptions options = {},
                          int32_t* native_error = nullptr) {
  if (native_error != nullptr) *native_error = 0;
  plainroot_core_fs_path_v1 native_path{};
  if (!make_path(path, native_path)) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  plainroot_core_fs_write_options_v1 native_options{};
  native_options.struct_size = sizeof(native_options);
  native_options.flags = options.flags;
  native_options.file_mode = options.file_mode;
  plainroot_core_fs_error_v1 error{};
  error.struct_size = sizeof(error);
  const Result result = plainroot_core_fs_write_bytes_v1(
      &native_path, contents.data(), contents.size(), &native_options, &error);
  if (native_error != nullptr) *native_error = error.native_code;
  return result;
}

inline Result write_utf8(std::string_view path, std::string_view contents,
                         WriteOptions options = {},
                         int32_t* native_error = nullptr) {
  if (native_error != nullptr) *native_error = 0;
  plainroot_core_fs_path_v1 native_path{};
  if (!make_path(path, native_path)) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  plainroot_core_fs_write_options_v1 native_options{};
  native_options.struct_size = sizeof(native_options);
  native_options.flags = options.flags;
  native_options.file_mode = options.file_mode;
  plainroot_core_fs_error_v1 error{};
  error.struct_size = sizeof(error);
  const Result result = plainroot_core_fs_write_utf8_v1(
      &native_path, contents.data(), contents.size(), &native_options, &error);
  if (native_error != nullptr) *native_error = error.native_code;
  return result;
}

inline Result stat(std::string_view path, Metadata& output,
                   bool follow_symlinks = false,
                   int32_t* native_error = nullptr) {
  if (native_error != nullptr) *native_error = 0;
  plainroot_core_fs_path_v1 native_path{};
  if (!make_path(path, native_path)) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  plainroot_core_fs_metadata_v1 value{};
  value.struct_size = sizeof(value);
  plainroot_core_fs_error_v1 error{};
  error.struct_size = sizeof(error);
  const uint32_t flags = follow_symlinks
                             ? PLAINROOT_CORE_FS_STAT_FOLLOW_SYMLINKS
                             : 0;
  const Result result = plainroot_core_fs_stat_v1(
      &native_path, flags, &value, &error);
  if (result == PLAINROOT_CORE_FS_OK)
    output = {value.kind, value.permissions, value.size_bytes,
              value.modified_unix_seconds, value.modified_nanoseconds};
  if (native_error != nullptr) *native_error = error.native_code;
  return result;
}

inline Result create_directories(std::string_view path,
                                 int32_t* native_error = nullptr) {
  if (native_error != nullptr) *native_error = 0;
  plainroot_core_fs_path_v1 native_path{};
  if (!make_path(path, native_path)) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  plainroot_core_fs_error_v1 error{};
  error.struct_size = sizeof(error);
  const Result result =
      plainroot_core_fs_create_directories_v1(&native_path, &error);
  if (native_error != nullptr) *native_error = error.native_code;
  return result;
}

inline Result create_directory(std::string_view path,
                               int32_t* native_error = nullptr) {
  if (native_error != nullptr) *native_error = 0;
  plainroot_core_fs_path_v1 native_path{};
  if (!make_path(path, native_path)) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  plainroot_core_fs_error_v1 error{};
  error.struct_size = sizeof(error);
  const Result result =
      plainroot_core_fs_create_directory_v1(&native_path, &error);
  if (native_error != nullptr) *native_error = error.native_code;
  return result;
}

inline Result list_directory(std::string_view path,
                             DirectoryListing& output,
                             int32_t* native_error = nullptr) {
  if (native_error != nullptr) *native_error = 0;
  plainroot_core_fs_path_v1 native_path{};
  if (!make_path(path, native_path)) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  plainroot_core_fs_error_v1 error{};
  error.struct_size = sizeof(error);
  plainroot_core_fs_listing* handle = nullptr;
  const Result result = plainroot_core_fs_list_directory_v1(
      &native_path, &handle, &error);
  if (result == PLAINROOT_CORE_FS_OK) {
    output.reset();
    output.handle_ = handle;
  }
  if (native_error != nullptr) *native_error = error.native_code;
  return result;
}

}  // namespace plainroot::core::filesystem

#endif
