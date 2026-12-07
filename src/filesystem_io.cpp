#include "filesystem_internal.hpp"

#include <array>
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
#include <sys/syscall.h>
#include <unistd.h>

#if __has_include(<linux/openat2.h>)
#include <linux/openat2.h>
#if defined(SYS_openat2)
#define PLAINROOT_CORE_HAVE_OPENAT2 1
#endif
#endif

struct plainroot_core_fs_root {
  int fd;
};

namespace {

using plainroot::core::filesystem::detail::result_from_errno;
using plainroot::core::filesystem::detail::set_error;
using plainroot::core::filesystem::detail::valid_error_output;
using plainroot::core::filesystem::detail::valid_path;
using plainroot::core::filesystem::detail::valid_size;
using plainroot::core::filesystem::detail::valid_utf8;
using plainroot::core::filesystem::detail::OperationControl;
using plainroot::core::filesystem::detail::operation_cancelled;

class FileDescriptor {
 public:
  explicit FileDescriptor(int value = -1) : value_(value) {}
  ~FileDescriptor() { reset(); }
  FileDescriptor(const FileDescriptor&) = delete;
  FileDescriptor& operator=(const FileDescriptor&) = delete;

  int get() const { return value_; }
  int release() { return std::exchange(value_, -1); }
  void reset(int value = -1) {
    if (value_ >= 0) close(value_);
    value_ = value;
  }

 private:
  int value_;
};

int open_beneath(int directory, const char* relative, int flags) {
#if defined(PLAINROOT_CORE_HAVE_OPENAT2)
  const struct open_how policy{
      .flags = static_cast<uint64_t>(flags),
      .mode = 0,
      .resolve = RESOLVE_BENEATH | RESOLVE_NO_MAGICLINKS,
  };
  // The kernel can return EAGAIN when a directory changes during resolution.
  for (unsigned attempt = 0; attempt != 4; ++attempt) {
    const long result = syscall(SYS_openat2, directory, relative, &policy, sizeof(policy));
    if (result >= 0 || errno != EAGAIN) return static_cast<int>(result);
  }
  return -1;
#else
  (void)directory;
  (void)relative;
  (void)flags;
  errno = ENOSYS;
  return -1;
#endif
}

plainroot_core_fs_result_v1 confined_open_error(int error) {
  switch (error) {
    case ENOSYS:
    case EINVAL: return PLAINROOT_CORE_FS_NOT_SUPPORTED;
    case EXDEV: return PLAINROOT_CORE_FS_PERMISSION_DENIED;
    case ELOOP: return PLAINROOT_CORE_FS_SYMLINK_REJECTED;
    case EAGAIN: return PLAINROOT_CORE_FS_BUSY;
    default: return result_from_errno(error);
  }
}

plainroot_core_fs_result_v1 exception_result() {
  try {
    throw;
  } catch (const std::bad_alloc&) {
    return PLAINROOT_CORE_FS_OUT_OF_MEMORY;
  } catch (...) {
    return PLAINROOT_CORE_FS_IO_ERROR;
  }
}

plainroot_core_fs_result_v1 read_file(
    const plainroot_core_fs_path_v1* path,
    const plainroot_core_fs_read_options_v1* options,
    plainroot_core_fs_buffer** output, plainroot_core_fs_error_v1* error,
    bool require_utf8, const OperationControl* control,
    const plainroot_core_fs_root* root = nullptr,
    plainroot_core_fs_file_identity_v1* identity = nullptr) {
  plainroot::core::filesystem::detail::clear_error_output(error);
  if (output != nullptr) *output = nullptr;
  if (output == nullptr || !valid_path(path) || options == nullptr ||
      !valid_size(options->struct_size, sizeof(*options)) || options->flags != 0 ||
      !valid_error_output(error) ||
      (root != nullptr && path->data[0] == '/') ||
      (identity != nullptr && !valid_size(identity->struct_size, sizeof(*identity))))
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  if (operation_cancelled(control)) return PLAINROOT_CORE_FS_CANCELLED;

  const uint64_t maximum_bytes =
      options->maximum_bytes == 0
          ? static_cast<uint64_t>(PLAINROOT_CORE_FS_DEFAULT_MAX_READ_BYTES)
          : options->maximum_bytes;
  if (maximum_bytes > std::numeric_limits<size_t>::max())
    return PLAINROOT_CORE_FS_TOO_LARGE;

  try {
    const std::string native_path(path->data, path->size);
    constexpr int read_flags = O_RDONLY | O_CLOEXEC | O_NONBLOCK;
    FileDescriptor file(root == nullptr ? open(native_path.c_str(), read_flags)
                                        : open_beneath(root->fd, native_path.c_str(), read_flags));
    if (file.get() < 0) {
      const int failure = errno;
      set_error(error, failure);
      return root == nullptr ? result_from_errno(failure) : confined_open_error(failure);
    }

    struct stat metadata {};
    if (fstat(file.get(), &metadata) != 0) {
      const int failure = errno;
      set_error(error, failure);
      return result_from_errno(failure);
    }
    if (S_ISDIR(metadata.st_mode)) return PLAINROOT_CORE_FS_IS_DIRECTORY;
    if (!S_ISREG(metadata.st_mode)) return PLAINROOT_CORE_FS_NOT_SUPPORTED;
    if (metadata.st_size < 0 ||
        static_cast<uint64_t>(metadata.st_size) > maximum_bytes)
      return PLAINROOT_CORE_FS_TOO_LARGE;

    auto buffer = std::make_unique<plainroot_core_fs_buffer>();
    const auto initial_size = static_cast<size_t>(metadata.st_size);
    if (initial_size > buffer->storage.max_size() - 1)
      return PLAINROOT_CORE_FS_TOO_LARGE;
    buffer->storage.reserve(initial_size + 1);
    std::array<uint8_t, 16384> chunk{};
    for (;;) {
      if (operation_cancelled(control)) return PLAINROOT_CORE_FS_CANCELLED;
      const ssize_t count = read(file.get(), chunk.data(), chunk.size());
      if (count == 0) break;
      if (count < 0) {
        if (errno == EINTR) continue;
        const int failure = errno;
        set_error(error, failure);
        return result_from_errno(failure);
      }
      const size_t bytes = static_cast<size_t>(count);
      if (buffer->storage.size() > maximum_bytes ||
          bytes > maximum_bytes - buffer->storage.size() ||
          bytes > buffer->storage.max_size() - buffer->storage.size() - 1)
        return PLAINROOT_CORE_FS_TOO_LARGE;
      buffer->storage.insert(buffer->storage.end(), chunk.begin(),
                             chunk.begin() + count);
    }

    if (require_utf8 && !valid_utf8(buffer->storage.data(),
                                    buffer->storage.size()))
      return PLAINROOT_CORE_FS_INVALID_UTF8;
    buffer->size = buffer->storage.size();
    buffer->storage.push_back(0);
    if (identity != nullptr) {
      identity->device = static_cast<uint64_t>(metadata.st_dev);
      identity->file_id = static_cast<uint64_t>(metadata.st_ino);
    }
    *output = buffer.release();
    return PLAINROOT_CORE_FS_OK;
  } catch (...) {
    return exception_result();
  }
}

}  // namespace

namespace plainroot::core::filesystem::detail {

plainroot_core_fs_result_v1 read_file_controlled(
    const plainroot_core_fs_path_v1* path,
    const plainroot_core_fs_read_options_v1* options,
    plainroot_core_fs_buffer** output, plainroot_core_fs_error_v1* error,
    bool require_utf8, const OperationControl* control) {
  return read_file(path, options, output, error, require_utf8, control);
}

plainroot_core_fs_result_v1 write_file_controlled(
    const plainroot_core_fs_path_v1* path, const void* data, size_t size,
    const plainroot_core_fs_write_options_v1* options,
    plainroot_core_fs_error_v1* error, bool require_utf8,
    const OperationControl* control) {
  return write_file_transaction_controlled(path, data, size, options, error,
                                           require_utf8, control);
}

}  // namespace plainroot::core::filesystem::detail

namespace plainroot::core::filesystem::detail {

bool valid_utf8(const uint8_t* data, size_t size) {
  if (data == nullptr && size != 0) return false;
  size_t index = 0;
  while (index < size) {
    const uint8_t first = data[index++];
    if (first <= 0x7f) continue;

    uint32_t code_point = 0;
    size_t continuation_count = 0;
    uint32_t minimum = 0;
    if (first >= 0xc2 && first <= 0xdf) {
      code_point = first & 0x1f;
      continuation_count = 1;
      minimum = 0x80;
    } else if (first >= 0xe0 && first <= 0xef) {
      code_point = first & 0x0f;
      continuation_count = 2;
      minimum = 0x800;
    } else if (first >= 0xf0 && first <= 0xf4) {
      code_point = first & 0x07;
      continuation_count = 3;
      minimum = 0x10000;
    } else {
      return false;
    }

    if (continuation_count > size - index) return false;
    for (size_t count = 0; count < continuation_count; ++count) {
      const uint8_t next = data[index++];
      if ((next & 0xc0) != 0x80) return false;
      code_point = (code_point << 6) | (next & 0x3f);
    }
    if (code_point < minimum || code_point > 0x10ffff ||
        (code_point >= 0xd800 && code_point <= 0xdfff))
      return false;
  }
  return true;
}

}  // namespace plainroot::core::filesystem::detail

extern "C" plainroot_core_fs_result_v1 plainroot_core_fs_read_bytes_v1(
    const plainroot_core_fs_path_v1* path,
    const plainroot_core_fs_read_options_v1* options,
    plainroot_core_fs_buffer** output, plainroot_core_fs_error_v1* error) {
  return read_file(path, options, output, error, false, nullptr);
}

extern "C" plainroot_core_fs_result_v1 plainroot_core_fs_read_utf8_v1(
    const plainroot_core_fs_path_v1* path,
    const plainroot_core_fs_read_options_v1* options,
    plainroot_core_fs_buffer** output, plainroot_core_fs_error_v1* error) {
  return read_file(path, options, output, error, true, nullptr);
}

extern "C" plainroot_core_fs_result_v1 plainroot_core_fs_root_open_v1(
    const plainroot_core_fs_path_v1* directory, plainroot_core_fs_root** output,
    plainroot_core_fs_error_v1* error) {
  plainroot::core::filesystem::detail::clear_error_output(error);
  if (output != nullptr) *output = nullptr;
  if (output == nullptr || !valid_path(directory) || !valid_error_output(error))
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  try {
    const std::string path(directory->data, directory->size);
    FileDescriptor root(open(path.c_str(), O_PATH | O_DIRECTORY | O_CLOEXEC));
    if (root.get() < 0) {
      const int failure = errno;
      set_error(error, failure);
      return result_from_errno(failure);
    }
    FileDescriptor probe(open_beneath(root.get(), ".", O_PATH | O_DIRECTORY | O_CLOEXEC));
    if (probe.get() < 0) {
      const int failure = errno;
      set_error(error, failure);
      return confined_open_error(failure);
    }
    auto grant = std::make_unique<plainroot_core_fs_root>();
    grant->fd = root.release();
    *output = grant.release();
    return PLAINROOT_CORE_FS_OK;
  } catch (...) {
    return exception_result();
  }
}

extern "C" void plainroot_core_fs_root_release_v1(plainroot_core_fs_root* root) {
  if (root == nullptr) return;
  close(root->fd);
  delete root;
}

extern "C" plainroot_core_fs_result_v1 plainroot_core_fs_root_read_bytes_v1(
    const plainroot_core_fs_root* root, const plainroot_core_fs_path_v1* path,
    const plainroot_core_fs_read_options_v1* options,
    plainroot_core_fs_buffer** output, plainroot_core_fs_file_identity_v1* identity,
    plainroot_core_fs_error_v1* error) {
  if (root == nullptr) {
    if (output != nullptr) *output = nullptr;
    plainroot::core::filesystem::detail::clear_error_output(error);
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  }
  return read_file(path, options, output, error, false, nullptr, root, identity);
}

extern "C" const uint8_t* plainroot_core_fs_buffer_data_v1(
    const plainroot_core_fs_buffer* buffer) {
  return buffer == nullptr || buffer->storage.empty()
             ? nullptr
             : buffer->storage.data();
}

extern "C" size_t plainroot_core_fs_buffer_size_v1(
    const plainroot_core_fs_buffer* buffer) {
  return buffer == nullptr ? 0 : buffer->size;
}

extern "C" void plainroot_core_fs_buffer_release_v1(
    plainroot_core_fs_buffer* buffer) {
  delete buffer;
}

extern "C" plainroot_core_fs_result_v1 plainroot_core_fs_write_bytes_v1(
    const plainroot_core_fs_path_v1* path, const void* data, size_t size,
    const plainroot_core_fs_write_options_v1* options,
    plainroot_core_fs_error_v1* error) {
  return plainroot::core::filesystem::detail::write_file_controlled(
      path, data, size, options, error, false, nullptr);
}

extern "C" plainroot_core_fs_result_v1 plainroot_core_fs_write_utf8_v1(
    const plainroot_core_fs_path_v1* path, const char* text, size_t size,
    const plainroot_core_fs_write_options_v1* options,
    plainroot_core_fs_error_v1* error) {
  return plainroot::core::filesystem::detail::write_file_controlled(
      path, text, size, options, error, true, nullptr);
}
