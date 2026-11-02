#ifndef PLAINROOT_CORE_FILESYSTEM_ASYNC_INTERNAL_HPP
#define PLAINROOT_CORE_FILESYSTEM_ASYNC_INTERNAL_HPP

#include "filesystem_internal.hpp"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace plainroot::core::filesystem::async_detail {

enum class Operation {
  ReadBytes,
  ReadUtf8,
  WriteBytes,
  WriteUtf8,
  Stat,
  List,
  CreateDirectory
};

struct State;

}  // namespace plainroot::core::filesystem::async_detail

struct plainroot_core_fs_async_request {
  std::atomic<uint32_t> references{1};
  std::shared_ptr<plainroot::core::filesystem::async_detail::State> executor;
  mutable std::mutex mutex;
  plainroot::core::filesystem::async_detail::Operation operation =
      plainroot::core::filesystem::async_detail::Operation::ReadBytes;
  plainroot_core_fs_async_request_state_v1 state =
      PLAINROOT_CORE_FS_ASYNC_QUEUED;
  plainroot_core_fs_result_v1 result = PLAINROOT_CORE_FS_NOT_READY;
  int32_t native_error = 0;
  bool cancellation_requested = false;
  uint64_t id = 0;
  std::string path;
  std::vector<uint8_t> input;
  plainroot_core_fs_read_options_v1 read_options{};
  plainroot_core_fs_write_options_v1 write_options{};
  uint32_t stat_flags = 0;
  uint32_t maximum_directory_entries = 0;
  plainroot_core_fs_async_completion_fn_v1 completion = nullptr;
  void *user_data = nullptr;
  uint64_t reserved_bytes = 0;
  bool budget_reserved = false;
  plainroot_core_fs_buffer *buffer = nullptr;
  plainroot_core_fs_listing *listing = nullptr;
  plainroot_core_fs_metadata_v1 metadata{};
  plainroot_core_fs_async_request *completion_next = nullptr;
  void *test_commit_checkpoint_user_data = nullptr;
  void (*test_commit_checkpoint)(
      void *user_data,
      plainroot::core::filesystem::detail::TestCommitCheckpoint checkpoint)
      noexcept = nullptr;

  ~plainroot_core_fs_async_request();
};

namespace plainroot::core::filesystem::async_detail {

struct State {
  ~State();
  std::mutex mutex;
  std::mutex shutdown_mutex;
  std::condition_variable work_available;
  std::deque<plainroot_core_fs_async_request *> queued;
  std::vector<plainroot_core_fs_async_request *> active;
  std::vector<std::thread> workers;
  plainroot_core_fs_async_request *completed_head = nullptr;
  plainroot_core_fs_async_request *completed_tail = nullptr;
  std::thread::id owner_thread;
  plainroot_core_fs_async_wakeup_fn_v1 wakeup = nullptr;
  void *wakeup_user_data = nullptr;
  uint64_t next_request_id = 1;
  uint64_t maximum_pending_bytes = 0;
  uint64_t maximum_request_bytes = 0;
  uint32_t maximum_queued_requests = 0;
  uint32_t maximum_pending_requests = 0;
  uint32_t maximum_directory_entries = 0;
  size_t pending_requests = 0;
  uint64_t pending_bytes = 0;
  int notification_fd = -1;
  bool stopping = false;
  bool joined = false;
  bool dispatching = false;
  bool wakeup_pending = false;
};

void worker_loop(State *state, size_t worker_index);
void retain(plainroot_core_fs_async_request *request);
void release(plainroot_core_fs_async_request *request);
bool append_completion_locked(State *state,
                              plainroot_core_fs_async_request *request);
void notify_wakeup(State *state, bool should_wake) noexcept;
void reset_wakeup_if_empty_locked(State *state);
void release_request_budget(plainroot_core_fs_async_request *request);
void release_request_budget_if_empty(
    plainroot_core_fs_async_request *request);

plainroot_core_fs_result_v1 submit_request(
    plainroot_core_fs_async_executor *executor,
    std::unique_ptr<plainroot_core_fs_async_request> request,
    uint64_t reservation, plainroot_core_fs_async_request **output);

}  // namespace plainroot::core::filesystem::async_detail

struct plainroot_core_fs_async_executor {
  std::shared_ptr<plainroot::core::filesystem::async_detail::State> state;
};

#endif
