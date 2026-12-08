/**
 * @file
 * @brief C++ ownership and I/O helpers for Core byte streams.
 *
 * The memory reader accepts borrowed bytes. Keep them alive for the lifetime
 * of the Reader and avoid concurrent use of a borrowed C handle.
 */

#ifndef PLAINROOT_CORE_STREAM_HPP
#define PLAINROOT_CORE_STREAM_HPP

#include <plainroot/core/filesystem.hpp>
#include <plainroot/core/stream.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <utility>

namespace plainroot::core::stream {

using Result = plainroot_core_stream_result_v1;

enum class SeekOrigin : uint32_t {
  begin = PLAINROOT_CORE_STREAM_SEEK_BEGIN,
  current = PLAINROOT_CORE_STREAM_SEEK_CURRENT,
  end = PLAINROOT_CORE_STREAM_SEEK_END,
};

struct Info {
  uint32_t capabilities = 0;
  uint64_t size_bytes = 0;

  bool size_known() const {
    return (capabilities & PLAINROOT_CORE_STREAM_CAPABILITY_SIZE_KNOWN) != 0;
  }
  bool seekable() const {
    return (capabilities & PLAINROOT_CORE_STREAM_CAPABILITY_SEEKABLE) != 0;
  }
};

struct FileVersion {
  uint64_t device = 0;
  uint64_t file_id = 0;
  uint64_t size_bytes = 0;
  int64_t modified_unix_seconds = 0;
  uint32_t modified_nanoseconds = 0;
  int64_t changed_unix_seconds = 0;
  uint32_t changed_nanoseconds = 0;

  bool operator==(const FileVersion&) const = default;
};

class Reader final {
 public:
  Reader() = default;
  ~Reader() { reset(); }

  Reader(const Reader&) = delete;
  Reader& operator=(const Reader&) = delete;

  Reader(Reader&& other) noexcept
      : handle_(std::exchange(other.handle_, nullptr)) {}

  Reader& operator=(Reader&& other) noexcept {
    if (this != &other) {
      reset();
      handle_ = std::exchange(other.handle_, nullptr);
    }
    return *this;
  }

  static Result open_file(std::string_view path, Reader& output,
                          int32_t* native_error = nullptr) {
    if (native_error != nullptr) *native_error = 0;
    plainroot_core_fs_path_v1 native_path{};
    if (!filesystem::make_path(path, native_path))
      return PLAINROOT_CORE_STREAM_INVALID_ARGUMENT;
    plainroot_core_stream_reader* handle = nullptr;
    const Result result = plainroot_core_stream_reader_open_file_v1(
        &native_path, &handle, native_error);
    if (result == PLAINROOT_CORE_STREAM_OK) {
      output.reset();
      output.handle_ = handle;
    }
    return result;
  }

  static Result open_memory(std::span<const std::byte> bytes, Reader& output) {
    plainroot_core_stream_reader* handle = nullptr;
    const Result result = plainroot_core_stream_reader_open_memory_v1(
        bytes.data(), bytes.size(), &handle);
    if (result == PLAINROOT_CORE_STREAM_OK) {
      output.reset();
      output.handle_ = handle;
    }
    return result;
  }

  Result read(std::span<std::byte> destination, size_t& bytes_read,
              int32_t* native_error = nullptr) {
    if (native_error != nullptr) *native_error = 0;
    if (handle_ == nullptr) {
      bytes_read = 0;
      return PLAINROOT_CORE_STREAM_INVALID_ARGUMENT;
    }
    return plainroot_core_stream_reader_read_v1(
        handle_, destination.data(), destination.size(), &bytes_read,
        native_error);
  }

  Result info(Info& output, int32_t* native_error = nullptr) const {
    if (native_error != nullptr) *native_error = 0;
    if (handle_ == nullptr) return PLAINROOT_CORE_STREAM_INVALID_ARGUMENT;
    plainroot_core_stream_info_v1 value{};
    value.struct_size = sizeof(value);
    const Result result = plainroot_core_stream_reader_get_info_v1(
        handle_, &value, native_error);
    if (result == PLAINROOT_CORE_STREAM_OK)
      output = {value.capabilities, value.size_bytes};
    return result;
  }

  Result file_version(FileVersion& output,
                      int32_t* native_error = nullptr) const {
    if (native_error != nullptr) *native_error = 0;
    if (handle_ == nullptr) return PLAINROOT_CORE_STREAM_INVALID_ARGUMENT;
    plainroot_core_stream_file_version_v1 value{};
    value.struct_size = sizeof(value);
    const Result result =
        plainroot_core_stream_reader_get_file_version_v1(
            handle_, &value, native_error);
    if (result == PLAINROOT_CORE_STREAM_OK) {
      output = {value.device,
                value.file_id,
                value.size_bytes,
                value.modified_unix_seconds,
                value.modified_nanoseconds,
                value.changed_unix_seconds,
                value.changed_nanoseconds};
    }
    return result;
  }

  Result tell(uint64_t& position, int32_t* native_error = nullptr) const {
    if (native_error != nullptr) *native_error = 0;
    if (handle_ == nullptr) return PLAINROOT_CORE_STREAM_INVALID_ARGUMENT;
    return plainroot_core_stream_reader_tell_v1(handle_, &position,
                                                native_error);
  }

  Result seek(int64_t offset, SeekOrigin origin, uint64_t& position,
              int32_t* native_error = nullptr) {
    if (native_error != nullptr) *native_error = 0;
    if (handle_ == nullptr) return PLAINROOT_CORE_STREAM_INVALID_ARGUMENT;
    return plainroot_core_stream_reader_seek_v1(
        handle_, offset,
        static_cast<plainroot_core_stream_seek_origin_v1>(origin), &position,
        native_error);
  }

  /* Borrowed handle for interoperating with C APIs. It remains valid only
   * while this Reader is alive; callers still serialize all reader operations. */
  plainroot_core_stream_reader* c_handle() const noexcept { return handle_; }

  explicit operator bool() const { return handle_ != nullptr; }

 private:
  void reset() {
    plainroot_core_stream_reader_release_v1(handle_);
    handle_ = nullptr;
  }

  plainroot_core_stream_reader* handle_ = nullptr;
};

}  // namespace plainroot::core::stream

#endif
