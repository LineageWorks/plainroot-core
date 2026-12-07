#include <plainroot/core/filesystem.hpp>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>

#include <fcntl.h>
#include <unistd.h>

namespace {
namespace fs = std::filesystem;
using namespace plainroot::core::filesystem;

struct Fixture {
  fs::path path;
  ~Fixture() {
    std::error_code ignored;
    fs::remove_all(path, ignored);
  }
};

void check(bool result, const char* message) {
  if (!result) throw std::runtime_error(message);
}
}  // namespace

int main() {
  try {
    char pattern[] = "/tmp/plainroot-core-root-XXXXXX";
    check(::mkdtemp(pattern) != nullptr, "create a private directory fixture");
    const Fixture fixture{pattern};
    const auto bundle = fixture.path / "bundle";
    const auto moved = fixture.path / "moved";
    fs::create_directories(bundle / "views");
    std::ofstream(bundle / "views/main.lua", std::ios::binary) << "line\r\n";
    std::ofstream(fixture.path / "other.lua") << "separate file";
    fs::create_symlink("views/main.lua", bundle / "link.lua");
    fs::create_symlink("../other.lua", bundle / "outside.lua");

    DirectoryRoot root;
    const auto opened = root.open(bundle.native());
    if (opened == PLAINROOT_CORE_FS_NOT_SUPPORTED) {
      std::puts("SKIP: kernel does not provide confined directory resolution");
      return 77;
    }
    check(opened == PLAINROOT_CORE_FS_OK, "open the granted directory");
    Buffer bytes;
    plainroot_core_fs_file_identity_v1 original{}, alias{};
    constexpr ReadOptions exact{6};
    check(read_bytes_at(root.c_handle(), "views/main.lua", bytes, exact, &original) == PLAINROOT_CORE_FS_OK &&
          bytes.text() == "line\r\n", "read exact CRLF bytes");
    check(read_bytes_at(root.c_handle(), "link.lua", bytes, exact, &alias) == PLAINROOT_CORE_FS_OK &&
          original.device == alias.device && original.file_id == alias.file_id,
          "in-root link identity belongs to the file that was read");
    check(read_bytes_at(root.c_handle(), "link.lua", bytes, {5}) == PLAINROOT_CORE_FS_TOO_LARGE,
          "the input cap is enforced");
    check(read_bytes_at(root.c_handle(), "outside.lua", bytes, exact) == PLAINROOT_CORE_FS_PERMISSION_DENIED,
          "outside link is rejected");
    check(read_bytes_at(root.c_handle(), "../other.lua", bytes, exact) == PLAINROOT_CORE_FS_PERMISSION_DENIED,
          "parent path beyond the root is rejected");
    check(read_bytes_at(root.c_handle(), (fixture.path / "other.lua").native(), bytes) ==
          PLAINROOT_CORE_FS_INVALID_ARGUMENT, "absolute input is rejected");
    check(read_bytes_at(root.c_handle(), "absent.lua", bytes) == PLAINROOT_CORE_FS_NOT_FOUND,
          "missing input is reported");
    check(read_bytes_at(root.c_handle(), "views", bytes) == PLAINROOT_CORE_FS_IS_DIRECTORY,
          "only regular files can be read");

    DirectoryRoot descriptors;
    if (descriptors.open("/proc/self/fd") == PLAINROOT_CORE_FS_OK) {
      const int file = ::open((bundle / "views/main.lua").c_str(), O_RDONLY | O_CLOEXEC);
      check(file >= 0, "open the fixture for the procfs check");
      const auto result = read_bytes_at(descriptors.c_handle(), std::to_string(file), bytes);
      ::close(file);
      check(result == PLAINROOT_CORE_FS_SYMLINK_REJECTED ||
            result == PLAINROOT_CORE_FS_PERMISSION_DENIED, "procfs magic links are rejected");
    }

    fs::rename(bundle, moved);
    fs::create_directories(bundle / "views");
    std::ofstream(bundle / "views/main.lua") << "replacement";
    check(read_bytes_at(root.c_handle(), "views/main.lua", bytes, exact) == PLAINROOT_CORE_FS_OK &&
          bytes.text() == "line\r\n", "replacing the pathname keeps the original grant");

    std::atomic_bool moving{true};
    std::atomic_bool rename_ok{true};
    std::jthread renamer([&] {
      const auto temporary = moved / "switch";
      std::error_code error;
      while (moving.load()) {
        fs::rename(moved / "views", temporary, error);
        if (!error) fs::rename(temporary, moved / "views", error);
        if (error) {
          rename_ok = false;
          return;
        }
      }
    });
    bool consistent = true;
    for (int i = 0; i < 1000 && consistent; ++i) {
      const auto result = read_bytes_at(root.c_handle(), "views/main.lua", bytes, exact);
      consistent = (result == PLAINROOT_CORE_FS_OK && bytes.text() == "line\r\n") ||
                   result == PLAINROOT_CORE_FS_NOT_FOUND || result == PLAINROOT_CORE_FS_BUSY;
    }
    moving = false;
    renamer.join();
    check(consistent && rename_ok, "directory renames return rooted bytes or a safe failure");
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
