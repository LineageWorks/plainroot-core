#include "filesystem_internal.hpp"
#include "filesystem_async_test_support.hpp"

#include <array>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

#include <sys/stat.h>
#include <unistd.h>

namespace {

namespace test = plainroot::core::filesystem::test_support;
namespace detail = plainroot::core::filesystem::detail;
using Result = plainroot_core_fs_result_v1;

enum class WriteMode { Normal, InterruptAndShort, FailAfterPrefix };

struct FaultPlan {
  WriteMode write_mode = WriteMode::Normal;
  size_t write_calls = 0;
  size_t interrupted_writes = 0;
  size_t short_writes = 0;
  size_t unlink_calls = 0;
  size_t directory_sync_calls = 0;
  bool fail_unlink = false;
  bool fail_directory_sync = false;

  detail::TestWriteSyscalls hooks() {
    return {this, write, fsync_file_or_directory, unlink};
  }

  static ssize_t write(void* opaque, int fd, const void* data, size_t size) {
    auto& plan = *static_cast<FaultPlan*>(opaque);
    ++plan.write_calls;
    if (plan.write_mode == WriteMode::InterruptAndShort) {
      if (plan.write_calls == 1) {
        ++plan.interrupted_writes;
        errno = EINTR;
        return -1;
      }
      constexpr size_t kShortLimit = 64u * 1024u;
      const size_t short_size = std::min(size, kShortLimit);
      if (short_size < size) ++plan.short_writes;
      return ::write(fd, data, short_size);
    }
    if (plan.write_mode == WriteMode::FailAfterPrefix) {
      if (plan.write_calls == 1) {
        const size_t prefix_size = std::min<size_t>(size, 5);
        return ::write(fd, data, prefix_size);
      }
      errno = ENOSPC;
      return -1;
    }
    return ::write(fd, data, size);
  }

  static int fsync_file_or_directory(void* opaque, int fd) {
    auto& plan = *static_cast<FaultPlan*>(opaque);
    struct stat metadata {};
    if (fstat(fd, &metadata) != 0) return -1;
    if (S_ISDIR(metadata.st_mode)) {
      ++plan.directory_sync_calls;
      if (plan.fail_directory_sync) {
        errno = EIO;
        return -1;
      }
    }
    return ::fsync(fd);
  }

  static int unlink(void* opaque, int directory_fd, const char* path,
                    int flags) {
    auto& plan = *static_cast<FaultPlan*>(opaque);
    ++plan.unlink_calls;
    if (plan.fail_unlink) {
      errno = EACCES;
      return -1;
    }
    return ::unlinkat(directory_fd, path, flags);
  }
};

bool file_equals(const std::filesystem::path& path, std::string_view expected) {
  std::ifstream input(path, std::ios::binary);
  const std::string contents{std::istreambuf_iterator<char>(input),
                             std::istreambuf_iterator<char>()};
  return input.is_open() && contents == expected;
}

std::vector<std::filesystem::path> temporary_files(
    const std::filesystem::path& directory) {
  std::vector<std::filesystem::path> result;
  for (const auto& entry : std::filesystem::directory_iterator(directory))
    if (entry.path().filename().native().starts_with(".plainroot-tmp-"))
      result.push_back(entry.path());
  return result;
}

Result write_with_faults(const std::filesystem::path& target,
                         std::string_view contents,
                         plainroot_core_fs_write_options_v1& options,
                         FaultPlan& plan, int32_t& native_error) {
  const std::string path = target.native();
  auto native_path = test::make_path(path);
  auto hooks = plan.hooks();
  detail::OperationControl control{};
  control.test_write_syscalls = &hooks;
  plainroot_core_fs_error_v1 error{};
  error.struct_size = sizeof(error);
  const Result result = detail::write_file_controlled(
      &native_path, contents.data(), contents.size(), &options, &error, false,
      &control);
  native_error = error.native_code;
  return result;
}

bool create_target(const std::filesystem::path& target) {
  const std::string path = target.native();
  auto native_path = test::make_path(path);
  plainroot_core_fs_write_options_v1 options{};
  options.struct_size = sizeof(options);
  return plainroot_core_fs_write_utf8_v1(&native_path, "original", 8,
                                         &options, nullptr) ==
         PLAINROOT_CORE_FS_OK;
}

bool test_interrupted_and_short_writes(const std::filesystem::path& root) {
  const auto target = root / "short-write-target";
  if (!test::check(create_target(target), "could not create short-write target"))
    return false;

  const std::string payload(1024u * 1024u, 'w');
  plainroot_core_fs_write_options_v1 options{};
  options.struct_size = sizeof(options);
  FaultPlan plan;
  plan.write_mode = WriteMode::InterruptAndShort;
  int32_t native_error = -1;
  const Result result =
      write_with_faults(target, payload, options, plan, native_error);
  return test::check(result == PLAINROOT_CORE_FS_OK && native_error == 0,
                     "interrupted short writes did not complete") &&
         test::check(plan.interrupted_writes == 1 && plan.short_writes > 0 &&
                         plan.write_calls > 2,
                     "write loop did not retry EINTR and short writes") &&
         test::check(file_equals(target, payload),
                     "short-write replacement contents were incorrect") &&
         test::check(temporary_files(root).empty(),
                     "successful short-write replacement left a temporary");
}

bool test_write_failure_cleanup(const std::filesystem::path& root,
                                bool fail_cleanup) {
  const auto target = root / (fail_cleanup ? "cleanup-failure-target"
                                           : "write-failure-target");
  if (!test::check(create_target(target), "could not create write-failure target"))
    return false;

  plainroot_core_fs_write_options_v1 options{};
  options.struct_size = sizeof(options);
  FaultPlan plan;
  plan.write_mode = WriteMode::FailAfterPrefix;
  plan.fail_unlink = fail_cleanup;
  int32_t native_error = 0;
  const Result result = write_with_faults(target, "replacement payload", options,
                                          plan, native_error);
  const auto leftovers = temporary_files(root);
  const bool cleanup_observed =
      fail_cleanup ? leftovers.size() == 1 : leftovers.empty();
  bool valid =
      test::check(result == PLAINROOT_CORE_FS_NO_SPACE && native_error == ENOSPC,
                  "write failure did not preserve its primary error") &&
      test::check(plan.unlink_calls == 1,
                  "write failure did not attempt temporary cleanup") &&
      test::check(file_equals(target, "original"),
                  "failed write changed the existing target") &&
      test::check(cleanup_observed,
                  "temporary cleanup result did not match injected failure");
  for (const auto& leftover : leftovers) {
    std::error_code ignored;
    std::filesystem::remove(leftover, ignored);
    valid = test::check(!ignored,
                       "test could not remove injected cleanup leftover") &&
            valid;
  }
  return valid;
}

bool test_directory_sync_failure(const std::filesystem::path& root) {
  const auto target = root / "directory-sync-target";
  if (!test::check(create_target(target),
                   "could not create directory-sync target"))
    return false;

  plainroot_core_fs_write_options_v1 options{};
  options.struct_size = sizeof(options);
  options.flags = PLAINROOT_CORE_FS_WRITE_DURABLE;
  FaultPlan plan;
  plan.fail_directory_sync = true;
  int32_t native_error = 0;
  const Result result = write_with_faults(target, "replacement", options, plan,
                                          native_error);
  return test::check(result == PLAINROOT_CORE_FS_COMMITTED_NOT_DURABLE &&
                         native_error == EIO,
                     "directory sync failure was not reported after commit") &&
         test::check(plan.directory_sync_calls == 1,
                     "durable write skipped the directory sync") &&
         test::check(file_equals(target, "replacement"),
                     "directory sync failure lost the committed replacement") &&
         test::check(temporary_files(root).empty(),
                     "committed write left a temporary file behind");
}

}  // namespace

int main() {
  test::TemporaryDirectory temporary;
  if (!test::check(static_cast<bool>(temporary),
                   "could not create temporary directory"))
    return 1;
  if (!test_interrupted_and_short_writes(temporary.path())) return 2;
  if (!test_write_failure_cleanup(temporary.path(), false)) return 3;
  if (!test_write_failure_cleanup(temporary.path(), true)) return 4;
  if (!test_directory_sync_failure(temporary.path())) return 5;
  return 0;
}
