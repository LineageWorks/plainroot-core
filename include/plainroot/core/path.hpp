/**
 * @file
 * @brief C++ wrappers for Core paths and their conversions.
 */

#ifndef PLAINROOT_CORE_PATH_HPP
#define PLAINROOT_CORE_PATH_HPP

#include <plainroot/core/path.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>

namespace plainroot::core::path {

using Result = plainroot_core_fs_result_v1;

class Path {
 public:
  Path() = default;
  ~Path() { reset(); }
  Path(const Path &) = delete;
  Path &operator=(const Path &) = delete;

  Path(Path &&other) noexcept
      : handle_(std::exchange(other.handle_, nullptr)) {}

  Path &operator=(Path &&other) noexcept {
    if (this != &other) {
      reset();
      handle_ = std::exchange(other.handle_, nullptr);
    }
    return *this;
  }

  std::string_view bytes() const {
    if (handle_ == nullptr) return {};
    const size_t size = plainroot_core_path_size_v1(handle_);
    if (size == 0) return {};
    return {plainroot_core_path_data_v1(handle_), size};
  }

  explicit operator bool() const { return handle_ != nullptr; }

 private:
  void reset() {
    plainroot_core_path_release_v1(handle_);
    handle_ = nullptr;
  }

  plainroot_core_path *handle_ = nullptr;
  friend Result normalize(std::string_view, Path &);
  friend Result expand_home(std::string_view, Path &);
  friend Result expand_environment(std::string_view, Path &);
  friend Result absolute(std::string_view, Path &,
                         std::optional<std::string_view>, int32_t *);
  friend Result resolve(std::string_view, Path &,
                        std::optional<std::string_view>, int32_t *);
  friend Result canonical(std::string_view, Path &, int32_t *);
};

inline bool make_path(std::string_view value,
                      plainroot_core_fs_path_v1 &output) {
  if (value.empty() || value.find('\0') != std::string_view::npos)
    return false;
  output = {};
  output.struct_size = sizeof(output);
  output.data = value.data();
  output.size = value.size();
  return true;
}

inline Result is_absolute(std::string_view value, bool &output) {
  plainroot_core_fs_path_v1 path{};
  if (!make_path(value, path)) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  int result = 0;
  const auto status = plainroot_core_path_is_absolute_v1(&path, &result);
  if (status == PLAINROOT_CORE_FS_OK) output = result != 0;
  return status;
}

inline Result is_relative(std::string_view value, bool &output) {
  plainroot_core_fs_path_v1 path{};
  if (!make_path(value, path)) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  int result = 0;
  const auto status = plainroot_core_path_is_relative_v1(&path, &result);
  if (status == PLAINROOT_CORE_FS_OK) output = result != 0;
  return status;
}

inline Result normalize(std::string_view value, Path &output) {
  plainroot_core_fs_path_v1 path{};
  if (!make_path(value, path)) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  plainroot_core_path *result = nullptr;
  const auto status = plainroot_core_path_normalize_v1(&path, &result);
  if (status == PLAINROOT_CORE_FS_OK) {
    output.reset();
    output.handle_ = result;
  }
  return status;
}

inline Result expand_home(std::string_view value, Path &output) {
  plainroot_core_fs_path_v1 path{};
  if (!make_path(value, path)) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  plainroot_core_path *result = nullptr;
  const auto status = plainroot_core_path_expand_home_v1(&path, &result);
  if (status == PLAINROOT_CORE_FS_OK) {
    output.reset();
    output.handle_ = result;
  }
  return status;
}

inline Result expand_environment(std::string_view value, Path &output) {
  plainroot_core_fs_path_v1 path{};
  if (!make_path(value, path)) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  plainroot_core_path *result = nullptr;
  const auto status =
      plainroot_core_path_expand_environment_v1(&path, &result);
  if (status == PLAINROOT_CORE_FS_OK) {
    output.reset();
    output.handle_ = result;
  }
  return status;
}

inline Result absolute(std::string_view value, Path &output,
                       std::optional<std::string_view> base = std::nullopt,
                       int32_t *native_error = nullptr) {
  if (native_error != nullptr) *native_error = 0;
  plainroot_core_fs_path_v1 path{};
  plainroot_core_fs_path_v1 base_path{};
  if (!make_path(value, path) ||
      (base.has_value() && !make_path(*base, base_path)))
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  plainroot_core_fs_error_v1 error{};
  error.struct_size = sizeof(error);
  plainroot_core_path *result = nullptr;
  const auto status = plainroot_core_path_absolute_v1(
      &path, base.has_value() ? &base_path : nullptr, &result, &error);
  if (status == PLAINROOT_CORE_FS_OK) {
    output.reset();
    output.handle_ = result;
  }
  if (native_error != nullptr) *native_error = error.native_code;
  return status;
}

inline Result resolve(std::string_view value, Path &output,
                      std::optional<std::string_view> base = std::nullopt,
                      int32_t *native_error = nullptr) {
  if (native_error != nullptr) *native_error = 0;
  plainroot_core_fs_path_v1 path{};
  plainroot_core_fs_path_v1 base_path{};
  if (!make_path(value, path) ||
      (base.has_value() && !make_path(*base, base_path)))
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  plainroot_core_fs_error_v1 error{};
  error.struct_size = sizeof(error);
  plainroot_core_path *result = nullptr;
  const auto status = plainroot_core_path_resolve_v1(
      &path, base.has_value() ? &base_path : nullptr, &result, &error);
  if (status == PLAINROOT_CORE_FS_OK) {
    output.reset();
    output.handle_ = result;
  }
  if (native_error != nullptr) *native_error = error.native_code;
  return status;
}

inline Result canonical(std::string_view value, Path &output,
                        int32_t *native_error = nullptr) {
  if (native_error != nullptr) *native_error = 0;
  plainroot_core_fs_path_v1 path{};
  if (!make_path(value, path)) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  plainroot_core_fs_error_v1 error{};
  error.struct_size = sizeof(error);
  plainroot_core_path *result = nullptr;
  const auto status =
      plainroot_core_path_canonical_v1(&path, &result, &error);
  if (status == PLAINROOT_CORE_FS_OK) {
    output.reset();
    output.handle_ = result;
  }
  if (native_error != nullptr) *native_error = error.native_code;
  return status;
}

inline Result exists(std::string_view value, bool &output,
                     bool follow_symlinks = false,
                     int32_t *native_error = nullptr) {
  if (native_error != nullptr) *native_error = 0;
  plainroot_core_fs_path_v1 path{};
  if (!make_path(value, path)) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  plainroot_core_fs_error_v1 error{};
  error.struct_size = sizeof(error);
  int result = 0;
  const auto status = plainroot_core_path_exists_v1(
      &path, follow_symlinks ? PLAINROOT_CORE_PATH_FOLLOW_SYMLINKS : 0,
      &result, &error);
  if (status == PLAINROOT_CORE_FS_OK) output = result != 0;
  if (native_error != nullptr) *native_error = error.native_code;
  return status;
}

inline Result is_directory(std::string_view value, bool &output,
                           bool follow_symlinks = false,
                           int32_t *native_error = nullptr) {
  if (native_error != nullptr) *native_error = 0;
  plainroot_core_fs_path_v1 path{};
  if (!make_path(value, path)) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  plainroot_core_fs_error_v1 error{};
  error.struct_size = sizeof(error);
  int result = 0;
  const auto status = plainroot_core_path_is_directory_v1(
      &path, follow_symlinks ? PLAINROOT_CORE_PATH_FOLLOW_SYMLINKS : 0,
      &result, &error);
  if (status == PLAINROOT_CORE_FS_OK) output = result != 0;
  if (native_error != nullptr) *native_error = error.native_code;
  return status;
}

inline Result is_regular_file(std::string_view value, bool &output,
                              bool follow_symlinks = false,
                              int32_t *native_error = nullptr) {
  if (native_error != nullptr) *native_error = 0;
  plainroot_core_fs_path_v1 path{};
  if (!make_path(value, path)) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  plainroot_core_fs_error_v1 error{};
  error.struct_size = sizeof(error);
  int result = 0;
  const auto status = plainroot_core_path_is_regular_file_v1(
      &path, follow_symlinks ? PLAINROOT_CORE_PATH_FOLLOW_SYMLINKS : 0,
      &result, &error);
  if (status == PLAINROOT_CORE_FS_OK) output = result != 0;
  if (native_error != nullptr) *native_error = error.native_code;
  return status;
}

}  // namespace plainroot::core::path

#endif
