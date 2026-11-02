#include "filesystem_async_internal.hpp"

#include <algorithm>
#include <limits>
#include <new>
#include <system_error>
#include <utility>

namespace {

using namespace plainroot::core::filesystem::async_detail;
using plainroot::core::filesystem::detail::valid_path;
using plainroot::core::filesystem::detail::valid_size;

constexpr uint64_t kDirectoryEntryReservation = 512;

plainroot_core_fs_result_v1 result_from_exception() {
  try {
    throw;
  } catch (const std::bad_alloc&) {
    return PLAINROOT_CORE_FS_OUT_OF_MEMORY;
  } catch (const std::system_error& error) {
    return plainroot::core::filesystem::detail::result_from_errno(
        error.code().value());
  } catch (...) {
    return PLAINROOT_CORE_FS_IO_ERROR;
  }
}

bool add_reservation(uint64_t left, uint64_t right, uint64_t& output) {
  if (right > std::numeric_limits<uint64_t>::max() - left) return false;
  output = left + right;
  return true;
}

plainroot_core_fs_result_v1 copy_path(
    const plainroot_core_fs_path_v1* path,
    plainroot_core_fs_async_request* request) {
  if (!valid_path(path) ||
      path->size > PLAINROOT_CORE_FS_ASYNC_MAX_PATH_BYTES)
    return path != nullptr && valid_path(path) ? PLAINROOT_CORE_FS_TOO_LARGE
                                               : PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  request->path.assign(path->data, path->size);
  return PLAINROOT_CORE_FS_OK;
}

plainroot_core_fs_result_v1 submit(
    plainroot_core_fs_async_executor* executor,
    plainroot_core_fs_async_request* request, uint64_t payload_reservation,
    plainroot_core_fs_async_request** output) {
  if (output == nullptr) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  *output = nullptr;
  if (executor == nullptr || executor->state == nullptr)
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;

  uint64_t reservation = 0;
  if (!add_reservation(static_cast<uint64_t>(request->path.size()),
                       payload_reservation, reservation))
    return PLAINROOT_CORE_FS_TOO_LARGE;
  std::unique_ptr<plainroot_core_fs_async_request> owned(request);
  return submit_request(executor, std::move(owned), reservation, output);
}

plainroot_core_fs_result_v1 submit_read(
    plainroot_core_fs_async_executor* executor,
    const plainroot_core_fs_path_v1* path,
    const plainroot_core_fs_read_options_v1* options,
    plainroot_core_fs_async_completion_fn_v1 completion, void* user_data,
    plainroot_core_fs_async_request** output, bool utf8) {
  if (output == nullptr) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  *output = nullptr;
  if (executor == nullptr || executor->state == nullptr || options == nullptr ||
      !valid_size(options->struct_size, sizeof(*options)) || options->flags != 0)
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;

  try {
    auto request = std::make_unique<plainroot_core_fs_async_request>();
    const auto path_result = copy_path(path, request.get());
    if (path_result != PLAINROOT_CORE_FS_OK) return path_result;
    request->operation = utf8 ? Operation::ReadUtf8 : Operation::ReadBytes;
    request->read_options = *options;
    if (request->read_options.maximum_bytes == 0)
      request->read_options.maximum_bytes =
          std::min(static_cast<uint64_t>(PLAINROOT_CORE_FS_DEFAULT_MAX_READ_BYTES),
                   executor->state->maximum_request_bytes);
    request->completion = completion;
    request->user_data = user_data;
    const uint64_t limit = request->read_options.maximum_bytes;
    if (limit > executor->state->maximum_request_bytes ||
        limit > std::numeric_limits<size_t>::max())
      return PLAINROOT_CORE_FS_TOO_LARGE;
    return submit(executor, request.release(), limit, output);
  } catch (...) {
    return result_from_exception();
  }
}

bool valid_write_options(const plainroot_core_fs_write_options_v1* options) {
  constexpr uint32_t known_flags =
      PLAINROOT_CORE_FS_WRITE_CREATE_PARENTS |
      PLAINROOT_CORE_FS_WRITE_PRESERVE_PERMISSIONS |
      PLAINROOT_CORE_FS_WRITE_DURABLE |
      PLAINROOT_CORE_FS_WRITE_REPLACE_SYMLINK;
  return options != nullptr && valid_size(options->struct_size, sizeof(*options)) &&
         (options->flags & ~known_flags) == 0 &&
         (options->file_mode & ~0777u) == 0;
}

plainroot_core_fs_result_v1 submit_write(
    plainroot_core_fs_async_executor* executor,
    const plainroot_core_fs_path_v1* path, const void* data, size_t size,
    const plainroot_core_fs_write_options_v1* options,
    plainroot_core_fs_async_completion_fn_v1 completion, void* user_data,
    plainroot_core_fs_async_request** output, bool utf8) {
  if (output == nullptr) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  *output = nullptr;
  if (executor == nullptr || executor->state == nullptr ||
      (data == nullptr && size != 0) || !valid_write_options(options))
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  if (size > executor->state->maximum_request_bytes)
    return PLAINROOT_CORE_FS_TOO_LARGE;

  try {
    auto request = std::make_unique<plainroot_core_fs_async_request>();
    const auto path_result = copy_path(path, request.get());
    if (path_result != PLAINROOT_CORE_FS_OK) return path_result;
    request->operation = utf8 ? Operation::WriteUtf8 : Operation::WriteBytes;
    request->write_options = *options;
    request->completion = completion;
    request->user_data = user_data;
    if (size != 0) {
      const auto* bytes = static_cast<const uint8_t*>(data);
      request->input.assign(bytes, bytes + size);
    }
    return submit(executor, request.release(), size, output);
  } catch (...) {
    return result_from_exception();
  }
}


}  // namespace

namespace plainroot::core::filesystem::async_detail {

void release_request_budget(plainroot_core_fs_async_request* request) {
  std::shared_ptr<State> state;
  uint64_t bytes = 0;
  {
    std::lock_guard lock(request->mutex);
    if (!request->budget_reserved) return;
    request->budget_reserved = false;
    bytes = request->reserved_bytes;
    state = request->executor;
  }
  if (state != nullptr && bytes != 0) {
    std::lock_guard lock(state->mutex);
    state->pending_bytes -= bytes;
  }
}

void release_request_budget_if_empty(
    plainroot_core_fs_async_request* request) {
  std::shared_ptr<State> state;
  uint64_t bytes = 0;
  {
    std::lock_guard lock(request->mutex);
    if (request->buffer != nullptr || request->listing != nullptr ||
        !request->budget_reserved)
      return;
    request->budget_reserved = false;
    bytes = request->reserved_bytes;
    state = request->executor;
  }
  if (state != nullptr && bytes != 0) {
    std::lock_guard lock(state->mutex);
    state->pending_bytes -= bytes;
  }
}

}  // namespace plainroot::core::filesystem::async_detail

extern "C" plainroot_core_fs_result_v1
plainroot_core_fs_async_request_get_status_v1(
    const plainroot_core_fs_async_request* request,
    plainroot_core_fs_async_request_state_v1* output_state,
    plainroot_core_fs_result_v1* output_result, int32_t* native_code) {
  if (request == nullptr) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  std::lock_guard lock(request->mutex);
  if (output_state != nullptr) *output_state = request->state;
  if (output_result != nullptr)
    *output_result = request->state == PLAINROOT_CORE_FS_ASYNC_COMPLETED
                         ? request->result
                         : PLAINROOT_CORE_FS_NOT_READY;
  if (native_code != nullptr)
    *native_code = request->state == PLAINROOT_CORE_FS_ASYNC_COMPLETED
                       ? request->native_error
                       : 0;
  return PLAINROOT_CORE_FS_OK;
}

extern "C" void plainroot_core_fs_async_request_retain_v1(
    plainroot_core_fs_async_request* request) {
  if (request != nullptr)
    plainroot::core::filesystem::async_detail::retain(request);
}

extern "C" void plainroot_core_fs_async_request_release_v1(
    plainroot_core_fs_async_request* request) {
  plainroot::core::filesystem::async_detail::release(request);
}

extern "C" plainroot_core_fs_result_v1
plainroot_core_fs_async_request_cancel_v1(
    plainroot_core_fs_async_request* request) {
  if (request == nullptr) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  auto state = request->executor;
  if (state == nullptr) return PLAINROOT_CORE_FS_TOO_LATE;
  bool should_wake = false;
  {
    std::lock_guard lock(state->mutex);
    std::lock_guard request_lock(request->mutex);
    if (request->state == PLAINROOT_CORE_FS_ASYNC_COMPLETED ||
        request->state == PLAINROOT_CORE_FS_ASYNC_COMMITTING)
      return PLAINROOT_CORE_FS_TOO_LATE;
    request->cancellation_requested = true;
    if (request->state == PLAINROOT_CORE_FS_ASYNC_QUEUED) {
      const auto found =
          std::find(state->queued.begin(), state->queued.end(), request);
      if (found == state->queued.end()) return PLAINROOT_CORE_FS_BUSY;
      state->queued.erase(found);
      request->result = PLAINROOT_CORE_FS_CANCELLED;
      request->native_error = 0;
      request->state = PLAINROOT_CORE_FS_ASYNC_COMPLETED;
      std::string{}.swap(request->path);
      std::vector<uint8_t>{}.swap(request->input);
      should_wake = append_completion_locked(state.get(), request);
    }
  }
  notify_wakeup(state.get(), should_wake);
  return PLAINROOT_CORE_FS_OK;
}

extern "C" plainroot_core_fs_result_v1
plainroot_core_fs_async_request_take_buffer_v1(
    plainroot_core_fs_async_request* request,
    plainroot_core_fs_buffer** output) {
  if (output != nullptr) *output = nullptr;
  if (request == nullptr || output == nullptr)
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  {
    std::lock_guard lock(request->mutex);
    if (request->state != PLAINROOT_CORE_FS_ASYNC_COMPLETED)
      return PLAINROOT_CORE_FS_NOT_READY;
    if (request->operation !=
            plainroot::core::filesystem::async_detail::Operation::ReadBytes &&
        request->operation !=
            plainroot::core::filesystem::async_detail::Operation::ReadUtf8)
      return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
    if (request->result != PLAINROOT_CORE_FS_OK) return request->result;
    if (request->buffer == nullptr)
      return PLAINROOT_CORE_FS_ALREADY_CONSUMED;
    *output = std::exchange(request->buffer, nullptr);
  }
  plainroot::core::filesystem::async_detail::release_request_budget_if_empty(
      request);
  return PLAINROOT_CORE_FS_OK;
}

extern "C" plainroot_core_fs_result_v1
plainroot_core_fs_async_request_get_metadata_v1(
    const plainroot_core_fs_async_request* request,
    plainroot_core_fs_metadata_v1* output) {
  if (request == nullptr || output == nullptr ||
      !valid_size(output->struct_size, sizeof(*output)))
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  std::lock_guard lock(request->mutex);
  if (request->state != PLAINROOT_CORE_FS_ASYNC_COMPLETED)
    return PLAINROOT_CORE_FS_NOT_READY;
  if (request->operation !=
      plainroot::core::filesystem::async_detail::Operation::Stat)
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  if (request->result != PLAINROOT_CORE_FS_OK) return request->result;
  *output = request->metadata;
  return PLAINROOT_CORE_FS_OK;
}

extern "C" plainroot_core_fs_result_v1
plainroot_core_fs_async_request_take_listing_v1(
    plainroot_core_fs_async_request* request,
    plainroot_core_fs_listing** output) {
  if (output != nullptr) *output = nullptr;
  if (request == nullptr || output == nullptr)
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  {
    std::lock_guard lock(request->mutex);
    if (request->state != PLAINROOT_CORE_FS_ASYNC_COMPLETED)
      return PLAINROOT_CORE_FS_NOT_READY;
    if (request->operation !=
        plainroot::core::filesystem::async_detail::Operation::List)
      return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
    if (request->result != PLAINROOT_CORE_FS_OK) return request->result;
    if (request->listing == nullptr)
      return PLAINROOT_CORE_FS_ALREADY_CONSUMED;
    *output = std::exchange(request->listing, nullptr);
  }
  plainroot::core::filesystem::async_detail::release_request_budget_if_empty(
      request);
  return PLAINROOT_CORE_FS_OK;
}

extern "C" plainroot_core_fs_result_v1 plainroot_core_fs_async_read_bytes_v1(
    plainroot_core_fs_async_executor* executor,
    const plainroot_core_fs_path_v1* path,
    const plainroot_core_fs_read_options_v1* options,
    plainroot_core_fs_async_completion_fn_v1 completion, void* user_data,
    plainroot_core_fs_async_request** output) {
  return submit_read(executor, path, options, completion, user_data, output,
                     false);
}

extern "C" plainroot_core_fs_result_v1 plainroot_core_fs_async_read_utf8_v1(
    plainroot_core_fs_async_executor* executor,
    const plainroot_core_fs_path_v1* path,
    const plainroot_core_fs_read_options_v1* options,
    plainroot_core_fs_async_completion_fn_v1 completion, void* user_data,
    plainroot_core_fs_async_request** output) {
  return submit_read(executor, path, options, completion, user_data, output,
                     true);
}

extern "C" plainroot_core_fs_result_v1 plainroot_core_fs_async_write_bytes_v1(
    plainroot_core_fs_async_executor* executor,
    const plainroot_core_fs_path_v1* path, const void* data, size_t size,
    const plainroot_core_fs_write_options_v1* options,
    plainroot_core_fs_async_completion_fn_v1 completion, void* user_data,
    plainroot_core_fs_async_request** output) {
  return submit_write(executor, path, data, size, options, completion,
                      user_data, output, false);
}

extern "C" plainroot_core_fs_result_v1 plainroot_core_fs_async_write_utf8_v1(
    plainroot_core_fs_async_executor* executor,
    const plainroot_core_fs_path_v1* path, const char* text, size_t size,
    const plainroot_core_fs_write_options_v1* options,
    plainroot_core_fs_async_completion_fn_v1 completion, void* user_data,
    plainroot_core_fs_async_request** output) {
  return submit_write(executor, path, text, size, options, completion,
                      user_data, output, true);
}

extern "C" plainroot_core_fs_result_v1 plainroot_core_fs_async_stat_v1(
    plainroot_core_fs_async_executor* executor,
    const plainroot_core_fs_path_v1* path, uint32_t flags,
    plainroot_core_fs_async_completion_fn_v1 completion, void* user_data,
    plainroot_core_fs_async_request** output) {
  if (output == nullptr) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  *output = nullptr;
  if (executor == nullptr || executor->state == nullptr ||
      (flags & ~PLAINROOT_CORE_FS_STAT_FOLLOW_SYMLINKS) != 0)
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  try {
    auto request = std::make_unique<plainroot_core_fs_async_request>();
    const auto path_result = copy_path(path, request.get());
    if (path_result != PLAINROOT_CORE_FS_OK) return path_result;
    request->operation = Operation::Stat;
    request->stat_flags = flags;
    request->completion = completion;
    request->user_data = user_data;
    return submit(executor, request.release(), sizeof(plainroot_core_fs_metadata_v1),
                  output);
  } catch (...) {
    return result_from_exception();
  }
}

extern "C" plainroot_core_fs_result_v1
plainroot_core_fs_async_list_directory_v1(
    plainroot_core_fs_async_executor* executor,
    const plainroot_core_fs_path_v1* path,
    plainroot_core_fs_async_completion_fn_v1 completion, void* user_data,
    plainroot_core_fs_async_request** output) {
  if (output == nullptr) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  *output = nullptr;
  if (executor == nullptr || executor->state == nullptr)
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  try {
    auto request = std::make_unique<plainroot_core_fs_async_request>();
    const auto path_result = copy_path(path, request.get());
    if (path_result != PLAINROOT_CORE_FS_OK) return path_result;
    request->operation = Operation::List;
    request->maximum_directory_entries =
        executor->state->maximum_directory_entries;
    request->completion = completion;
    request->user_data = user_data;
    const uint64_t entries_reservation =
        static_cast<uint64_t>(request->maximum_directory_entries) *
        kDirectoryEntryReservation;
    return submit(executor, request.release(), entries_reservation, output);
  } catch (...) {
    return result_from_exception();
  }
}

extern "C" plainroot_core_fs_result_v1
plainroot_core_fs_async_create_directory_v1(
    plainroot_core_fs_async_executor* executor,
    const plainroot_core_fs_path_v1* path,
    plainroot_core_fs_async_completion_fn_v1 completion, void* user_data,
    plainroot_core_fs_async_request** output) {
  if (output == nullptr) return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  *output = nullptr;
  if (executor == nullptr || executor->state == nullptr)
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  try {
    auto request = std::make_unique<plainroot_core_fs_async_request>();
    const auto path_result = copy_path(path, request.get());
    if (path_result != PLAINROOT_CORE_FS_OK) return path_result;
    request->operation = Operation::CreateDirectory;
    request->completion = completion;
    request->user_data = user_data;
    return submit(executor, request.release(), 0, output);
  } catch (...) {
    return result_from_exception();
  }
}
