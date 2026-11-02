#include "filesystem_async_internal.hpp"

#include <cerrno>
#include <cstdint>
#include <unistd.h>

namespace {

using plainroot::core::filesystem::async_detail::Operation;
using plainroot::core::filesystem::async_detail::State;
using plainroot::core::filesystem::detail::OperationControl;

bool request_cancelled(void *opaque) {
  auto *request = static_cast<plainroot_core_fs_async_request *>(opaque);
  std::lock_guard lock(request->mutex);
  return request->cancellation_requested;
}

bool request_begin_commit(void *opaque) {
  auto *request = static_cast<plainroot_core_fs_async_request *>(opaque);
  std::lock_guard lock(request->mutex);
  if (request->cancellation_requested ||
      request->state == PLAINROOT_CORE_FS_ASYNC_COMPLETED)
    return false;
  request->state = PLAINROOT_CORE_FS_ASYNC_COMMITTING;
  return true;
}

void discard_outputs(plainroot_core_fs_async_request *request) {
  plainroot_core_fs_buffer_release_v1(request->buffer);
  request->buffer = nullptr;
  plainroot_core_fs_listing_release_v1(request->listing);
  request->listing = nullptr;
}

plainroot_core_fs_result_v1 perform_request(
    plainroot_core_fs_async_request *request,
    plainroot_core_fs_error_v1 *error) {
  plainroot_core_fs_path_v1 path{};
  path.struct_size = sizeof(path);
  path.data = request->path.data();
  path.size = request->path.size();
  const OperationControl control{
      request, request_cancelled, request_begin_commit,
      request->test_commit_checkpoint_user_data,
      request->test_commit_checkpoint};
  using plainroot::core::filesystem::detail::read_file_controlled;
  using plainroot::core::filesystem::detail::write_file_controlled;
  using plainroot::core::filesystem::detail::list_directory_controlled;

  switch (request->operation) {
    case Operation::ReadBytes:
      return read_file_controlled(&path, &request->read_options,
                                  &request->buffer, error, false, &control);
    case Operation::ReadUtf8:
      return read_file_controlled(&path, &request->read_options,
                                  &request->buffer, error, true, &control);
    case Operation::WriteBytes:
      return write_file_controlled(&path, request->input.data(),
                                   request->input.size(),
                                   &request->write_options, error, false,
                                   &control);
    case Operation::WriteUtf8:
      return write_file_controlled(&path, request->input.data(),
                                   request->input.size(),
                                   &request->write_options, error, true,
                                   &control);
    case Operation::Stat:
      if (request_cancelled(request)) return PLAINROOT_CORE_FS_CANCELLED;
      request->metadata.struct_size = sizeof(request->metadata);
      return plainroot_core_fs_stat_v1(&path, request->stat_flags,
                                       &request->metadata, error);
    case Operation::List:
      return list_directory_controlled(
          &path, &request->listing, error,
          request->maximum_directory_entries, &control);
    case Operation::CreateDirectory:
      if (!request_begin_commit(request)) return PLAINROOT_CORE_FS_CANCELLED;
      return plainroot_core_fs_create_directory_v1(&path, error);
  }
  return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
}

}  // namespace

plainroot_core_fs_async_request::~plainroot_core_fs_async_request() {
  plainroot::core::filesystem::async_detail::release_request_budget(this);
  plainroot_core_fs_buffer_release_v1(buffer);
  plainroot_core_fs_listing_release_v1(listing);
}

namespace plainroot::core::filesystem::async_detail {

void retain(plainroot_core_fs_async_request *request) {
  request->references.fetch_add(1, std::memory_order_relaxed);
}

void release(plainroot_core_fs_async_request *request) {
  if (request != nullptr &&
      request->references.fetch_sub(1, std::memory_order_acq_rel) == 1)
    delete request;
}

bool append_completion_locked(State *state,
                              plainroot_core_fs_async_request *request) {
  const bool was_empty = state->completed_head == nullptr;
  request->completion_next = nullptr;
  if (state->completed_tail == nullptr)
    state->completed_head = request;
  else
    state->completed_tail->completion_next = request;
  state->completed_tail = request;

  const uint64_t increment = 1;
  ssize_t written;
  do {
    written = write(state->notification_fd, &increment, sizeof(increment));
  } while (written < 0 && errno == EINTR);

  if (was_empty) state->wakeup_pending = true;
  return was_empty;
}

void notify_wakeup(State *state, bool should_wake) noexcept {
  if (!should_wake || state->wakeup == nullptr) return;
  try {
    {
      std::lock_guard lock(state->mutex);
      if (state->stopping) return;
    }
    state->wakeup(state->wakeup_user_data);
  } catch (...) {
    // A user callback must not terminate a worker or cross the C ABI boundary.
  }
}

void reset_wakeup_if_empty_locked(State *state) {
  if (state->completed_head == nullptr) state->wakeup_pending = false;
}

void worker_loop(State *state, size_t worker_index) {
  for (;;) {
    plainroot_core_fs_async_request *request = nullptr;
    {
      std::unique_lock lock(state->mutex);
      state->work_available.wait(lock, [&] {
        return state->stopping || !state->queued.empty();
      });
      if (state->stopping && state->queued.empty()) return;

      request = state->queued.front();
      state->queued.pop_front();
      state->active[worker_index] = request;
      {
        std::lock_guard request_lock(request->mutex);
        request->state = PLAINROOT_CORE_FS_ASYNC_RUNNING;
      }
    }

    plainroot_core_fs_error_v1 error{};
    error.struct_size = sizeof(error);
    plainroot_core_fs_result_v1 result = perform_request(request, &error);
    bool committing = false;
    {
      std::lock_guard request_lock(request->mutex);
      committing = request->state == PLAINROOT_CORE_FS_ASYNC_COMMITTING;
      if (!committing && request->cancellation_requested) {
        discard_outputs(request);
        result = PLAINROOT_CORE_FS_CANCELLED;
        error.native_code = 0;
      }
      std::string{}.swap(request->path);
      std::vector<uint8_t>{}.swap(request->input);
      request->result = result;
      request->native_error = error.native_code;
      request->state = PLAINROOT_CORE_FS_ASYNC_COMPLETED;
    }

    bool should_wake = false;
    {
      std::lock_guard lock(state->mutex);
      state->active[worker_index] = nullptr;
      should_wake = append_completion_locked(state, request);
    }
    notify_wakeup(state, should_wake);
  }
}

}  // namespace plainroot::core::filesystem::async_detail
