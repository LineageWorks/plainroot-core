/**
 * @file
 * @brief A C++ lifetime wrapper for staging and committing atomic file writes.
 *
 * Open a destination, write to its staged file, and commit to replace the
 * destination. Destruction removes an uncommitted temporary file.
 */

#ifndef PLAINROOT_CORE_FILESYSTEM_ATOMIC_WRITER_HPP
#define PLAINROOT_CORE_FILESYSTEM_ATOMIC_WRITER_HPP

#include <plainroot/core/filesystem.hpp>

#include <cstddef>
#include <span>
#include <string_view>
#include <utility>

namespace plainroot::core::filesystem {

/* Move-only RAII wrapper for the incremental atomic C writer. Destruction
 * removes an uncommitted temporary file. */
class AtomicWriter {
 public:
  AtomicWriter() = default;
  ~AtomicWriter() { reset(); }
  AtomicWriter(const AtomicWriter &) = delete;
  AtomicWriter &operator=(const AtomicWriter &) = delete;

  AtomicWriter(AtomicWriter &&other) noexcept
      : handle_(std::exchange(other.handle_, nullptr)) {}

  AtomicWriter &operator=(AtomicWriter &&other) noexcept {
    if (this != &other) {
      reset();
      handle_ = std::exchange(other.handle_, nullptr);
    }
    return *this;
  }

  Result open(std::string_view path, WriteOptions options = {},
              int32_t *native_error = nullptr) {
    if (native_error != nullptr) *native_error = 0;
    reset();
    plainroot_core_fs_path_v1 native_path{};
    if (!make_path(path, native_path)) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
    plainroot_core_fs_write_options_v1 native_options{};
    native_options.struct_size = sizeof(native_options);
    native_options.flags = options.flags;
    native_options.file_mode = options.file_mode;
    plainroot_core_fs_error_v1 error{};
    error.struct_size = sizeof(error);
    const Result result = plainroot_core_fs_atomic_writer_open_v1(
        &native_path, &native_options, &handle_, &error);
    if (native_error != nullptr) *native_error = error.native_code;
    return result;
  }

  Result write(std::span<const std::byte> bytes,
               size_t *bytes_written = nullptr,
               int32_t *native_error = nullptr) {
    return write_bytes(bytes.data(), bytes.size(), bytes_written, native_error);
  }

  Result write(std::string_view text, size_t *bytes_written = nullptr,
               int32_t *native_error = nullptr) {
    return write_bytes(text.data(), text.size(), bytes_written, native_error);
  }

  Result commit(int32_t *native_error = nullptr) {
    if (native_error != nullptr) *native_error = 0;
    if (handle_ == nullptr) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
    plainroot_core_fs_error_v1 error{};
    error.struct_size = sizeof(error);
    const Result result =
        plainroot_core_fs_atomic_writer_commit_v1(handle_, &error);
    if (native_error != nullptr) *native_error = error.native_code;
    return result;
  }

  Result abort(int32_t *native_error = nullptr) {
    if (native_error != nullptr) *native_error = 0;
    if (handle_ == nullptr) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
    plainroot_core_fs_error_v1 error{};
    error.struct_size = sizeof(error);
    const Result result =
        plainroot_core_fs_atomic_writer_abort_v1(handle_, &error);
    if (native_error != nullptr) *native_error = error.native_code;
    return result;
  }

  uint64_t size_bytes() const {
    return plainroot_core_fs_atomic_writer_size_v1(handle_);
  }

  explicit operator bool() const { return handle_ != nullptr; }

 private:
  Result write_bytes(const void *data, size_t size, size_t *bytes_written,
                     int32_t *native_error) {
    if (native_error != nullptr) *native_error = 0;
    if (bytes_written != nullptr) *bytes_written = 0;
    if (handle_ == nullptr) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
    plainroot_core_fs_error_v1 error{};
    error.struct_size = sizeof(error);
    const Result result = plainroot_core_fs_atomic_writer_write_v1(
        handle_, data, size, bytes_written, &error);
    if (native_error != nullptr) *native_error = error.native_code;
    return result;
  }

  void reset() {
    plainroot_core_fs_atomic_writer_release_v1(handle_);
    handle_ = nullptr;
  }

  plainroot_core_fs_atomic_writer *handle_ = nullptr;
};

}  // namespace plainroot::core::filesystem

#endif
