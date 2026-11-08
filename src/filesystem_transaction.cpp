#include "filesystem_internal.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <filesystem>
#include <limits>
#include <memory>
#include <new>
#include <string>
#include <utility>

#include <fcntl.h>
#include <linux/fs.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace {

using namespace plainroot::core::filesystem::detail;

class FileDescriptor {
 public:
  explicit FileDescriptor(int value = -1) : value_(value) {}
  ~FileDescriptor() { reset(); }
  FileDescriptor(const FileDescriptor &) = delete;
  FileDescriptor &operator=(const FileDescriptor &) = delete;

  int get() const { return value_; }
  int release() { return std::exchange(value_, -1); }
  void reset(int value = -1) {
    if (value_ >= 0) close(value_);
    value_ = value;
  }

 private:
  int value_;
};

bool valid_options(const plainroot_core_fs_write_options_v1 *options) {
  constexpr uint32_t known_flags =
      PLAINROOT_CORE_FS_WRITE_CREATE_PARENTS |
      PLAINROOT_CORE_FS_WRITE_PRESERVE_PERMISSIONS |
      PLAINROOT_CORE_FS_WRITE_DURABLE |
      PLAINROOT_CORE_FS_WRITE_REPLACE_SYMLINK |
      PLAINROOT_CORE_FS_WRITE_NO_REPLACE;
  return options != nullptr && valid_size(options->struct_size, sizeof(*options)) &&
         (options->flags & ~known_flags) == 0 &&
         (options->file_mode & ~0777u) == 0;
}

bool fill_random(void *output, size_t size) {
  auto *bytes = static_cast<unsigned char *>(output);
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

bool make_temporary_name(std::string &output) {
  std::array<unsigned char, 16> random_bytes{};
  if (!fill_random(random_bytes.data(), random_bytes.size())) return false;
  constexpr char hex[] = "0123456789abcdef";
  output = ".plainroot-tmp-";
  output.reserve(output.size() + random_bytes.size() * 2);
  for (const unsigned char byte : random_bytes) {
    output.push_back(hex[byte >> 4]);
    output.push_back(hex[byte & 0x0f]);
  }
  return true;
}

plainroot_core_fs_result_v1 exception_result() {
  try {
    throw;
  } catch (const std::bad_alloc &) {
    return PLAINROOT_CORE_FS_OUT_OF_MEMORY;
  } catch (...) {
    return PLAINROOT_CORE_FS_IO_ERROR;
  }
}

class AtomicFileTransaction {
 public:
  ~AtomicFileTransaction() { cleanup(); }

  plainroot_core_fs_result_v1 begin(
      const plainroot_core_fs_path_v1 *path,
      const plainroot_core_fs_write_options_v1 *options,
      plainroot_core_fs_error_v1 *error) {
    try {
      const std::filesystem::path target(std::string(path->data, path->size));
      basename_ = target.filename().native();
      if (basename_.empty() || basename_ == "." || basename_ == "..")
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

      directory_.reset(open(parent.c_str(), O_RDONLY | O_CLOEXEC | O_DIRECTORY));
      if (directory_.get() < 0) return fail_errno(error, errno);

      struct stat existing {};
      bool exists = false;
      if (fstatat(directory_.get(), basename_.c_str(), &existing,
                  AT_SYMLINK_NOFOLLOW) == 0) {
        exists = true;
        if (S_ISLNK(existing.st_mode) &&
            (options->flags & PLAINROOT_CORE_FS_WRITE_REPLACE_SYMLINK) == 0)
          return PLAINROOT_CORE_FS_SYMLINK_REJECTED;
        if (S_ISDIR(existing.st_mode)) return PLAINROOT_CORE_FS_IS_DIRECTORY;
        if (!S_ISREG(existing.st_mode) && !S_ISLNK(existing.st_mode))
          return PLAINROOT_CORE_FS_NOT_SUPPORTED;
        if ((options->flags & PLAINROOT_CORE_FS_WRITE_NO_REPLACE) != 0)
          return PLAINROOT_CORE_FS_ALREADY_EXISTS;
      } else if (errno != ENOENT) {
        return fail_errno(error, errno);
      }

      preserve_permissions_ =
          exists && S_ISREG(existing.st_mode) &&
          (options->flags & PLAINROOT_CORE_FS_WRITE_PRESERVE_PERMISSIONS) != 0;
      existing_mode_ = static_cast<mode_t>(existing.st_mode & 0777);
      final_mode_ = options->file_mode == 0
                        ? static_cast<mode_t>(0600)
                        : static_cast<mode_t>(options->file_mode);
      durable_ = (options->flags & PLAINROOT_CORE_FS_WRITE_DURABLE) != 0;
      no_replace_ =
          (options->flags & PLAINROOT_CORE_FS_WRITE_NO_REPLACE) != 0;
      for (unsigned attempt = 0; attempt != 16; ++attempt) {
        if (!make_temporary_name(temporary_))
          return fail_errno(error, errno == 0 ? EIO : errno);
        const int opened = openat(directory_.get(), temporary_.c_str(),
                                  O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC |
                                      O_NOFOLLOW,
                                  0600);
        if (opened >= 0) {
          temporary_file_.reset(opened);
          temporary_exists_ = true;
          state_ = State::Writing;
          return PLAINROOT_CORE_FS_OK;
        }
        if (errno != EEXIST) return fail_errno(error, errno);
      }
      return fail_errno(error, EEXIST);
    } catch (...) {
      return exception_result();
    }
  }

  plainroot_core_fs_result_v1 append(const void *data, size_t size,
                                     size_t *written,
                                     plainroot_core_fs_error_v1 *error,
                                     const OperationControl *control) {
    if (written != nullptr) *written = 0;
    if (state_ != State::Writing) return PLAINROOT_CORE_FS_ALREADY_CONSUMED;
    if (data == nullptr && size != 0) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
    if (size > std::numeric_limits<uint64_t>::max() - size_bytes_) {
      state_ = State::Failed;
      cleanup();
      return PLAINROOT_CORE_FS_TOO_LARGE;
    }

    const auto *bytes = static_cast<const uint8_t *>(data);
    const auto *hooks = control == nullptr ? nullptr : control->test_write_syscalls;
    size_t offset = 0;
    while (offset < size) {
      if (operation_cancelled(control)) {
        state_ = State::Failed;
        cleanup();
        if (written != nullptr) *written = offset;
        return PLAINROOT_CORE_FS_CANCELLED;
      }
      const size_t remaining = size - offset;
      const size_t chunk_size = std::min(
          remaining, static_cast<size_t>(std::numeric_limits<ssize_t>::max()));
      const ssize_t count =
          hooks != nullptr && hooks->write != nullptr
              ? hooks->write(hooks->user_data, temporary_file_.get(),
                             bytes + offset, chunk_size)
              : write(temporary_file_.get(), bytes + offset, chunk_size);
      if (count < 0 && errno == EINTR) continue;
      if (count <= 0) {
        const int failure = count == 0 ? EIO : errno;
        set_error(error, failure);
        state_ = State::Failed;
        cleanup();
        if (written != nullptr) *written = offset;
        return result_from_errno(failure);
      }
      offset += static_cast<size_t>(count);
    }
    size_bytes_ += offset;
    if (written != nullptr) *written = offset;
    return PLAINROOT_CORE_FS_OK;
  }

  plainroot_core_fs_result_v1 commit(plainroot_core_fs_error_v1 *error,
                                     const OperationControl *control) {
    if (state_ != State::Writing) return PLAINROOT_CORE_FS_ALREADY_CONSUMED;
    if (operation_cancelled(control)) {
      state_ = State::Failed;
      cleanup();
      return PLAINROOT_CORE_FS_CANCELLED;
    }

    const mode_t mode = preserve_permissions_ ? existing_mode_ : final_mode_;
    if (fchmod(temporary_file_.get(), mode) != 0)
      return fail_and_cleanup(error, errno);

    const auto *hooks = control == nullptr ? nullptr : control->test_write_syscalls;
    const auto sync_fd = [&](int fd) {
      return hooks != nullptr && hooks->fsync != nullptr
                 ? hooks->fsync(hooks->user_data, fd)
                 : fsync(fd);
    };
    if (durable_ && sync_fd(temporary_file_.get()) != 0)
      return fail_and_cleanup(error, errno);

    const int closed_file = temporary_file_.release();
    if (close(closed_file) != 0) return fail_and_cleanup(error, errno);

    if (control != nullptr && control->test_commit_checkpoint != nullptr)
      control->test_commit_checkpoint(
          control->test_checkpoint_user_data,
          TestCommitCheckpoint::BeforeBeginCommit);
    if (control != nullptr && control->begin_commit != nullptr &&
        !control->begin_commit(control->user_data)) {
      state_ = State::Failed;
      cleanup();
      return PLAINROOT_CORE_FS_CANCELLED;
    }
    if (control != nullptr && control->test_commit_checkpoint != nullptr)
      control->test_commit_checkpoint(control->test_checkpoint_user_data,
                                      TestCommitCheckpoint::EnteredCommit);

    if (no_replace_) {
#if defined(SYS_renameat2) && defined(RENAME_NOREPLACE)
      if (syscall(SYS_renameat2, directory_.get(), temporary_.c_str(),
                  directory_.get(), basename_.c_str(), RENAME_NOREPLACE) != 0) {
        const int failure = errno;
        if (failure == ENOSYS || failure == EINVAL
#ifdef EOPNOTSUPP
            || failure == EOPNOTSUPP
#endif
        ) {
          set_error(error, failure);
          state_ = State::Failed;
          cleanup();
          return PLAINROOT_CORE_FS_NOT_SUPPORTED;
        }
        return fail_and_cleanup(error, failure);
      }
#else
      return fail_and_cleanup(error, ENOTSUP);
#endif
    } else if (renameat(directory_.get(), temporary_.c_str(), directory_.get(),
                        basename_.c_str()) != 0) {
      return fail_and_cleanup(error, errno);
    }
    temporary_exists_ = false;
    state_ = State::Committed;

    if (durable_ && sync_fd(directory_.get()) != 0) {
      set_error(error, errno);
      return PLAINROOT_CORE_FS_COMMITTED_NOT_DURABLE;
    }
    return PLAINROOT_CORE_FS_OK;
  }

  plainroot_core_fs_result_v1 abort(plainroot_core_fs_error_v1 *error) {
    if (state_ == State::Committed) return PLAINROOT_CORE_FS_ALREADY_CONSUMED;
    if (state_ == State::Aborted && !temporary_exists_)
      return PLAINROOT_CORE_FS_OK;
    cleanup_attempted_ = false;
    const int failure = cleanup();
    if (failure != 0) {
      set_error(error, failure);
      state_ = State::Failed;
      return result_from_errno(failure);
    }
    state_ = State::Aborted;
    return PLAINROOT_CORE_FS_OK;
  }

  uint64_t size_bytes() const { return size_bytes_; }

  void set_control(const OperationControl *control) { control_ = control; }

 private:
  enum class State { New, Writing, Failed, Aborted, Committed };

  plainroot_core_fs_result_v1 fail_errno(plainroot_core_fs_error_v1 *error,
                                         int failure) {
    set_error(error, failure);
    return result_from_errno(failure);
  }

  plainroot_core_fs_result_v1 fail_and_cleanup(
      plainroot_core_fs_error_v1 *error, int failure) {
    set_error(error, failure);
    state_ = State::Failed;
    cleanup();
    return result_from_errno(failure);
  }

  int cleanup() {
    if (!temporary_exists_ || cleanup_attempted_) return 0;
    temporary_file_.reset();
    cleanup_attempted_ = true;
    const auto *hooks = control_ == nullptr ? nullptr
                                             : control_->test_write_syscalls;
    const int removed = hooks != nullptr && hooks->unlinkat != nullptr
                            ? hooks->unlinkat(hooks->user_data, directory_.get(),
                                              temporary_.c_str(), 0)
                            : unlinkat(directory_.get(), temporary_.c_str(), 0);
    if (removed == 0 || errno == ENOENT) {
      temporary_exists_ = false;
      return 0;
    }
    return errno;
  }

  FileDescriptor directory_;
  FileDescriptor temporary_file_;
  std::string basename_;
  std::string temporary_;
  const OperationControl *control_ = nullptr;
  uint64_t size_bytes_ = 0;
  mode_t existing_mode_ = 0600;
  mode_t final_mode_ = 0600;
  State state_ = State::New;
  bool preserve_permissions_ = false;
  bool durable_ = false;
  bool no_replace_ = false;
  bool temporary_exists_ = false;
  bool cleanup_attempted_ = false;
};

plainroot_core_fs_result_v1 validate_common(
    const plainroot_core_fs_path_v1 *path,
    const plainroot_core_fs_write_options_v1 *options,
    plainroot_core_fs_error_v1 *error) {
  clear_error_output(error);
  if (!valid_path(path) || !valid_options(options) ||
      !valid_error_output(error))
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  return PLAINROOT_CORE_FS_OK;
}

}  // namespace

struct plainroot_core_fs_atomic_writer {
  std::unique_ptr<AtomicFileTransaction> transaction;
};

namespace plainroot::core::filesystem::detail {

plainroot_core_fs_result_v1 write_file_transaction_controlled(
    const plainroot_core_fs_path_v1 *path, const void *data, size_t size,
    const plainroot_core_fs_write_options_v1 *options,
    plainroot_core_fs_error_v1 *error, bool require_utf8,
    const OperationControl *control) {
  const auto valid = validate_common(path, options, error);
  if (valid != PLAINROOT_CORE_FS_OK || (data == nullptr && size != 0))
    return valid == PLAINROOT_CORE_FS_OK ? PLAINROOT_CORE_FS_INVALID_ARGUMENT
                                         : valid;
  if (operation_cancelled(control)) return PLAINROOT_CORE_FS_CANCELLED;
  if (require_utf8 && !valid_utf8(static_cast<const uint8_t *>(data), size))
    return PLAINROOT_CORE_FS_INVALID_UTF8;

  try {
    AtomicFileTransaction transaction;
    transaction.set_control(control);
    auto result = transaction.begin(path, options, error);
    if (result != PLAINROOT_CORE_FS_OK) return result;
    size_t written = 0;
    result = transaction.append(data, size, &written, error, control);
    if (result != PLAINROOT_CORE_FS_OK) return result;
    return transaction.commit(error, control);
  } catch (...) {
    return exception_result();
  }
}

}  // namespace plainroot::core::filesystem::detail

extern "C" plainroot_core_fs_result_v1
plainroot_core_fs_atomic_writer_open_v1(
    const plainroot_core_fs_path_v1 *path,
    const plainroot_core_fs_write_options_v1 *options,
    plainroot_core_fs_atomic_writer **output,
    plainroot_core_fs_error_v1 *error) {
  if (output != nullptr) *output = nullptr;
  const auto valid = validate_common(path, options, error);
  if (valid != PLAINROOT_CORE_FS_OK || output == nullptr)
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  try {
    auto writer = std::make_unique<plainroot_core_fs_atomic_writer>();
    writer->transaction = std::make_unique<AtomicFileTransaction>();
    auto result = writer->transaction->begin(path, options, error);
    if (result != PLAINROOT_CORE_FS_OK) return result;
    *output = writer.release();
    return PLAINROOT_CORE_FS_OK;
  } catch (...) {
    return exception_result();
  }
}

extern "C" plainroot_core_fs_result_v1
plainroot_core_fs_atomic_writer_write_v1(
    plainroot_core_fs_atomic_writer *writer, const void *data, size_t size,
    size_t *bytes_written, plainroot_core_fs_error_v1 *error) {
  clear_error_output(error);
  if (bytes_written != nullptr) *bytes_written = 0;
  if (writer == nullptr || writer->transaction == nullptr ||
      (data == nullptr && size != 0) ||
      (error != nullptr && !valid_error_output(error)))
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  try {
    return writer->transaction->append(data, size, bytes_written, error,
                                       nullptr);
  } catch (...) {
    return exception_result();
  }
}

extern "C" uint64_t plainroot_core_fs_atomic_writer_size_v1(
    const plainroot_core_fs_atomic_writer *writer) {
  return writer == nullptr || writer->transaction == nullptr
             ? 0
             : writer->transaction->size_bytes();
}

extern "C" plainroot_core_fs_result_v1
plainroot_core_fs_atomic_writer_commit_v1(
    plainroot_core_fs_atomic_writer *writer,
    plainroot_core_fs_error_v1 *error) {
  clear_error_output(error);
  if (writer == nullptr || writer->transaction == nullptr ||
      (error != nullptr && !valid_error_output(error)))
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  try {
    return writer->transaction->commit(error, nullptr);
  } catch (...) {
    return exception_result();
  }
}

extern "C" plainroot_core_fs_result_v1
plainroot_core_fs_atomic_writer_abort_v1(
    plainroot_core_fs_atomic_writer *writer,
    plainroot_core_fs_error_v1 *error) {
  clear_error_output(error);
  if (writer == nullptr || writer->transaction == nullptr ||
      (error != nullptr && !valid_error_output(error)))
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  try {
    return writer->transaction->abort(error);
  } catch (...) {
    return exception_result();
  }
}

extern "C" void plainroot_core_fs_atomic_writer_release_v1(
    plainroot_core_fs_atomic_writer *writer) {
  delete writer;
}
