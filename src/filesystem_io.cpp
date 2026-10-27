#include "filesystem_internal.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <limits>
#include <memory>
#include <new>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include <fcntl.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <unistd.h>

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
    bool require_utf8, const OperationControl* control) {
  plainroot::core::filesystem::detail::clear_error_output(error);
  if (output != nullptr) *output = nullptr;
  if (output == nullptr || !valid_path(path) || options == nullptr ||
      !valid_size(options->struct_size, sizeof(*options)) || options->flags != 0 ||
      !valid_error_output(error))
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
    FileDescriptor file(open(native_path.c_str(), O_RDONLY | O_CLOEXEC |
                                                    O_NONBLOCK));
    if (file.get() < 0) {
      const int failure = errno;
      set_error(error, failure);
      return result_from_errno(failure);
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
    *output = buffer.release();
    return PLAINROOT_CORE_FS_OK;
  } catch (...) {
    return exception_result();
  }
}

bool valid_options(const plainroot_core_fs_write_options_v1* options) {
  constexpr uint32_t known_flags =
      PLAINROOT_CORE_FS_WRITE_CREATE_PARENTS |
      PLAINROOT_CORE_FS_WRITE_PRESERVE_PERMISSIONS |
      PLAINROOT_CORE_FS_WRITE_DURABLE |
      PLAINROOT_CORE_FS_WRITE_REPLACE_SYMLINK;
  return options != nullptr && valid_size(options->struct_size, sizeof(*options)) &&
         (options->flags & ~known_flags) == 0 &&
         (options->file_mode & ~0777u) == 0;
}

bool fill_random(void* output, size_t size) {
  auto* bytes = static_cast<unsigned char*>(output);
  size_t offset = 0;
  while (offset < size) {
    const ssize_t count = getrandom(bytes + offset, size - offset, 0);
    if (count < 0 && errno == EINTR) continue;
    if (count == 0) errno = EIO;
    if (count <= 0) return false;
    offset += static_cast<size_t>(count);
  }
  return true;
}

bool make_temporary_name(std::string& output) {
  std::array<unsigned char, 16> random_bytes{};
  if (!fill_random(random_bytes.data(), random_bytes.size())) return false;
  constexpr char hex[] = "0123456789abcdef";
  output = ".plainroot-tmp-";
  output.reserve(14 + random_bytes.size() * 2);
  for (const unsigned char byte : random_bytes) {
    output.push_back(hex[byte >> 4]);
    output.push_back(hex[byte & 0x0f]);
  }
  return true;
}

plainroot_core_fs_result_v1 write_file(
    const plainroot_core_fs_path_v1* path, const void* data, size_t size,
    const plainroot_core_fs_write_options_v1* options,
    plainroot_core_fs_error_v1* error, bool require_utf8,
    const OperationControl* control) {
  plainroot::core::filesystem::detail::clear_error_output(error);
  if (!valid_path(path) || (data == nullptr && size != 0) ||
      !valid_options(options) || !valid_error_output(error))
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  if (operation_cancelled(control)) return PLAINROOT_CORE_FS_CANCELLED;
  const auto* bytes = static_cast<const uint8_t*>(data);
  if (require_utf8 && !valid_utf8(bytes, size))
    return PLAINROOT_CORE_FS_INVALID_UTF8;

  try {
    const std::filesystem::path target(
        std::string(path->data, path->size));
    const std::string basename = target.filename().native();
    if (basename.empty() || basename == "." || basename == "..")
      return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
    std::filesystem::path parent = target.parent_path();
    if (parent.empty()) parent = ".";

    if ((options->flags & PLAINROOT_CORE_FS_WRITE_CREATE_PARENTS) != 0) {
      std::error_code filesystem_error;
      std::filesystem::create_directories(parent, filesystem_error);
      if (filesystem_error) {
        set_error(error, filesystem_error.value());
        return result_from_errno(filesystem_error.value());
      }
    }

    FileDescriptor directory(open(parent.c_str(), O_RDONLY | O_CLOEXEC |
                                                       O_DIRECTORY));
    if (directory.get() < 0) {
      const int failure = errno;
      set_error(error, failure);
      return result_from_errno(failure);
    }

    struct stat existing {};
    bool exists = false;
    if (fstatat(directory.get(), basename.c_str(), &existing,
                AT_SYMLINK_NOFOLLOW) == 0) {
      exists = true;
      if (S_ISLNK(existing.st_mode) &&
          (options->flags & PLAINROOT_CORE_FS_WRITE_REPLACE_SYMLINK) == 0)
        return PLAINROOT_CORE_FS_SYMLINK_REJECTED;
      if (S_ISDIR(existing.st_mode)) return PLAINROOT_CORE_FS_IS_DIRECTORY;
      if (!S_ISREG(existing.st_mode) && !S_ISLNK(existing.st_mode))
        return PLAINROOT_CORE_FS_NOT_SUPPORTED;
    } else if (errno != ENOENT) {
      const int failure = errno;
      set_error(error, failure);
      return result_from_errno(failure);
    }

    const bool preserve_permissions =
        exists && S_ISREG(existing.st_mode) &&
        (options->flags & PLAINROOT_CORE_FS_WRITE_PRESERVE_PERMISSIONS) != 0;
    const mode_t requested_mode = options->file_mode == 0
                                      ? static_cast<mode_t>(0600)
                                      : static_cast<mode_t>(options->file_mode);
    std::string temporary;
    FileDescriptor temporary_file;
    for (unsigned attempt = 0; attempt != 16; ++attempt) {
      if (!make_temporary_name(temporary)) {
        const int failure = errno == 0 ? EIO : errno;
        set_error(error, failure);
        return result_from_errno(failure);
      }
      const int opened = openat(directory.get(), temporary.c_str(),
                                O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC |
                                    O_NOFOLLOW,
                                0600);
      if (opened >= 0) {
        temporary_file.reset(opened);
        break;
      }
      if (errno != EEXIST) {
        const int failure = errno;
        set_error(error, failure);
        return result_from_errno(failure);
      }
    }
    if (temporary_file.get() < 0) {
      set_error(error, EEXIST);
      return PLAINROOT_CORE_FS_ALREADY_EXISTS;
    }

    const auto* test_syscalls =
        control == nullptr ? nullptr : control->test_write_syscalls;
    auto remove_temporary = [&] {
      if (test_syscalls != nullptr && test_syscalls->unlinkat != nullptr) {
        test_syscalls->unlinkat(test_syscalls->user_data, directory.get(),
                               temporary.c_str(), 0);
      } else {
        unlinkat(directory.get(), temporary.c_str(), 0);
      }
    };
    size_t offset = 0;
    while (offset < size) {
      if (operation_cancelled(control)) {
        remove_temporary();
        return PLAINROOT_CORE_FS_CANCELLED;
      }
      const size_t remaining = size - offset;
      const size_t chunk_size = std::min(
          remaining, static_cast<size_t>(std::numeric_limits<ssize_t>::max()));
      const ssize_t count =
          test_syscalls != nullptr && test_syscalls->write != nullptr
              ? test_syscalls->write(test_syscalls->user_data,
                                     temporary_file.get(), bytes + offset,
                                     chunk_size)
              : write(temporary_file.get(), bytes + offset, chunk_size);
      if (count < 0 && errno == EINTR) continue;
      if (count <= 0) {
        const int failure = count == 0 ? EIO : errno;
        set_error(error, failure);
        remove_temporary();
        return result_from_errno(failure);
      }
      offset += static_cast<size_t>(count);
    }

    const mode_t final_mode = preserve_permissions
                                  ? static_cast<mode_t>(existing.st_mode & 0777)
                                  : requested_mode;
    if (fchmod(temporary_file.get(), final_mode) != 0) {
      const int failure = errno;
      set_error(error, failure);
      remove_temporary();
      return result_from_errno(failure);
    }

    const auto sync_fd = [&](int fd) {
      return test_syscalls != nullptr && test_syscalls->fsync != nullptr
                 ? test_syscalls->fsync(test_syscalls->user_data, fd)
                 : fsync(fd);
    };
    if ((options->flags & PLAINROOT_CORE_FS_WRITE_DURABLE) != 0 &&
        sync_fd(temporary_file.get()) != 0) {
      const int failure = errno;
      set_error(error, failure);
      remove_temporary();
      return result_from_errno(failure);
    }
    const int closed_file = temporary_file.release();
    if (close(closed_file) != 0) {
      const int failure = errno;
      set_error(error, failure);
      remove_temporary();
      return result_from_errno(failure);
    }

    if (control != nullptr && control->test_commit_checkpoint != nullptr)
      control->test_commit_checkpoint(
          control->test_checkpoint_user_data,
          plainroot::core::filesystem::detail::TestCommitCheckpoint::
              BeforeBeginCommit);
    if (control != nullptr && control->begin_commit != nullptr &&
        !control->begin_commit(control->user_data)) {
      remove_temporary();
      return PLAINROOT_CORE_FS_CANCELLED;
    }
    if (control != nullptr && control->test_commit_checkpoint != nullptr)
      control->test_commit_checkpoint(
          control->test_checkpoint_user_data,
          plainroot::core::filesystem::detail::TestCommitCheckpoint::
              EnteredCommit);
    if (renameat(directory.get(), temporary.c_str(), directory.get(),
                 basename.c_str()) != 0) {
      const int failure = errno;
      set_error(error, failure);
      remove_temporary();
      return result_from_errno(failure);
    }

    if ((options->flags & PLAINROOT_CORE_FS_WRITE_DURABLE) != 0 &&
        sync_fd(directory.get()) != 0) {
      const int failure = errno;
      set_error(error, failure);
      return PLAINROOT_CORE_FS_COMMITTED_NOT_DURABLE;
    }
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
  return write_file(path, data, size, options, error, require_utf8, control);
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
  return write_file(path, data, size, options, error, false, nullptr);
}

extern "C" plainroot_core_fs_result_v1 plainroot_core_fs_write_utf8_v1(
    const plainroot_core_fs_path_v1* path, const char* text, size_t size,
    const plainroot_core_fs_write_options_v1* options,
    plainroot_core_fs_error_v1* error) {
  return write_file(path, text, size, options, error, true, nullptr);
}
