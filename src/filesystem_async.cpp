#include "filesystem_async_internal.hpp"

#include <algorithm>
#include <cerrno>
#include <new>
#include <system_error>

#include <sys/eventfd.h>
#include <unistd.h>

namespace {

using namespace plainroot::core::filesystem::async_detail;
using plainroot::core::filesystem::detail::valid_size;

constexpr uint32_t kMaximumWorkerCount = 32;
constexpr uint32_t kMaximumRequestCount = 4096;
constexpr uint32_t kMaximumDirectoryEntries = 65536;
constexpr uint64_t kMaximumPendingBytes = 4ull * 1024 * 1024 * 1024;
constexpr uint64_t kMaximumRequestBytes = 1024ull * 1024 * 1024;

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

bool valid_options(const plainroot_core_fs_async_executor_options_v1* input,
                   State* state) {
  if (input != nullptr &&
      !valid_size(input->struct_size, sizeof(*input)))
    return false;

  const uint32_t workers =
      input != nullptr && input->worker_count != 0 ? input->worker_count : 2;
  const uint32_t queued =
      input != nullptr && input->maximum_queued_requests != 0
          ? input->maximum_queued_requests
          : PLAINROOT_CORE_FS_ASYNC_DEFAULT_MAX_QUEUED_REQUESTS;
  const uint32_t pending =
      input != nullptr && input->maximum_pending_requests != 0
          ? input->maximum_pending_requests
          : PLAINROOT_CORE_FS_ASYNC_DEFAULT_MAX_PENDING_REQUESTS;
  const uint32_t effective_queued =
      input != nullptr && input->maximum_queued_requests != 0
          ? queued
          : std::min(queued, pending);
  const uint64_t bytes =
      input != nullptr && input->maximum_pending_bytes != 0
          ? input->maximum_pending_bytes
          : PLAINROOT_CORE_FS_ASYNC_DEFAULT_MAX_PENDING_BYTES;
  const uint64_t request_bytes =
      input != nullptr && input->maximum_request_bytes != 0
          ? input->maximum_request_bytes
          : PLAINROOT_CORE_FS_ASYNC_DEFAULT_MAX_REQUEST_BYTES;
  const uint32_t entries =
      input != nullptr && input->maximum_directory_entries != 0
          ? input->maximum_directory_entries
          : PLAINROOT_CORE_FS_ASYNC_DEFAULT_MAX_DIRECTORY_ENTRIES;

  if (workers == 0 || workers > kMaximumWorkerCount ||
      effective_queued == 0 || effective_queued > kMaximumRequestCount ||
      pending == 0 || pending > kMaximumRequestCount ||
      effective_queued > pending || bytes == 0 ||
      bytes > kMaximumPendingBytes || request_bytes == 0 ||
      request_bytes > kMaximumRequestBytes ||
      entries == 0 || entries > kMaximumDirectoryEntries)
    return false;

  state->maximum_queued_requests = effective_queued;
  state->maximum_pending_requests = pending;
  state->maximum_pending_bytes = bytes;
  state->maximum_request_bytes = std::min(request_bytes, bytes);
  state->maximum_directory_entries = entries;
  state->active.assign(workers, nullptr);
  state->workers.reserve(workers);
  return true;
}


}  // namespace

namespace plainroot::core::filesystem::async_detail {

State::~State() {
  if (notification_fd >= 0) close(notification_fd);
}

plainroot_core_fs_result_v1 submit_request(
    plainroot_core_fs_async_executor* executor,
    std::unique_ptr<plainroot_core_fs_async_request> request,
    uint64_t reservation, plainroot_core_fs_async_request** output) {
  auto state = executor->state;
  std::lock_guard lock(state->mutex);
  if (state->stopping) return PLAINROOT_CORE_FS_SHUTTING_DOWN;
  if (reservation > state->maximum_pending_bytes)
    return PLAINROOT_CORE_FS_TOO_LARGE;
  if (state->queued.size() >= state->maximum_queued_requests ||
      state->pending_requests >= state->maximum_pending_requests ||
      state->pending_bytes > state->maximum_pending_bytes - reservation)
    return PLAINROOT_CORE_FS_BUSY;

  request->executor = state;
  request->reserved_bytes = reservation;
  request->id = state->next_request_id++;
  if (state->next_request_id == 0) state->next_request_id = 1;
  state->queued.push_back(request.get());
  request->budget_reserved = true;
  retain(request.get());  // Executor ownership ends after completion dispatch.
  ++state->pending_requests;
  state->pending_bytes += reservation;
  *output = request.release();
  state->work_available.notify_one();
  return PLAINROOT_CORE_FS_OK;
}

}  // namespace plainroot::core::filesystem::async_detail

extern "C" plainroot_core_fs_result_v1
plainroot_core_fs_async_executor_create_v1(
    const plainroot_core_fs_async_executor_options_v1* options,
    plainroot_core_fs_async_wakeup_fn_v1 wakeup, void* wakeup_user_data,
    plainroot_core_fs_async_executor** output, int32_t* native_error) {
  if (output != nullptr) *output = nullptr;
  if (native_error != nullptr) *native_error = 0;
  if (output == nullptr ||
      (options != nullptr && !valid_size(options->struct_size, sizeof(*options))))
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;

  try {
    auto state = std::make_shared<State>();
    state->owner_thread = std::this_thread::get_id();
    state->wakeup = wakeup;
    state->wakeup_user_data = wakeup_user_data;
    if (!valid_options(options, state.get()))
      return PLAINROOT_CORE_FS_INVALID_ARGUMENT;

    state->notification_fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK |
                                            EFD_SEMAPHORE);
    if (state->notification_fd < 0) {
      if (native_error != nullptr) *native_error = errno;
      return plainroot::core::filesystem::detail::result_from_errno(errno);
    }

    auto executor = std::make_unique<plainroot_core_fs_async_executor>();
    executor->state = state;
    const size_t worker_count = state->active.size();
    try {
      for (size_t index = 0; index < worker_count; ++index)
        state->workers.emplace_back(
            plainroot::core::filesystem::async_detail::worker_loop,
            state.get(), index);
    } catch (...) {
      {
        std::lock_guard lock(state->mutex);
        state->stopping = true;
      }
      state->work_available.notify_all();
      for (auto& worker : state->workers)
        if (worker.joinable()) worker.join();
      throw;
    }
    *output = executor.release();
    return PLAINROOT_CORE_FS_OK;
  } catch (const std::system_error& error) {
    if (native_error != nullptr) *native_error = error.code().value();
    return plainroot::core::filesystem::detail::result_from_errno(
        error.code().value());
  } catch (...) {
    return result_from_exception();
  }
}

extern "C" int plainroot_core_fs_async_executor_notification_fd_v1(
    const plainroot_core_fs_async_executor* executor) {
  return executor == nullptr || executor->state == nullptr
             ? -1
             : executor->state->notification_fd;
}

extern "C" plainroot_core_fs_result_v1
plainroot_core_fs_async_executor_dispatch_v1(
    plainroot_core_fs_async_executor* executor, size_t maximum_completions,
    size_t* dispatched) {
  if (dispatched != nullptr) *dispatched = 0;
  if (executor == nullptr || executor->state == nullptr || dispatched == nullptr)
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  auto state = executor->state;
  if (std::this_thread::get_id() != state->owner_thread)
    return PLAINROOT_CORE_FS_WRONG_THREAD;

  size_t limit = maximum_completions;
  {
    std::lock_guard lock(state->mutex);
    if (state->dispatching) return PLAINROOT_CORE_FS_BUSY;
    state->dispatching = true;
    if (limit == 0) {
      for (auto* item = state->completed_head; item != nullptr;
           item = item->completion_next)
        ++limit;
    }
  }

  size_t count = 0;
  while (count < limit) {
    plainroot_core_fs_async_request* request = nullptr;
    {
      std::lock_guard lock(state->mutex);
      request = state->completed_head;
      if (request == nullptr) break;
      state->completed_head = request->completion_next;
      if (state->completed_head == nullptr) state->completed_tail = nullptr;
      request->completion_next = nullptr;
      uint64_t token = 0;
      ssize_t bytes_read;
      do {
        bytes_read = read(state->notification_fd, &token, sizeof(token));
      } while (bytes_read < 0 && errno == EINTR);
    }

    plainroot_core_fs_result_v1 result;
    int32_t native_error;
    {
      std::lock_guard request_lock(request->mutex);
      result = request->result;
      native_error = request->native_error;
    }
    try {
      if (request->completion != nullptr)
        request->completion(request, result, native_error, request->user_data);
    } catch (...) {
      // Completion code is consumer-owned and must not escape the C boundary.
    }

    release_request_budget_if_empty(request);
    {
      std::lock_guard lock(state->mutex);
      --state->pending_requests;
    }
    ++count;
    release(request);
  }

  bool more_completions = false;
  {
    std::lock_guard lock(state->mutex);
    state->dispatching = false;
    more_completions = state->completed_head != nullptr;
    reset_wakeup_if_empty_locked(state.get());
  }
  *dispatched = count;
  if (more_completions) notify_wakeup(state.get(), true);
  return PLAINROOT_CORE_FS_OK;
}

extern "C" plainroot_core_fs_result_v1
plainroot_core_fs_async_executor_shutdown_v1(
    plainroot_core_fs_async_executor* executor) {
  if (executor == nullptr || executor->state == nullptr)
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  auto state = executor->state;
  if (std::this_thread::get_id() != state->owner_thread)
    return PLAINROOT_CORE_FS_WRONG_THREAD;
  for (const auto& worker : state->workers)
    if (worker.get_id() == std::this_thread::get_id())
      return PLAINROOT_CORE_FS_WRONG_THREAD;

  std::lock_guard shutdown_lock(state->shutdown_mutex);
  {
    std::lock_guard lock(state->mutex);
    if (state->dispatching) return PLAINROOT_CORE_FS_BUSY;
    if (!state->stopping) {
      state->stopping = true;
      while (!state->queued.empty()) {
        auto* request = state->queued.front();
        state->queued.pop_front();
        {
          std::lock_guard request_lock(request->mutex);
          request->cancellation_requested = true;
          request->result = PLAINROOT_CORE_FS_CANCELLED;
          request->native_error = 0;
          request->state = PLAINROOT_CORE_FS_ASYNC_COMPLETED;
          std::string{}.swap(request->path);
          std::vector<uint8_t>{}.swap(request->input);
        }
        const bool should_wake = append_completion_locked(state.get(), request);
        // Callbacks are invoked below after all locks have been released.
        if (should_wake) state->wakeup_pending = true;
      }
      for (auto* request : state->active) {
        if (request == nullptr) continue;
        std::lock_guard request_lock(request->mutex);
        if (request->state != PLAINROOT_CORE_FS_ASYNC_COMMITTING &&
            request->state != PLAINROOT_CORE_FS_ASYNC_COMPLETED)
          request->cancellation_requested = true;
      }
    }
  }
  state->work_available.notify_all();
  for (auto& worker : state->workers)
    if (worker.joinable()) worker.join();
  state->joined = true;

  return PLAINROOT_CORE_FS_OK;
}

extern "C" plainroot_core_fs_result_v1
plainroot_core_fs_async_executor_release_v1(
    plainroot_core_fs_async_executor* executor) {
  if (executor == nullptr || executor->state == nullptr)
    return PLAINROOT_CORE_FS_INVALID_ARGUMENT;
  auto state = executor->state;
  if (std::this_thread::get_id() != state->owner_thread)
    return PLAINROOT_CORE_FS_WRONG_THREAD;
  {
    std::lock_guard lock(state->mutex);
    if (!state->stopping || !state->joined || state->dispatching ||
        state->pending_requests != 0 || state->completed_head != nullptr)
      return PLAINROOT_CORE_FS_BUSY;
    if (state->notification_fd >= 0) {
      close(state->notification_fd);
      state->notification_fd = -1;
    }
  }
  delete executor;
  return PLAINROOT_CORE_FS_OK;
}
