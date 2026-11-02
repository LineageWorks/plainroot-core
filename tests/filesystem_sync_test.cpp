#include <plainroot/core/filesystem.hpp>

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

namespace fs = plainroot::core::filesystem;

class TemporaryDirectory {
 public:
  TemporaryDirectory() {
    char pattern[] = "/tmp/plainroot-core-fs-sync-XXXXXX";
    if (char* path = mkdtemp(pattern); path != nullptr) path_ = path;
  }

  ~TemporaryDirectory() {
    std::error_code ignored;
    if (!path_.empty()) std::filesystem::remove_all(path_, ignored);
  }

  const std::filesystem::path& path() const { return path_; }
  explicit operator bool() const { return !path_.empty(); }

 private:
  std::filesystem::path path_;
};

bool check(bool condition, const char* message) {
  if (!condition)
    std::fprintf(stderr, "plainroot-core filesystem sync test failed: %s\n",
                 message);
  return condition;
}

std::span<const std::byte> as_bytes(std::string_view value) {
  return std::as_bytes(std::span(value.data(), value.size()));
}

bool write_raw(const std::filesystem::path& path,
               std::span<const std::byte> bytes) {
  const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC,
                      0600);
  if (fd < 0) return false;
  size_t offset = 0;
  while (offset < bytes.size()) {
    const ssize_t count = write(fd, bytes.data() + offset,
                                bytes.size() - offset);
    if (count < 0 && errno == EINTR) continue;
    if (count <= 0) {
      close(fd);
      return false;
    }
    offset += static_cast<size_t>(count);
  }
  return close(fd) == 0;
}

bool read_text_is(std::string_view path, std::string_view expected) {
  fs::Buffer contents;
  return fs::read_utf8(path, contents) == PLAINROOT_CORE_FS_OK &&
         contents.text() == expected;
}

bool test_reads(const std::filesystem::path& root) {
  const auto empty_path = (root / "empty.txt").native();
  if (!check(fs::write_bytes(empty_path, std::span<const std::byte>{}) ==
                 PLAINROOT_CORE_FS_OK,
             "could not create empty file"))
    return false;

  fs::Buffer empty;
  if (!check(fs::read_bytes(empty_path, empty) == PLAINROOT_CORE_FS_OK &&
                 empty && empty.bytes().empty(),
             "empty byte file was not read as an owned empty buffer"))
    return false;
  fs::Buffer empty_text;
  if (!check(fs::read_utf8(empty_path, empty_text) == PLAINROOT_CORE_FS_OK &&
                 empty_text && empty_text.text().empty(),
             "empty UTF-8 file was not accepted"))
    return false;

  const auto payload_path = (root / "payload.bin").native();
  constexpr std::string_view payload = "bounded payload";
  if (!check(fs::write_bytes(payload_path, as_bytes(payload)) ==
                 PLAINROOT_CORE_FS_OK,
             "could not write bounded-read fixture"))
    return false;

  fs::Buffer retained;
  if (!check(fs::read_bytes(payload_path, retained) == PLAINROOT_CORE_FS_OK,
             "could not read bounded-read fixture"))
    return false;
  const auto limited =
      fs::read_bytes(payload_path, retained, fs::ReadOptions{4});
  if (!check(limited == PLAINROOT_CORE_FS_TOO_LARGE &&
                 retained.text() == payload,
             "size-limit failure changed the prior output buffer"))
    return false;

  const std::array<std::byte, 2> malformed{
      std::byte{0xc3}, std::byte{0x28}};
  const auto invalid_path = (root / "invalid-utf8.txt").native();
  if (!check(write_raw(invalid_path, malformed),
             "could not create invalid UTF-8 fixture"))
    return false;
  fs::Buffer raw;
  fs::Buffer text;
  return check(fs::read_bytes(invalid_path, raw) == PLAINROOT_CORE_FS_OK &&
                   raw.bytes().size() == malformed.size() &&
                   std::memcmp(raw.bytes().data(), malformed.data(),
                               malformed.size()) == 0,
               "byte reads changed malformed UTF-8 data") &&
         check(fs::read_utf8(invalid_path, text) ==
                   PLAINROOT_CORE_FS_INVALID_UTF8,
               "UTF-8 reader accepted malformed input");
}

bool test_atomic_writes_and_symlinks(const std::filesystem::path& root) {
  const auto target = root / "atomic.txt";
  const std::string target_path = target.native();
  constexpr std::string_view preserved_text = "\xef\xbb\xbf" "line1\r\nline2";
  if (!check(fs::write_utf8(target_path, "before") == PLAINROOT_CORE_FS_OK &&
                 chmod(target.c_str(), 0640) == 0,
             "could not prepare atomic-replacement fixture"))
    return false;

  fs::WriteOptions preserve{};
  preserve.flags = PLAINROOT_CORE_FS_WRITE_PRESERVE_PERMISSIONS;
  if (!check(fs::write_utf8(target_path, preserved_text, preserve) ==
                 PLAINROOT_CORE_FS_OK &&
                 read_text_is(target_path, preserved_text),
             "atomic UTF-8 replacement changed text bytes"))
    return false;
  fs::Metadata metadata{};
  if (!check(fs::stat(target_path, metadata) == PLAINROOT_CORE_FS_OK &&
                 metadata.permissions == 0640,
             "atomic replacement did not preserve permission bits"))
    return false;

  constexpr std::string_view invalid_text = "\xc3(";
  if (!check(fs::write_utf8(target_path, invalid_text) ==
                 PLAINROOT_CORE_FS_INVALID_UTF8 &&
                 read_text_is(target_path, preserved_text),
             "invalid UTF-8 write changed the existing destination"))
    return false;

  const auto symlink_target = root / "symlink-target.txt";
  const auto link_path = root / "link.txt";
  const std::string symlink_target_path = symlink_target.native();
  const std::string link_native_path = link_path.native();
  if (!check(fs::write_utf8(symlink_target_path, "target bytes") ==
                 PLAINROOT_CORE_FS_OK,
             "could not create symlink target"))
    return false;
  std::error_code filesystem_error;
  std::filesystem::create_symlink(symlink_target.filename(), link_path,
                                  filesystem_error);
  if (!check(!filesystem_error, "could not create symlink fixture")) return false;

  fs::Metadata link_metadata{};
  fs::Metadata followed_metadata{};
  if (!check(fs::stat(link_native_path, link_metadata) == PLAINROOT_CORE_FS_OK &&
                 link_metadata.kind == PLAINROOT_CORE_FS_ENTRY_SYMLINK &&
                 fs::stat(link_native_path, followed_metadata, true) ==
                     PLAINROOT_CORE_FS_OK &&
                 followed_metadata.kind ==
                     PLAINROOT_CORE_FS_ENTRY_REGULAR_FILE,
             "stat did not honor the symlink-following option"))
    return false;

  if (!check(fs::write_utf8(link_native_path, "must not follow") ==
                 PLAINROOT_CORE_FS_SYMLINK_REJECTED &&
                 std::filesystem::is_symlink(link_path) &&
                 read_text_is(symlink_target_path, "target bytes"),
             "default atomic write followed the final symlink"))
    return false;

  fs::WriteOptions replace_link{};
  replace_link.flags = PLAINROOT_CORE_FS_WRITE_REPLACE_SYMLINK;
  return check(fs::write_utf8(link_native_path, "link replaced", replace_link) ==
                   PLAINROOT_CORE_FS_OK &&
                   !std::filesystem::is_symlink(link_path) &&
                   read_text_is(link_native_path, "link replaced") &&
                   read_text_is(symlink_target_path, "target bytes"),
               "explicit symlink replacement altered its target");
}

bool test_sorted_listing(const std::filesystem::path& root) {
  const auto catalog = root / "catalog";
  std::error_code filesystem_error;
  std::filesystem::create_directory(catalog, filesystem_error);
  if (!check(!filesystem_error, "could not create listing fixture directory"))
    return false;
  for (const char* name : {"zeta", "alpha", ".hidden"}) {
    const auto path = (catalog / name).native();
    if (!check(fs::write_bytes(path, std::span<const std::byte>{}) ==
                   PLAINROOT_CORE_FS_OK,
               "could not create listing fixture"))
      return false;
  }

  fs::DirectoryListing listing;
  if (!check(fs::list_directory(catalog.native(), listing) ==
                 PLAINROOT_CORE_FS_OK &&
                 listing.size() == 3,
             "directory listing returned the wrong number of entries"))
    return false;
  const std::array<std::string_view, 3> expected{".hidden", "alpha", "zeta"};
  for (size_t index = 0; index < expected.size(); ++index) {
    fs::Entry entry{};
    if (!check(listing.get(index, entry) == PLAINROOT_CORE_FS_OK &&
                   entry.name == expected[index],
               "directory entries are not in bytewise name order"))
      return false;
  }
  return true;
}

bool test_create_directory(const std::filesystem::path& root) {
  const auto target = root / "new-directory";
  const std::string target_path = target.native();
  if (!check(fs::create_directory(target_path) == PLAINROOT_CORE_FS_OK &&
                 std::filesystem::is_directory(target),
             "single-directory creation did not create its target"))
    return false;
  if (!check(fs::create_directory(target_path) ==
                 PLAINROOT_CORE_FS_ALREADY_EXISTS,
             "single-directory creation accepted an existing directory"))
    return false;

  const auto existing_file = (root / "payload.bin").native();
  if (!check(fs::create_directory(existing_file) ==
                 PLAINROOT_CORE_FS_ALREADY_EXISTS,
             "single-directory creation replaced or misreported a file"))
    return false;

  const auto missing_parent = (root / "missing-parent" / "child").native();
  if (!check(fs::create_directory(missing_parent) == PLAINROOT_CORE_FS_NOT_FOUND,
             "single-directory creation created missing parents"))
    return false;
  return check(fs::create_directory({}) == PLAINROOT_CORE_FS_INVALID_ARGUMENT,
               "single-directory creation accepted an empty path");
}

bool test_temporary_cleanup(const std::filesystem::path& root) {
  fs::DirectoryListing listing;
  if (!check(fs::list_directory(root.native(), listing) == PLAINROOT_CORE_FS_OK,
             "could not list directory after atomic writes"))
    return false;
  for (size_t index = 0; index < listing.size(); ++index) {
    fs::Entry entry{};
    if (!check(listing.get(index, entry) == PLAINROOT_CORE_FS_OK,
               "could not inspect post-write directory entry"))
      return false;
    if (!check(!entry.name.starts_with(".plainroot-tmp-"),
               "atomic write left a temporary file behind"))
      return false;
  }
  return true;
}

}  // namespace

int main() {
  TemporaryDirectory temporary;
  if (!check(static_cast<bool>(temporary), "could not create temporary directory"))
    return 1;
  if (!test_reads(temporary.path())) return 2;
  if (!test_atomic_writes_and_symlinks(temporary.path())) return 3;
  if (!test_sorted_listing(temporary.path())) return 4;
  if (!test_create_directory(temporary.path())) return 5;
  if (!test_temporary_cleanup(temporary.path())) return 6;
  return 0;
}
