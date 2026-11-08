#include <plainroot/core/filesystem_atomic_writer.hpp>

#include "filesystem_async_test_support.hpp"

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <sys/stat.h>

namespace {

namespace fs = std::filesystem;
namespace api = plainroot::core::filesystem;
namespace test = plainroot::core::filesystem::test_support;

bool file_equals(const fs::path &path, std::string_view expected) {
  std::ifstream input(path, std::ios::binary);
  const std::string actual{std::istreambuf_iterator<char>(input),
                           std::istreambuf_iterator<char>()};
  return input.is_open() && actual == expected;
}

bool no_temporary_files(const fs::path &directory) {
  for (const auto &entry : fs::directory_iterator(directory))
    if (entry.path().filename().native().starts_with(".plainroot-tmp-"))
      return false;
  return true;
}

bool test_chunked_commit_preserves_mode(const fs::path &root) {
  const auto target = root / "chunked.txt";
  {
    std::ofstream original(target, std::ios::binary);
    original << "old contents";
  }
  if (chmod(target.c_str(), 0640) != 0) return false;

  api::AtomicWriter writer;
  api::WriteOptions options{};
  options.flags = PLAINROOT_CORE_FS_WRITE_PRESERVE_PERMISSIONS;
  if (!test::check(writer.open(target.native(), options) ==
                       PLAINROOT_CORE_FS_OK,
                   "could not open atomic writer"))
    return false;
  size_t written = 99;
  if (!test::check(writer.write("first ", &written) == PLAINROOT_CORE_FS_OK &&
                       written == 6,
                   "first chunk did not append"))
    return false;
  if (!test::check(writer.write(std::string_view{}, &written) ==
                       PLAINROOT_CORE_FS_OK &&
                       written == 0,
                   "empty chunk did not append cleanly"))
    return false;
  if (!test::check(writer.write("second", &written) == PLAINROOT_CORE_FS_OK &&
                       written == 6 && writer.size_bytes() == 12,
                   "second chunk or byte count was incorrect"))
    return false;
  if (!test::check(writer.commit() == PLAINROOT_CORE_FS_OK,
                   "atomic writer commit failed"))
    return false;

  struct stat metadata {};
  return test::check(file_equals(target, "first second"),
                     "committed file did not contain both chunks") &&
         test::check(stat(target.c_str(), &metadata) == 0 &&
                         (metadata.st_mode & 0777) == 0640,
                     "commit did not preserve target permissions") &&
         test::check(no_temporary_files(root),
                     "successful commit left a temporary file") &&
         test::check(writer.commit() == PLAINROOT_CORE_FS_ALREADY_CONSUMED,
                     "writer allowed a second commit");
}

bool test_abort_and_raii_cleanup(const fs::path &root) {
  const auto target = root / "abort.txt";
  {
    std::ofstream original(target, std::ios::binary);
    original << "keep this";
  }

  {
    api::AtomicWriter writer;
    if (writer.open(target.native()) != PLAINROOT_CORE_FS_OK ||
        writer.write("discard explicit") != PLAINROOT_CORE_FS_OK ||
        writer.abort() != PLAINROOT_CORE_FS_OK)
      return false;
  }
  if (!test::check(file_equals(target, "keep this"),
                   "explicit abort changed the old destination") ||
      !test::check(no_temporary_files(root),
                   "explicit abort left a temporary file"))
    return false;

  {
    api::AtomicWriter writer;
    if (writer.open(target.native()) != PLAINROOT_CORE_FS_OK ||
        writer.write("discard on release") != PLAINROOT_CORE_FS_OK)
      return false;
  }
  return test::check(file_equals(target, "keep this"),
                     "RAII release changed the old destination") &&
         test::check(no_temporary_files(root),
                     "RAII release left a temporary file");
}

bool test_no_replace_commit_preserves_racing_destination(const fs::path &root) {
  const auto target = root / "no-replace.txt";
  api::WriteOptions options{};
  options.flags = PLAINROOT_CORE_FS_WRITE_NO_REPLACE;

  api::AtomicWriter writer;
  if (!test::check(writer.open(target.native(), options) ==
                       PLAINROOT_CORE_FS_OK,
                   "could not open no-replace writer for an absent path") ||
      !test::check(writer.write("writer contents") == PLAINROOT_CORE_FS_OK,
                   "could not append no-replace contents"))
    return false;

  {
    std::ofstream external(target, std::ios::binary | std::ios::trunc);
    external << "external contents";
    if (!test::check(static_cast<bool>(external),
                     "could not create the racing destination"))
      return false;
  }

  if (!test::check(writer.commit() == PLAINROOT_CORE_FS_ALREADY_EXISTS,
                   "no-replace commit replaced a racing destination") ||
      !test::check(file_equals(target, "external contents"),
                   "no-replace commit changed external destination bytes") ||
      !test::check(no_temporary_files(root),
                   "racing no-replace commit left a temporary file"))
    return false;

  api::AtomicWriter second_writer;
  return test::check(second_writer.open(target.native(), options) ==
                         PLAINROOT_CORE_FS_ALREADY_EXISTS,
                     "no-replace open accepted an existing destination");
}

bool test_symlink_policy(const fs::path &root) {
  const auto target = root / "link-target";
  const auto referent = root / "referent";
  {
    std::ofstream original(referent, std::ios::binary);
    original << "referent stays";
  }
  fs::create_symlink(referent.filename(), target);

  api::AtomicWriter writer;
  if (!test::check(writer.open(target.native()) ==
                       PLAINROOT_CORE_FS_SYMLINK_REJECTED,
                   "default policy accepted a final symlink"))
    return false;
  api::WriteOptions options{};
  options.flags = PLAINROOT_CORE_FS_WRITE_REPLACE_SYMLINK;
  if (!test::check(writer.open(target.native(), options) ==
                       PLAINROOT_CORE_FS_OK &&
                       writer.write("replacement") == PLAINROOT_CORE_FS_OK &&
                       writer.commit() == PLAINROOT_CORE_FS_OK,
                   "explicit symlink replacement failed"))
    return false;
  return test::check(file_equals(target, "replacement"),
                     "symlink path did not become a regular replacement") &&
         test::check(file_equals(referent, "referent stays"),
                     "symlink referent was modified");
}

bool test_output_beyond_whole_file_limit(const fs::path &root) {
  const auto target = root / "larger-than-whole-file-limit.bin";
  constexpr std::uint64_t expected_size =
      static_cast<std::uint64_t>(PLAINROOT_CORE_FS_DEFAULT_MAX_READ_BYTES) + 1;
  std::array<char, 64 * 1024> chunk{};
  chunk.fill('x');

  api::AtomicWriter writer;
  if (!test::check(writer.open(target.native()) == PLAINROOT_CORE_FS_OK,
                   "could not open large atomic writer"))
    return false;
  std::uint64_t remaining = expected_size;
  while (remaining > 0) {
    const size_t count = static_cast<size_t>(
        std::min<std::uint64_t>(remaining, chunk.size()));
    size_t written = 0;
    if (writer.write(std::string_view(chunk.data(), count), &written) !=
            PLAINROOT_CORE_FS_OK ||
        written != count)
      return test::check(false, "large chunk append failed");
    remaining -= count;
  }
  if (!test::check(writer.size_bytes() == expected_size &&
                       writer.commit() == PLAINROOT_CORE_FS_OK,
                   "large atomic output did not commit"))
    return false;

  std::ifstream input(target, std::ios::binary);
  char first = 0;
  char last = 0;
  input.get(first);
  input.seekg(-1, std::ios::end);
  input.get(last);
  return test::check(fs::file_size(target) == expected_size,
                     "large committed file had the wrong size") &&
         test::check(input.good() && first == 'x' && last == 'x',
                     "large committed file contents were incomplete");
}

}  // namespace

int main() {
  test::TemporaryDirectory temporary;
  if (!test::check(static_cast<bool>(temporary),
                   "could not create temporary directory"))
    return 1;
  if (!test_chunked_commit_preserves_mode(temporary.path())) return 2;
  if (!test_abort_and_raii_cleanup(temporary.path())) return 3;
  if (!test_no_replace_commit_preserves_racing_destination(temporary.path()))
    return 4;
  if (!test_symlink_policy(temporary.path())) return 5;
  if (!test_output_beyond_whole_file_limit(temporary.path())) return 6;
  return 0;
}
