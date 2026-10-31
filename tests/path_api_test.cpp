#include <plainroot/core/path.hpp>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <sys/stat.h>
#include <unistd.h>

namespace {

namespace path = plainroot::core::path;
using Result = plainroot_core_fs_result_v1;

class TemporaryDirectory {
 public:
  TemporaryDirectory() {
    char pattern[] = "/tmp/plainroot-core-path-XXXXXX";
    if (char *created = mkdtemp(pattern); created != nullptr) value_ = created;
  }

  ~TemporaryDirectory() {
    std::error_code ignored;
    if (!value_.empty()) std::filesystem::remove_all(value_, ignored);
  }

  const std::filesystem::path &value() const { return value_; }
  explicit operator bool() const { return !value_.empty(); }

 private:
  std::filesystem::path value_;
};

class EnvironmentSnapshot {
 public:
  EnvironmentSnapshot() {
    for (const char *name : {"HOME", "PLAINROOT_PATH_TEST",
                             "PLAINROOT_PATH_EMPTY", "PLAINROOT_PATH_NESTED",
                             "PLAINROOT_PATH_UNSET"}) {
      const char *value = std::getenv(name);
      values_.emplace_back(name, value == nullptr
                                     ? std::nullopt
                                     : std::optional<std::string>(value));
    }
  }

  ~EnvironmentSnapshot() {
    for (const auto &[name, value] : values_) {
      if (value.has_value())
        setenv(name.c_str(), value->c_str(), 1);
      else
        unsetenv(name.c_str());
    }
  }

 private:
  std::vector<std::pair<std::string, std::optional<std::string>>> values_;
};

bool check(bool condition, const char *message) {
  if (!condition)
    std::fprintf(stderr, "plainroot-core path API test failed: %s\n", message);
  return condition;
}

bool path_value(std::string_view input, std::string_view expected,
                Result expected_result = PLAINROOT_CORE_FS_OK) {
  path::Path output;
  const Result result = path::normalize(input, output);
  return check(result == expected_result &&
                   (result != PLAINROOT_CORE_FS_OK ||
                    output.bytes() == expected),
               "path normalization returned an unexpected result");
}

bool test_lexical_paths() {
  bool absolute = false;
  bool relative = false;
  if (!check(path::is_absolute("/tmp/../file", absolute) ==
                     PLAINROOT_CORE_FS_OK &&
                 absolute,
             "absolute syntax query failed") ||
      !check(path::is_relative("tmp/../file", relative) ==
                     PLAINROOT_CORE_FS_OK &&
                 relative,
             "relative syntax query failed") ||
      !check(path::is_absolute("", absolute) ==
                 PLAINROOT_CORE_FS_INVALID_ARGUMENT,
             "empty paths must be rejected"))
    return false;

  if (!path_value("/alpha//beta/../gamma", "/alpha/gamma") ||
      !path_value("alpha/../../beta", "../beta") ||
      !path_value("/../../beta", "/beta"))
    return false;

  std::string native = "/tmp/";
  native.push_back(static_cast<char>(0xff));
  native += "/../plainroot-path-native";
  return path_value(native, "/tmp/plainroot-path-native");
}

bool test_expansion_and_resolution(const std::filesystem::path &root) {
  const std::string home = root.native();
  if (!check(setenv("HOME", home.c_str(), 1) == 0 &&
                 setenv("PLAINROOT_PATH_TEST", "parts/../notes.txt", 1) == 0 &&
                 setenv("PLAINROOT_PATH_EMPTY", "", 1) == 0 &&
                 setenv("PLAINROOT_PATH_NESTED", "$PLAINROOT_PATH_TEST", 1) ==
                     0 &&
                 unsetenv("PLAINROOT_PATH_UNSET") == 0,
             "could not prepare path expansion environment"))
    return false;

  path::Path expanded;
  if (!check(path::expand_home("~", expanded) == PLAINROOT_CORE_FS_OK &&
                 expanded.bytes() == home,
             "bare tilde did not expand to HOME") ||
      !check(path::expand_home("~/file.txt", expanded) ==
                     PLAINROOT_CORE_FS_OK &&
                 expanded.bytes() == home + "/file.txt",
             "slash tilde form did not expand") ||
      !check(path::expand_home("~./myfile.xx", expanded) ==
                     PLAINROOT_CORE_FS_OK &&
                 expanded.bytes() == home + "/./myfile.xx",
             "dot slash tilde form did not expand") ||
      !check(path::expand_home("~alex/file.txt", expanded) ==
                     PLAINROOT_CORE_FS_OK &&
                 expanded.bytes() == "~alex/file.txt",
             "named-user tilde form should remain literal"))
    return false;

  if (!check(path::expand_environment("$PLAINROOT_PATH_TEST", expanded) ==
                     PLAINROOT_CORE_FS_OK &&
                 expanded.bytes() == "parts/../notes.txt",
             "unbraced environment expansion failed") ||
      !check(path::expand_environment("${PLAINROOT_PATH_TEST}", expanded) ==
                     PLAINROOT_CORE_FS_OK &&
                 expanded.bytes() == "parts/../notes.txt",
             "braced environment expansion failed") ||
      !check(path::expand_environment("$PLAINROOT_PATH_UNSET", expanded) ==
                 PLAINROOT_CORE_FS_ENVIRONMENT_VARIABLE_UNSET,
             "unset environment variable did not report a distinct result") ||
      !check(path::expand_environment("${PLAINROOT_PATH_TEST", expanded) ==
                 PLAINROOT_CORE_FS_INVALID_ARGUMENT,
             "malformed braced expansion was accepted") ||
      !check(path::expand_environment("$-literal", expanded) ==
                     PLAINROOT_CORE_FS_OK &&
                 expanded.bytes() == "$-literal",
             "literal dollar syntax was changed") ||
      !check(path::expand_environment("$(touch /tmp/should-not-run)",
                                      expanded) == PLAINROOT_CORE_FS_OK &&
                 expanded.bytes() == "$(touch /tmp/should-not-run)",
             "command substitution syntax was evaluated") ||
      !check(path::expand_environment("$PLAINROOT_PATH_NESTED", expanded) ==
                     PLAINROOT_CORE_FS_OK &&
                 expanded.bytes() == "$PLAINROOT_PATH_TEST",
             "environment replacement was recursively expanded"))
    return false;

  if (!check(path::expand_environment("$PLAINROOT_PATH_EMPTY", expanded) ==
                     PLAINROOT_CORE_FS_OK && expanded && expanded.bytes().empty(),
             "empty environment value was not preserved") ||
      !check(path::resolve("$PLAINROOT_PATH_EMPTY", expanded) ==
                 PLAINROOT_CORE_FS_INVALID_ARGUMENT,
             "resolve accepted an empty final path"))
    return false;

  const auto base = (root / "base").native();
  if (!check(path::resolve("~./folder/../$PLAINROOT_PATH_TEST", expanded) ==
                     PLAINROOT_CORE_FS_OK &&
                 expanded.bytes() == (root / "notes.txt").native(),
             "home and environment resolve did not normalize") ||
      !check(path::absolute("../target", expanded, base) ==
                     PLAINROOT_CORE_FS_OK &&
                 expanded.bytes() == (root / "target").native(),
             "explicit-base absolute conversion failed") ||
      !check(path::absolute("target", expanded, "relative/base") ==
                 PLAINROOT_CORE_FS_INVALID_ARGUMENT,
             "relative base directory was accepted"))
    return false;

  const auto current_directory_expected =
      (std::filesystem::current_path() / "plainroot-path-current-dir")
          .lexically_normal()
          .native();
  if (!check(path::absolute("plainroot-path-current-dir", expanded) ==
                     PLAINROOT_CORE_FS_OK &&
                 expanded.bytes() == current_directory_expected,
             "implicit current-directory absolute conversion failed"))
    return false;

  if (!check(unsetenv("HOME") == 0 &&
                 path::expand_home("~./myfile.xx", expanded) ==
                     PLAINROOT_CORE_FS_HOME_UNAVAILABLE,
             "unset HOME did not report a distinct result"))
    return false;
  if (!check(setenv("HOME", "", 1) == 0 &&
                 path::expand_home("~", expanded) ==
                     PLAINROOT_CORE_FS_HOME_UNAVAILABLE,
             "empty HOME did not report a distinct result"))
    return false;

  return true;
}

bool test_filesystem_queries(const std::filesystem::path &root) {
  const auto regular = root / "regular.txt";
  const auto directory = root / "directory";
  const auto regular_link = root / "regular-link";
  const auto dangling_link = root / "dangling-link";
  const auto blocked_directory = root / "blocked-directory";
  {
    std::ofstream output(regular);
    output << "content";
  }
  std::error_code failure;
  std::filesystem::create_directory(directory, failure);
  if (!check(!failure, "could not create directory query fixture")) return false;
  std::filesystem::create_symlink(regular.filename(), regular_link, failure);
  if (!check(!failure, "could not create file symlink fixture")) return false;
  std::filesystem::create_symlink("missing-target", dangling_link, failure);
  if (!check(!failure, "could not create dangling symlink fixture")) return false;

  std::filesystem::create_directory(blocked_directory, failure);
  if (!check(!failure, "could not create permission query fixture")) return false;

  bool value = false;
  if (!check(path::exists(regular.native(), value) == PLAINROOT_CORE_FS_OK &&
                 value,
             "existing file was not found") ||
      !check(path::is_regular_file(regular.native(), value) ==
                     PLAINROOT_CORE_FS_OK &&
                 value,
             "regular-file query failed") ||
      !check(path::is_directory(directory.native(), value) ==
                     PLAINROOT_CORE_FS_OK &&
                 value,
             "directory query failed") ||
      !check(path::exists((root / "missing").native(), value) ==
                     PLAINROOT_CORE_FS_OK &&
                 !value,
             "missing path did not return false") ||
      !check(path::is_regular_file(regular_link.native(), value) ==
                     PLAINROOT_CORE_FS_OK &&
                 !value,
             "default regular-file query followed a symlink") ||
      !check(path::is_regular_file(regular_link.native(), value, true) ==
                     PLAINROOT_CORE_FS_OK &&
                 value,
             "regular-file query did not follow a symlink when requested") ||
      !check(path::exists(dangling_link.native(), value) ==
                     PLAINROOT_CORE_FS_OK &&
                 value,
             "dangling symlink entry was not reported as existing") ||
      !check(path::exists(dangling_link.native(), value, true) ==
                     PLAINROOT_CORE_FS_OK &&
                 !value,
             "following existence query accepted dangling symlink target") ||
      !check(path::is_directory((regular / "child").native(), value) ==
                     PLAINROOT_CORE_FS_OK &&
                 !value,
             "nondirectory parent did not produce false"))
    return false;

  if (geteuid() != 0) {
    const auto blocked_child = (blocked_directory / "child").native();
    if (!check(chmod(blocked_directory.c_str(), 0000) == 0,
               "could not restrict permission query fixture"))
      return false;
    int32_t native_error = 0;
    const Result permission_result =
        path::exists(blocked_child, value, false, &native_error);
    const bool restored = chmod(blocked_directory.c_str(), 0700) == 0;
    if (!check(restored, "could not restore permission query fixture"))
      return false;
    if (!check(permission_result == PLAINROOT_CORE_FS_PERMISSION_DENIED &&
                   native_error != 0,
               "permission failure was hidden as a missing path"))
      return false;
  }

  path::Path canonical;
  if (!check(path::canonical(regular_link.native(), canonical) ==
                     PLAINROOT_CORE_FS_OK &&
                 canonical.bytes() == std::filesystem::canonical(regular).native(),
             "canonical path did not resolve the symlink") ||
      !check(path::canonical((root / "absent").native(), canonical) ==
                 PLAINROOT_CORE_FS_NOT_FOUND,
             "canonical accepted a nonexistent target"))
    return false;
  return true;
}

}  // namespace

int main() {
  EnvironmentSnapshot environment;
  TemporaryDirectory temporary;
  if (!check(static_cast<bool>(temporary), "could not create temp directory"))
    return 1;
  if (!test_lexical_paths()) return 2;
  if (!test_expansion_and_resolution(temporary.value())) return 3;
  if (!test_filesystem_queries(temporary.value())) return 4;
  return 0;
}
