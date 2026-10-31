#include <plainroot/core/path.h>

#include "filesystem_internal.hpp"

#include <cstdlib>
#include <filesystem>
#include <memory>
#include <new>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

struct plainroot_core_path {
  std::string bytes;
};

namespace {

using plainroot::core::filesystem::detail::clear_error_output;
using plainroot::core::filesystem::detail::result_from_errno;
using plainroot::core::filesystem::detail::set_error;
using plainroot::core::filesystem::detail::valid_error_output;
using plainroot::core::filesystem::detail::valid_path;
using plainroot::core::filesystem::detail::valid_size;

plainroot_core_fs_result_v1 exception_result() {
  try {
    throw;
  } catch (const std::bad_alloc &) {
    return PLAINROOT_CORE_FS_OUT_OF_MEMORY;
  } catch (...) {
    return PLAINROOT_CORE_FS_IO_ERROR;
  }
}

bool absolute_path(std::string_view path) {
  return !path.empty() && path.front() == '/';
}

bool variable_start(char value) {
  return (value >= 'A' && value <= 'Z') ||
         (value >= 'a' && value <= 'z') || value == '_';
}

bool variable_continue(char value) {
  return variable_start(value) || (value >= '0' && value <= '9');
}

bool valid_variable_name(std::string_view name) {
  if (name.empty() || !variable_start(name.front())) return false;
  for (size_t i = 1; i < name.size(); ++i) {
    if (!variable_continue(name[i])) return false;
  }
  return true;
}

bool has_home_prefix(std::string_view path) {
  return path == "~" || path.starts_with("~/") ||
         path.starts_with("~./");
}

plainroot_core_fs_result_v1 expand_home_bytes(std::string_view input,
                                               std::string &output) {
  if (!has_home_prefix(input)) {
    output.assign(input);
    return PLAINROOT_CORE_FS_OK;
  }

  const char *home_value = std::getenv("HOME");
  if (home_value == nullptr || home_value[0] == '\0')
    return PLAINROOT_CORE_FS_HOME_UNAVAILABLE;

  output.assign(home_value);
  if (input.starts_with("~./")) {
    output.append("/.");
    output.append(input.substr(2));
  } else {
    output.append(input.substr(1));
  }
  return PLAINROOT_CORE_FS_OK;
}

plainroot_core_fs_result_v1 expand_environment_bytes(
    std::string_view input, std::string &output) {
  output.clear();
  output.reserve(input.size());

  size_t cursor = 0;
  while (cursor < input.size()) {
    if (input[cursor] != '$' || cursor + 1 >= input.size()) {
      output.push_back(input[cursor++]);
      continue;
    }

    size_t name_start = cursor + 1;
    size_t name_end = name_start;
    if (input[name_start] == '{') {
      name_start++;
      name_end = input.find('}', name_start);
      if (name_end == std::string_view::npos)
        return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
      const std::string_view name = input.substr(name_start,
                                                 name_end - name_start);
      if (!valid_variable_name(name))
        return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
      const std::string owned_name(name);
      const char *value = std::getenv(owned_name.c_str());
      if (value == nullptr)
        return PLAINROOT_CORE_FS_ENVIRONMENT_VARIABLE_UNSET;
      output.append(value);
      cursor = name_end + 1;
      continue;
    }

    if (!variable_start(input[name_start])) {
      output.push_back(input[cursor++]);
      continue;
    }
    name_end++;
    while (name_end < input.size() && variable_continue(input[name_end]))
      name_end++;
    const std::string owned_name(input.substr(name_start,
                                              name_end - name_start));
    const char *value = std::getenv(owned_name.c_str());
    if (value == nullptr)
      return PLAINROOT_CORE_FS_ENVIRONMENT_VARIABLE_UNSET;
    output.append(value);
    cursor = name_end;
  }
  return PLAINROOT_CORE_FS_OK;
}

plainroot_core_fs_result_v1 make_owned_path(
    std::string bytes, plainroot_core_path **output) {
  auto value = std::make_unique<plainroot_core_path>();
  value->bytes = std::move(bytes);
  *output = value.release();
  return PLAINROOT_CORE_FS_OK;
}

plainroot_core_fs_result_v1 normalize_bytes(std::string_view input,
                                              std::string &output) {
  if (input.empty()) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  output = std::filesystem::path(std::string(input)).lexically_normal().native();
  return PLAINROOT_CORE_FS_OK;
}

plainroot_core_fs_result_v1 absolute_bytes(
    std::string_view input, const plainroot_core_fs_path_v1 *base,
    std::string &output, plainroot_core_fs_error_v1 *error) {
  if (input.empty()) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;

  std::filesystem::path base_path;
  if (base != nullptr) {
    if (!valid_path(base)) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
    const std::string base_bytes(base->data, base->size);
    if (!absolute_path(base_bytes)) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
    base_path = std::filesystem::path(base_bytes);
  } else if (!absolute_path(input)) {
    std::error_code failure;
    base_path = std::filesystem::current_path(failure);
    if (failure) {
      set_error(error, failure.value());
      return result_from_errno(failure.value());
    }
  }

  const std::filesystem::path input_path{std::string(input)};
  if (input_path.is_absolute()) {
    output = input_path.lexically_normal().native();
  } else {
    output = (base_path / input_path).lexically_normal().native();
  }
  return PLAINROOT_CORE_FS_OK;
}

plainroot_core_fs_result_v1 resolve_bytes(
    std::string_view input, const plainroot_core_fs_path_v1 *base,
    std::string &output, plainroot_core_fs_error_v1 *error) {
  if (base != nullptr) {
    if (!valid_path(base) ||
        !absolute_path(std::string_view(base->data, base->size)))
      return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  }

  std::string expanded;
  size_t env_start = 0;
  if (has_home_prefix(input)) {
    const char *home_value = std::getenv("HOME");
    if (home_value == nullptr || home_value[0] == '\0')
      return PLAINROOT_CORE_FS_HOME_UNAVAILABLE;
    expanded.assign(home_value);
    if (input.starts_with("~./")) {
      expanded.append("/.");
      env_start = 2;
    } else if (input == "~") {
      env_start = input.size();
    } else {
      env_start = 1;
    }
  }

  const std::string_view remaining =
      env_start == 0 ? input : input.substr(env_start);
  std::string expanded_tail;
  const auto expansion_result =
      expand_environment_bytes(remaining, expanded_tail);
  if (expansion_result != PLAINROOT_CORE_FS_OK) return expansion_result;
  if (env_start == 0) {
    expanded = std::move(expanded_tail);
  } else {
    expanded.append(expanded_tail);
  }
  if (expanded.empty()) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  return absolute_bytes(expanded, base, output, error);
}

plainroot_core_fs_result_v1 transform_path(
    const plainroot_core_fs_path_v1 *path, plainroot_core_path **output,
    plainroot_core_fs_result_v1 (*transform)(std::string_view,
                                             std::string &)) {
  if (output != nullptr) *output = nullptr;
  if (!valid_path(path) || output == nullptr)
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  try {
    std::string transformed;
    const auto result = transform(std::string_view(path->data, path->size),
                                  transformed);
    if (result != PLAINROOT_CORE_FS_OK) return result;
    return make_owned_path(std::move(transformed), output);
  } catch (...) {
    return exception_result();
  }
}

using Predicate = bool (*)(plainroot_core_fs_entry_kind_v1);

plainroot_core_fs_result_v1 path_predicate(
    const plainroot_core_fs_path_v1 *path, uint32_t flags, int *output,
    plainroot_core_fs_error_v1 *error, Predicate predicate,
    bool entry_exists) {
  clear_error_output(error);
  constexpr uint32_t known_flags = PLAINROOT_CORE_PATH_FOLLOW_SYMLINKS;
  if (!valid_path(path) || output == nullptr || (flags & ~known_flags) != 0 ||
      !valid_error_output(error))
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;

  plainroot_core_fs_metadata_v1 metadata{};
  metadata.struct_size = sizeof(metadata);
  plainroot_core_fs_error_v1 stat_error{};
  stat_error.struct_size = sizeof(stat_error);
  const uint32_t stat_flags =
      (flags & PLAINROOT_CORE_PATH_FOLLOW_SYMLINKS) != 0
          ? PLAINROOT_CORE_FS_STAT_FOLLOW_SYMLINKS
          : 0;
  const auto result =
      plainroot_core_fs_stat_v1(path, stat_flags, &metadata, &stat_error);
  if (result == PLAINROOT_CORE_FS_NOT_FOUND ||
      result == PLAINROOT_CORE_FS_NOT_DIRECTORY) {
    *output = 0;
    return PLAINROOT_CORE_FS_OK;
  }
  if (result != PLAINROOT_CORE_FS_OK) {
    set_error(error, stat_error.native_code);
    return result;
  }

  *output = entry_exists ? 1 : (predicate(metadata.kind) ? 1 : 0);
  return PLAINROOT_CORE_FS_OK;
}

plainroot_core_fs_result_v1 transform_home(std::string_view input,
                                           std::string &output) {
  return expand_home_bytes(input, output);
}

plainroot_core_fs_result_v1 transform_environment(std::string_view input,
                                                  std::string &output) {
  return expand_environment_bytes(input, output);
}

bool is_directory_kind(plainroot_core_fs_entry_kind_v1 kind) {
  return kind == PLAINROOT_CORE_FS_ENTRY_DIRECTORY;
}

bool is_regular_file_kind(plainroot_core_fs_entry_kind_v1 kind) {
  return kind == PLAINROOT_CORE_FS_ENTRY_REGULAR_FILE;
}

}  // namespace

extern "C" plainroot_core_fs_result_v1
plainroot_core_path_is_absolute_v1(const plainroot_core_fs_path_v1 *path,
                                   int *output) {
  if (!valid_path(path) || output == nullptr)
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  *output = absolute_path(std::string_view(path->data, path->size)) ? 1 : 0;
  return PLAINROOT_CORE_FS_OK;
}

extern "C" plainroot_core_fs_result_v1
plainroot_core_path_is_relative_v1(const plainroot_core_fs_path_v1 *path,
                                   int *output) {
  if (!valid_path(path) || output == nullptr)
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  *output = absolute_path(std::string_view(path->data, path->size)) ? 0 : 1;
  return PLAINROOT_CORE_FS_OK;
}

extern "C" plainroot_core_fs_result_v1
plainroot_core_path_normalize_v1(const plainroot_core_fs_path_v1 *path,
                                 plainroot_core_path **output) {
  if (output != nullptr) *output = nullptr;
  if (!valid_path(path) || output == nullptr)
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  try {
    std::string normalized;
    const auto result =
        normalize_bytes(std::string_view(path->data, path->size), normalized);
    if (result != PLAINROOT_CORE_FS_OK) return result;
    return make_owned_path(std::move(normalized), output);
  } catch (...) {
    return exception_result();
  }
}

extern "C" plainroot_core_fs_result_v1
plainroot_core_path_expand_home_v1(const plainroot_core_fs_path_v1 *path,
                                   plainroot_core_path **output) {
  return transform_path(path, output, transform_home);
}

extern "C" plainroot_core_fs_result_v1
plainroot_core_path_expand_environment_v1(
    const plainroot_core_fs_path_v1 *path, plainroot_core_path **output) {
  return transform_path(path, output, transform_environment);
}

extern "C" plainroot_core_fs_result_v1 plainroot_core_path_absolute_v1(
    const plainroot_core_fs_path_v1 *path,
    const plainroot_core_fs_path_v1 *base, plainroot_core_path **output,
    plainroot_core_fs_error_v1 *error) {
  clear_error_output(error);
  if (output != nullptr) *output = nullptr;
  if (!valid_path(path) || output == nullptr ||
      (base != nullptr && !valid_path(base)) || !valid_error_output(error))
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  try {
    std::string absolute;
    const auto result = absolute_bytes(
        std::string_view(path->data, path->size), base, absolute, error);
    if (result != PLAINROOT_CORE_FS_OK) return result;
    return make_owned_path(std::move(absolute), output);
  } catch (...) {
    return exception_result();
  }
}

extern "C" plainroot_core_fs_result_v1 plainroot_core_path_resolve_v1(
    const plainroot_core_fs_path_v1 *path,
    const plainroot_core_fs_path_v1 *base, plainroot_core_path **output,
    plainroot_core_fs_error_v1 *error) {
  clear_error_output(error);
  if (output != nullptr) *output = nullptr;
  if (!valid_path(path) || output == nullptr ||
      (base != nullptr && !valid_path(base)) || !valid_error_output(error))
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  try {
    std::string resolved;
    const auto result = resolve_bytes(
        std::string_view(path->data, path->size), base, resolved, error);
    if (result != PLAINROOT_CORE_FS_OK) return result;
    return make_owned_path(std::move(resolved), output);
  } catch (...) {
    return exception_result();
  }
}

extern "C" plainroot_core_fs_result_v1 plainroot_core_path_canonical_v1(
    const plainroot_core_fs_path_v1 *path, plainroot_core_path **output,
    plainroot_core_fs_error_v1 *error) {
  clear_error_output(error);
  if (output != nullptr) *output = nullptr;
  if (!valid_path(path) || output == nullptr || !valid_error_output(error))
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  try {
    std::error_code failure;
    const std::filesystem::path canonical = std::filesystem::canonical(
        std::filesystem::path(std::string(path->data, path->size)), failure);
    if (failure) {
      set_error(error, failure.value());
      return result_from_errno(failure.value());
    }
    return make_owned_path(canonical.native(), output);
  } catch (...) {
    return exception_result();
  }
}

extern "C" plainroot_core_fs_result_v1 plainroot_core_path_exists_v1(
    const plainroot_core_fs_path_v1 *path, uint32_t flags, int *output,
    plainroot_core_fs_error_v1 *error) {
  return path_predicate(path, flags, output, error, nullptr, true);
}

extern "C" plainroot_core_fs_result_v1
plainroot_core_path_is_directory_v1(
    const plainroot_core_fs_path_v1 *path, uint32_t flags, int *output,
    plainroot_core_fs_error_v1 *error) {
  return path_predicate(path, flags, output, error, is_directory_kind, false);
}

extern "C" plainroot_core_fs_result_v1
plainroot_core_path_is_regular_file_v1(
    const plainroot_core_fs_path_v1 *path, uint32_t flags, int *output,
    plainroot_core_fs_error_v1 *error) {
  return path_predicate(path, flags, output, error, is_regular_file_kind,
                        false);
}

extern "C" const char *plainroot_core_path_data_v1(
    const plainroot_core_path *path) {
  return path == nullptr ? nullptr : path->bytes.data();
}

extern "C" size_t plainroot_core_path_size_v1(
    const plainroot_core_path *path) {
  return path == nullptr ? 0 : path->bytes.size();
}

extern "C" void plainroot_core_path_release_v1(
    plainroot_core_path *path) {
  delete path;
}
