#include <plainroot/core/filesystem.hpp>

#include <cerrno>
#include <cstdio>
#include <filesystem>
#include <string>

#include <unistd.h>

namespace {

namespace fs = plainroot::core::filesystem;

class TemporaryDirectory {
 public:
  TemporaryDirectory() {
    char pattern[] = "/tmp/plainroot-core-fs-disappearance-XXXXXX";
    if (char* path = mkdtemp(pattern)) path_ = path;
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
    std::fprintf(stderr,
                 "plainroot-core filesystem disappearance test failed: %s\n",
                 message);
  return condition;
}

bool listing_survives_entry_removal(const std::filesystem::path& root) {
  const auto directory = root / "catalog";
  const auto entry_path = directory / "transient";
  std::error_code filesystem_error;
  std::filesystem::create_directory(directory, filesystem_error);
  if (!check(!filesystem_error, "could not create catalog directory"))
    return false;
  if (!check(fs::write_utf8(entry_path.native(), "contents") ==
                 PLAINROOT_CORE_FS_OK,
             "could not create catalog entry"))
    return false;

  fs::DirectoryListing listing;
  if (!check(fs::list_directory(directory.native(), listing) ==
                     PLAINROOT_CORE_FS_OK &&
                 listing.size() == 1,
             "could not capture the catalog listing"))
    return false;

  fs::Entry before_removal{};
  if (!check(listing.get(0, before_removal) == PLAINROOT_CORE_FS_OK &&
                 before_removal.name == "transient" &&
                 before_removal.kind == PLAINROOT_CORE_FS_ENTRY_REGULAR_FILE,
             "listing did not return the expected entry hint"))
    return false;

  if (!check(std::filesystem::remove(entry_path, filesystem_error) &&
                 !filesystem_error,
             "could not remove the listed entry"))
    return false;

  fs::Entry retained{};
  if (!check(listing.get(0, retained) == PLAINROOT_CORE_FS_OK &&
                 retained.name == "transient" &&
                 retained.kind == PLAINROOT_CORE_FS_ENTRY_REGULAR_FILE,
             "owned listing changed after the filesystem entry was removed"))
    return false;

  fs::Metadata metadata{};
  int32_t native_error = 0;
  if (!check(fs::stat(entry_path.native(), metadata, false, &native_error) ==
                     PLAINROOT_CORE_FS_NOT_FOUND &&
                 native_error == ENOENT,
             "stat did not report a listed but vanished entry as not found"))
    return false;

  fs::DirectoryListing refreshed;
  if (!check(fs::list_directory(directory.native(), refreshed) ==
                     PLAINROOT_CORE_FS_OK &&
                 refreshed.size() == 0,
             "a fresh listing did not reflect the removed entry"))
    return false;

  if (!check(std::filesystem::remove(directory, filesystem_error) &&
                 !filesystem_error,
             "could not remove the now-empty catalog directory"))
    return false;

  fs::DirectoryListing missing;
  native_error = 0;
  return check(fs::list_directory(directory.native(), missing, &native_error) ==
                       PLAINROOT_CORE_FS_NOT_FOUND &&
                   native_error == ENOENT && !missing,
               "listing a vanished directory did not report not found");
}

}  // namespace

int main() {
  TemporaryDirectory temporary;
  if (!check(static_cast<bool>(temporary),
             "could not create temporary test directory"))
    return 1;
  return listing_survives_entry_removal(temporary.path()) ? 0 : 2;
}
