#include <plainroot/core/stream.hpp>

#include "filesystem_internal.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <new>
#include <string>
#include <utility>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

using plainroot::core::filesystem::detail::valid_path;
using ReaderResult = plainroot_core_stream_result_v1;

class FileDescriptor {
 public:
  explicit FileDescriptor(int value = -1) : value_(value) {}
  ~FileDescriptor() {
    if (value_ >= 0) close(value_);
  }
  FileDescriptor(const FileDescriptor&) = delete;
  FileDescriptor& operator=(const FileDescriptor&) = delete;

  int get() const { return value_; }
  int release() { return std::exchange(value_, -1); }

 private:
  int value_;
};

ReaderResult result_from_errno(int error) {
  switch (error) {
    case EINVAL:
      return PLAINROOT_CORE_STREAM_INVALID_ARGUMENT;
    case ENOENT:
      return PLAINROOT_CORE_STREAM_NOT_FOUND;
    case EACCES:
    case EPERM:
      return PLAINROOT_CORE_STREAM_PERMISSION_DENIED;
    case ENOTDIR:
      return PLAINROOT_CORE_STREAM_NOT_DIRECTORY;
    case ENOMEM:
      return PLAINROOT_CORE_STREAM_OUT_OF_MEMORY;
#ifdef ENOTSUP
    case ENOTSUP:
      return PLAINROOT_CORE_STREAM_NOT_SUPPORTED;
#endif
#if defined(EOPNOTSUPP) && (!defined(ENOTSUP) || EOPNOTSUPP != ENOTSUP)
    case EOPNOTSUPP:
      return PLAINROOT_CORE_STREAM_NOT_SUPPORTED;
#endif
    default:
      return PLAINROOT_CORE_STREAM_IO_ERROR;
  }
}

void set_native_error(int32_t* output, int error) {
  if (output != nullptr) *output = error;
}

ReaderResult compute_memory_position(uint64_t base, int64_t offset,
                                     uint64_t& output) {
  if (offset < 0) {
    const uint64_t magnitude =
        static_cast<uint64_t>(-(offset + 1)) + static_cast<uint64_t>(1);
    if (magnitude > base) return PLAINROOT_CORE_STREAM_INVALID_ARGUMENT;
    output = base - magnitude;
    return PLAINROOT_CORE_STREAM_OK;
  }

  const uint64_t positive = static_cast<uint64_t>(offset);
  if (positive > std::numeric_limits<uint64_t>::max() - base)
    return PLAINROOT_CORE_STREAM_TOO_LARGE;
  output = base + positive;
  return output <= std::numeric_limits<size_t>::max()
             ? PLAINROOT_CORE_STREAM_OK
             : PLAINROOT_CORE_STREAM_TOO_LARGE;
}

ReaderResult exception_result() {
  try {
    throw;
  } catch (const std::bad_alloc&) {
    return PLAINROOT_CORE_STREAM_OUT_OF_MEMORY;
  } catch (...) {
    return PLAINROOT_CORE_STREAM_IO_ERROR;
  }
}

}  // namespace

struct plainroot_core_stream_reader {
  enum class Kind { File, Memory };

  ~plainroot_core_stream_reader() {
    if (file_descriptor >= 0) close(file_descriptor);
  }

  Kind kind = Kind::Memory;
  int file_descriptor = -1;
  const unsigned char* memory = nullptr;
  size_t memory_size = 0;
  size_t memory_position = 0;
  bool seekable = false;
};

extern "C" plainroot_core_stream_result_v1
plainroot_core_stream_reader_open_file_v1(
    const plainroot_core_fs_path_v1* path,
    plainroot_core_stream_reader** output, int32_t* native_error) {
  if (native_error != nullptr) *native_error = 0;
  if (output != nullptr) *output = nullptr;
  if (output == nullptr || !valid_path(path))
    return PLAINROOT_CORE_STREAM_INVALID_ARGUMENT;

  try {
    const std::string native_path(path->data, path->size);
    FileDescriptor file(open(native_path.c_str(), O_RDONLY | O_CLOEXEC |
                                                     O_NONBLOCK));
    if (file.get() < 0) {
      const int failure = errno;
      set_native_error(native_error, failure);
      return result_from_errno(failure);
    }

    struct stat metadata {};
    if (fstat(file.get(), &metadata) != 0) {
      const int failure = errno;
      set_native_error(native_error, failure);
      return result_from_errno(failure);
    }
    if (!S_ISREG(metadata.st_mode)) return PLAINROOT_CORE_STREAM_NOT_SUPPORTED;

    auto reader = std::make_unique<plainroot_core_stream_reader>();
    reader->kind = plainroot_core_stream_reader::Kind::File;
    reader->file_descriptor = file.release();
    reader->seekable = true;
    *output = reader.release();
    return PLAINROOT_CORE_STREAM_OK;
  } catch (...) {
    return exception_result();
  }
}

extern "C" plainroot_core_stream_result_v1
plainroot_core_stream_reader_open_memory_v1(
    const void* data, size_t size, plainroot_core_stream_reader** output) {
  if (output != nullptr) *output = nullptr;
  if (output == nullptr || (data == nullptr && size != 0))
    return PLAINROOT_CORE_STREAM_INVALID_ARGUMENT;

  try {
    auto reader = std::make_unique<plainroot_core_stream_reader>();
    reader->kind = plainroot_core_stream_reader::Kind::Memory;
    reader->memory = static_cast<const unsigned char*>(data);
    reader->memory_size = size;
    reader->seekable = true;
    *output = reader.release();
    return PLAINROOT_CORE_STREAM_OK;
  } catch (...) {
    return exception_result();
  }
}

extern "C" plainroot_core_stream_result_v1
plainroot_core_stream_reader_read_v1(
    plainroot_core_stream_reader* reader, void* destination, size_t capacity,
    size_t* bytes_read, int32_t* native_error) {
  if (native_error != nullptr) *native_error = 0;
  if (bytes_read != nullptr) *bytes_read = 0;
  if (reader == nullptr || destination == nullptr || capacity == 0 ||
      bytes_read == nullptr)
    return PLAINROOT_CORE_STREAM_INVALID_ARGUMENT;

  if (reader->kind == plainroot_core_stream_reader::Kind::Memory) {
    if (reader->memory_position >= reader->memory_size)
      return PLAINROOT_CORE_STREAM_END_OF_STREAM;
    const size_t remaining = reader->memory_size - reader->memory_position;
    const size_t count = std::min(capacity, remaining);
    std::memcpy(destination, reader->memory + reader->memory_position, count);
    reader->memory_position += count;
    *bytes_read = count;
    return PLAINROOT_CORE_STREAM_OK;
  }

  const size_t request_size = std::min(
      capacity, static_cast<size_t>(std::numeric_limits<ssize_t>::max()));
  ssize_t count;
  do {
    count = read(reader->file_descriptor, destination, request_size);
  } while (count < 0 && errno == EINTR);
  if (count == 0) return PLAINROOT_CORE_STREAM_END_OF_STREAM;
  if (count < 0) {
    const int failure = errno;
    if (failure == EAGAIN || failure == EWOULDBLOCK)
      return PLAINROOT_CORE_STREAM_WOULD_BLOCK;
    set_native_error(native_error, failure);
    return result_from_errno(failure);
  }
  *bytes_read = static_cast<size_t>(count);
  return PLAINROOT_CORE_STREAM_OK;
}

extern "C" plainroot_core_stream_result_v1
plainroot_core_stream_reader_get_info_v1(
    const plainroot_core_stream_reader* reader,
    plainroot_core_stream_info_v1* output, int32_t* native_error) {
  if (native_error != nullptr) *native_error = 0;
  if (reader == nullptr || output == nullptr ||
      output->struct_size < sizeof(*output))
    return PLAINROOT_CORE_STREAM_INVALID_ARGUMENT;

  uint64_t size_bytes = 0;
  if (reader->kind == plainroot_core_stream_reader::Kind::Memory) {
    size_bytes = static_cast<uint64_t>(reader->memory_size);
  } else {
    struct stat metadata {};
    if (fstat(reader->file_descriptor, &metadata) != 0) {
      const int failure = errno;
      set_native_error(native_error, failure);
      return result_from_errno(failure);
    }
    if (metadata.st_size < 0) return PLAINROOT_CORE_STREAM_IO_ERROR;
    size_bytes = static_cast<uint64_t>(metadata.st_size);
  }

  output->capabilities = PLAINROOT_CORE_STREAM_CAPABILITY_SIZE_KNOWN;
  if (reader->seekable)
    output->capabilities |= PLAINROOT_CORE_STREAM_CAPABILITY_SEEKABLE;
  output->size_bytes = size_bytes;
  return PLAINROOT_CORE_STREAM_OK;
}

extern "C" plainroot_core_stream_result_v1
plainroot_core_stream_reader_get_file_version_v1(
    const plainroot_core_stream_reader* reader,
    plainroot_core_stream_file_version_v1* output, int32_t* native_error) {
  if (native_error != nullptr) *native_error = 0;
  if (reader == nullptr || output == nullptr ||
      output->struct_size < sizeof(*output))
    return PLAINROOT_CORE_STREAM_INVALID_ARGUMENT;
  if (reader->kind != plainroot_core_stream_reader::Kind::File)
    return PLAINROOT_CORE_STREAM_NOT_SUPPORTED;

  struct stat metadata {};
  if (fstat(reader->file_descriptor, &metadata) != 0) {
    const int failure = errno;
    set_native_error(native_error, failure);
    return result_from_errno(failure);
  }
  if (metadata.st_size < 0)
    return PLAINROOT_CORE_STREAM_IO_ERROR;

  output->struct_size = sizeof(*output);
  output->device = static_cast<uint64_t>(metadata.st_dev);
  output->file_id = static_cast<uint64_t>(metadata.st_ino);
  output->size_bytes = static_cast<uint64_t>(metadata.st_size);
  output->modified_unix_seconds = metadata.st_mtim.tv_sec;
  output->modified_nanoseconds =
      static_cast<uint32_t>(metadata.st_mtim.tv_nsec);
  output->changed_unix_seconds = metadata.st_ctim.tv_sec;
  output->changed_nanoseconds =
      static_cast<uint32_t>(metadata.st_ctim.tv_nsec);
  return PLAINROOT_CORE_STREAM_OK;
}

extern "C" plainroot_core_stream_result_v1
plainroot_core_stream_reader_tell_v1(
    const plainroot_core_stream_reader* reader, uint64_t* position,
    int32_t* native_error) {
  if (native_error != nullptr) *native_error = 0;
  if (reader == nullptr || position == nullptr)
    return PLAINROOT_CORE_STREAM_INVALID_ARGUMENT;
  if (!reader->seekable) return PLAINROOT_CORE_STREAM_NOT_SUPPORTED;

  if (reader->kind == plainroot_core_stream_reader::Kind::Memory) {
    *position = static_cast<uint64_t>(reader->memory_position);
    return PLAINROOT_CORE_STREAM_OK;
  }

  const off_t current = lseek(reader->file_descriptor, 0, SEEK_CUR);
  if (current < 0) {
    const int failure = errno;
    set_native_error(native_error, failure);
    return result_from_errno(failure);
  }
  *position = static_cast<uint64_t>(current);
  return PLAINROOT_CORE_STREAM_OK;
}

extern "C" plainroot_core_stream_result_v1
plainroot_core_stream_reader_seek_v1(
    plainroot_core_stream_reader* reader, int64_t offset,
    plainroot_core_stream_seek_origin_v1 origin, uint64_t* position,
    int32_t* native_error) {
  if (native_error != nullptr) *native_error = 0;
  if (reader == nullptr || position == nullptr ||
      (origin != PLAINROOT_CORE_STREAM_SEEK_BEGIN &&
       origin != PLAINROOT_CORE_STREAM_SEEK_CURRENT &&
       origin != PLAINROOT_CORE_STREAM_SEEK_END))
    return PLAINROOT_CORE_STREAM_INVALID_ARGUMENT;
  if (!reader->seekable) return PLAINROOT_CORE_STREAM_NOT_SUPPORTED;

  if (reader->kind == plainroot_core_stream_reader::Kind::Memory) {
    uint64_t base = 0;
    if (origin == PLAINROOT_CORE_STREAM_SEEK_CURRENT)
      base = static_cast<uint64_t>(reader->memory_position);
    else if (origin == PLAINROOT_CORE_STREAM_SEEK_END)
      base = static_cast<uint64_t>(reader->memory_size);
    uint64_t target = 0;
    const ReaderResult result = compute_memory_position(base, offset, target);
    if (result != PLAINROOT_CORE_STREAM_OK) return result;
    reader->memory_position = static_cast<size_t>(target);
    *position = target;
    return PLAINROOT_CORE_STREAM_OK;
  }

  int whence = SEEK_SET;
  if (origin == PLAINROOT_CORE_STREAM_SEEK_CURRENT) whence = SEEK_CUR;
  if (origin == PLAINROOT_CORE_STREAM_SEEK_END) whence = SEEK_END;
  if (offset < std::numeric_limits<off_t>::min() ||
      offset > std::numeric_limits<off_t>::max())
    return PLAINROOT_CORE_STREAM_TOO_LARGE;
  const off_t result = lseek(reader->file_descriptor,
                             static_cast<off_t>(offset), whence);
  if (result < 0) {
    const int failure = errno;
    set_native_error(native_error, failure);
    return result_from_errno(failure);
  }
  *position = static_cast<uint64_t>(result);
  return PLAINROOT_CORE_STREAM_OK;
}

extern "C" void plainroot_core_stream_reader_release_v1(
    plainroot_core_stream_reader* reader) {
  delete reader;
}
