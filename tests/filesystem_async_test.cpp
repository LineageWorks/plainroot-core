#include <plainroot/core/filesystem.h>
#include <plainroot/core/filesystem_async.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#include <poll.h>
#include <unistd.h>

namespace {

enum class Operation { Read, Write, Stat, List, CreateDirectory };

struct CallbackContext {
  CallbackContext(Operation operation_value, std::thread::id owner_value)
      : operation(operation_value), owner(owner_value) {}

  Operation operation;
  std::thread::id owner;
  int callbacks = 0;
  bool valid = false;
  std::string path;
  plainroot_core_fs_result_v1 expected_result = PLAINROOT_CORE_FS_OK;
};

plainroot_core_fs_path_v1 make_path(const std::string& path) {
  plainroot_core_fs_path_v1 result{};
  result.struct_size = sizeof(result);
  result.data = path.data();
  result.size = path.size();
  return result;
}

void completed(plainroot_core_fs_async_request* request,
               plainroot_core_fs_result_v1 result, int32_t native_code,
               void* opaque) {
  auto& context = *static_cast<CallbackContext*>(opaque);
  context.callbacks += 1;
  context.valid = std::this_thread::get_id() == context.owner &&
                  result == context.expected_result &&
                  (result == PLAINROOT_CORE_FS_OK ? native_code == 0
                                                  : native_code != 0);
  if (!context.valid || result != PLAINROOT_CORE_FS_OK) return;

  if (context.operation == Operation::Read) {
    plainroot_core_fs_buffer* buffer = nullptr;
    context.valid = plainroot_core_fs_async_request_take_buffer_v1(
                        request, &buffer) == PLAINROOT_CORE_FS_OK &&
                    plainroot_core_fs_buffer_size_v1(buffer) == 11 &&
                    std::memcmp(plainroot_core_fs_buffer_data_v1(buffer),
                                "hello world", 11) == 0;
    plainroot_core_fs_buffer_release_v1(buffer);
  } else if (context.operation == Operation::Write) {
    plainroot_core_fs_async_request_state_v1 state{};
    plainroot_core_fs_result_v1 operation_result{};
    context.valid = plainroot_core_fs_async_request_get_status_v1(
                        request, &state, &operation_result, nullptr) ==
                        PLAINROOT_CORE_FS_OK &&
                    state == PLAINROOT_CORE_FS_ASYNC_COMPLETED &&
                    operation_result == PLAINROOT_CORE_FS_OK;
  } else if (context.operation == Operation::Stat) {
    plainroot_core_fs_metadata_v1 metadata{};
    metadata.struct_size = sizeof(metadata);
    context.valid = plainroot_core_fs_async_request_get_metadata_v1(
                        request, &metadata) == PLAINROOT_CORE_FS_OK &&
                    metadata.kind == PLAINROOT_CORE_FS_ENTRY_REGULAR_FILE &&
                    metadata.size_bytes == 11;
  } else if (context.operation == Operation::List) {
    plainroot_core_fs_listing* listing = nullptr;
    context.valid = plainroot_core_fs_async_request_take_listing_v1(
                        request, &listing) == PLAINROOT_CORE_FS_OK &&
                    plainroot_core_fs_listing_count_v1(listing) >= 1;
    bool found_seed = false;
    for (size_t index = 0;
         context.valid && index < plainroot_core_fs_listing_count_v1(listing);
         ++index) {
      plainroot_core_fs_entry_v1 entry{};
      entry.struct_size = sizeof(entry);
      if (plainroot_core_fs_listing_get_v1(listing, index, &entry) ==
              PLAINROOT_CORE_FS_OK &&
          entry.name_size == 4 && std::memcmp(entry.name, "seed", 4) == 0)
        found_seed = true;
    }
    context.valid = context.valid && found_seed;
    plainroot_core_fs_listing_release_v1(listing);
  } else {
    plainroot_core_fs_async_request_state_v1 state{};
    plainroot_core_fs_result_v1 operation_result{};
    context.valid = plainroot_core_fs_async_request_get_status_v1(
                        request, &state, &operation_result, nullptr) ==
                        PLAINROOT_CORE_FS_OK &&
                    state == PLAINROOT_CORE_FS_ASYNC_COMPLETED &&
                    operation_result == PLAINROOT_CORE_FS_OK &&
                    std::filesystem::exists(context.path);
  }
}

void completed_without_taking(plainroot_core_fs_async_request*,
                              plainroot_core_fs_result_v1 result,
                              int32_t native_code, void* opaque) {
  auto& context = *static_cast<CallbackContext*>(opaque);
  context.callbacks += 1;
  context.valid = std::this_thread::get_id() == context.owner &&
                  result == PLAINROOT_CORE_FS_OK && native_code == 0;
}

template <size_t N>
bool dispatch_until(plainroot_core_fs_async_executor* executor, int expected,
                    const std::array<CallbackContext, N>& contexts) {
  const int fd = plainroot_core_fs_async_executor_notification_fd_v1(executor);
  const auto deadline = std::chrono::steady_clock::now() +
                        std::chrono::seconds(5);
  while (std::chrono::steady_clock::now() < deadline) {
    int total = 0;
    for (const auto& context : contexts) total += context.callbacks;
    if (total == expected) return true;
    pollfd descriptor{fd, POLLIN, 0};
    if (poll(&descriptor, 1, 1000) < 0) return false;
    size_t dispatched = 0;
    if (plainroot_core_fs_async_executor_dispatch_v1(executor, 0,
                                                     &dispatched) !=
        PLAINROOT_CORE_FS_OK)
      return false;
  }
  return false;
}

}  // namespace

int main() {
  std::array<char, 64> temporary_template{};
  std::strcpy(temporary_template.data(), "/tmp/plainroot-core-fs-XXXXXX");
  char* directory_name = mkdtemp(temporary_template.data());
  if (directory_name == nullptr) return 1;
  const std::filesystem::path directory(directory_name);
  const std::string seed_path = (directory / "seed").string();
  const std::string output_path = (directory / "output").string();

  plainroot_core_fs_write_options_v1 write_options{};
  write_options.struct_size = sizeof(write_options);
  plainroot_core_fs_path_v1 seed = make_path(seed_path);
  if (plainroot_core_fs_write_utf8_v1(&seed, "hello world", 11,
                                      &write_options, nullptr) !=
      PLAINROOT_CORE_FS_OK)
    return 2;

  plainroot_core_fs_async_executor* executor = nullptr;
  if (plainroot_core_fs_async_executor_create_v1(
          nullptr, nullptr, nullptr, &executor, nullptr) !=
      PLAINROOT_CORE_FS_OK)
    return 3;

  const auto owner = std::this_thread::get_id();
  std::array<CallbackContext, 6> contexts{{
      {Operation::Read, owner},
      {Operation::Write, owner},
      {Operation::Stat, owner},
      {Operation::List, owner},
      {Operation::CreateDirectory, owner},
      {Operation::CreateDirectory, owner},
  }};
  std::vector<plainroot_core_fs_async_request*> requests;
  plainroot_core_fs_async_request* request = nullptr;
  plainroot_core_fs_read_options_v1 read_options{};
  read_options.struct_size = sizeof(read_options);
  std::string mutable_read_path = seed_path;
  plainroot_core_fs_path_v1 async_seed = make_path(mutable_read_path);

  if (plainroot_core_fs_async_read_utf8_v1(
          executor, &async_seed, &read_options, completed, &contexts[0],
          &request) !=
      PLAINROOT_CORE_FS_OK)
    return 4;
  requests.push_back(request);
  std::fill(mutable_read_path.begin(), mutable_read_path.end(), 'x');

  std::string write_text = "copied payload";
  const std::string expected_text = write_text;
  plainroot_core_fs_path_v1 output = make_path(output_path);
  if (plainroot_core_fs_async_write_utf8_v1(
          executor, &output, write_text.data(), write_text.size(),
          &write_options, completed, &contexts[1], &request) !=
      PLAINROOT_CORE_FS_OK)
    return 5;
  requests.push_back(request);
  std::fill(write_text.begin(), write_text.end(), 'x');

  if (plainroot_core_fs_async_stat_v1(executor, &seed, 0, completed,
                                      &contexts[2], &request) !=
      PLAINROOT_CORE_FS_OK)
    return 6;
  requests.push_back(request);

  const std::string directory_string = directory_name;
  plainroot_core_fs_path_v1 directory_path = make_path(directory_string);
  const auto list_submit_result = plainroot_core_fs_async_list_directory_v1(
      executor, &directory_path, completed, &contexts[3], &request);
  if (list_submit_result != PLAINROOT_CORE_FS_OK) {
    std::fprintf(stderr, "async list submission returned %d\n",
                 static_cast<int>(list_submit_result));
    return 7;
  }
  requests.push_back(request);

  std::string mutable_create_path = (directory / "created").string();
  contexts[4].path = mutable_create_path;
  plainroot_core_fs_path_v1 create_path = make_path(mutable_create_path);
  if (plainroot_core_fs_async_create_directory_v1(
          executor, &create_path, completed, &contexts[4], &request) !=
      PLAINROOT_CORE_FS_OK)
    return 37;
  requests.push_back(request);
  std::fill(mutable_create_path.begin(), mutable_create_path.end(), 'x');

  contexts[5].path = seed_path;
  contexts[5].expected_result = PLAINROOT_CORE_FS_ALREADY_EXISTS;
  if (plainroot_core_fs_async_create_directory_v1(
          executor, &seed, completed, &contexts[5], &request) !=
      PLAINROOT_CORE_FS_OK)
    return 38;
  requests.push_back(request);

  plainroot_core_fs_result_v1 wrong_thread_result = PLAINROOT_CORE_FS_OK;
  std::thread wrong_thread([&] {
    size_t dispatched = 0;
    wrong_thread_result = plainroot_core_fs_async_executor_dispatch_v1(
        executor, 0, &dispatched);
  });
  wrong_thread.join();
  if (wrong_thread_result != PLAINROOT_CORE_FS_WRONG_THREAD) return 8;

  if (!dispatch_until(executor, 6, contexts)) return 9;
  for (const auto& context : contexts)
    if (context.callbacks != 1 || !context.valid) return 10;

  plainroot_core_fs_buffer* written = nullptr;
  plainroot_core_fs_read_options_v1 verify_options{};
  verify_options.struct_size = sizeof(verify_options);
  plainroot_core_fs_path_v1 written_path = make_path(output_path);
  if (plainroot_core_fs_read_utf8_v1(&written_path, &verify_options, &written,
                                     nullptr) != PLAINROOT_CORE_FS_OK ||
      plainroot_core_fs_buffer_size_v1(written) != expected_text.size() ||
      std::memcmp(plainroot_core_fs_buffer_data_v1(written),
                  expected_text.data(), expected_text.size()) != 0)
    return 11;
  plainroot_core_fs_buffer_release_v1(written);

  for (auto* completed_request : requests)
    plainroot_core_fs_async_request_release_v1(completed_request);
  if (plainroot_core_fs_async_executor_shutdown_v1(executor) !=
      PLAINROOT_CORE_FS_OK)
    return 12;
  if (plainroot_core_fs_async_executor_release_v1(executor) !=
      PLAINROOT_CORE_FS_OK)
    return 13;

  plainroot_core_fs_async_executor_options_v1 limited_options{};
  limited_options.struct_size = sizeof(limited_options);
  limited_options.worker_count = 1;
  limited_options.maximum_pending_requests = 1;
  plainroot_core_fs_async_executor* limited_executor = nullptr;
  if (plainroot_core_fs_async_executor_create_v1(
          &limited_options, nullptr, nullptr, &limited_executor, nullptr) !=
      PLAINROOT_CORE_FS_OK)
    return 14;
  std::array<CallbackContext, 4> limited_contexts{{
      {Operation::Stat, owner},
      {Operation::Stat, owner},
      {Operation::Stat, owner},
      {Operation::Stat, owner},
  }};
  plainroot_core_fs_async_request* limited_request = nullptr;
  if (plainroot_core_fs_async_stat_v1(
          limited_executor, &seed, 0, completed, &limited_contexts[0],
          &limited_request) != PLAINROOT_CORE_FS_OK)
    return 15;
  plainroot_core_fs_async_request* rejected_request = nullptr;
  if (plainroot_core_fs_async_stat_v1(
          limited_executor, &seed, 0, completed, &limited_contexts[1],
          &rejected_request) != PLAINROOT_CORE_FS_BUSY ||
      rejected_request != nullptr)
    return 16;
  if (!dispatch_until(limited_executor, 1, limited_contexts) ||
      !limited_contexts[0].valid)
    return 17;
  plainroot_core_fs_async_request_release_v1(limited_request);
  if (plainroot_core_fs_async_executor_shutdown_v1(limited_executor) !=
      PLAINROOT_CORE_FS_OK)
    return 18;
  if (plainroot_core_fs_async_executor_release_v1(limited_executor) !=
      PLAINROOT_CORE_FS_OK)
    return 19;

  plainroot_core_fs_async_executor_options_v1 budget_options{};
  budget_options.struct_size = sizeof(budget_options);
  budget_options.worker_count = 1;
  budget_options.maximum_queued_requests = 2;
  budget_options.maximum_pending_requests = 2;
  budget_options.maximum_pending_bytes = 33u * 1024u * 1024u;
  budget_options.maximum_request_bytes = 32u * 1024u * 1024u;
  plainroot_core_fs_async_executor* budget_executor = nullptr;
  if (plainroot_core_fs_async_executor_create_v1(
          &budget_options, nullptr, nullptr, &budget_executor, nullptr) !=
      PLAINROOT_CORE_FS_OK)
    return 20;
  std::array<CallbackContext, 4> budget_contexts{{
      {Operation::Read, owner},
      {Operation::Read, owner},
      {Operation::Read, owner},
      {Operation::Read, owner},
  }};
  plainroot_core_fs_async_request* retained_result = nullptr;
  if (plainroot_core_fs_async_read_bytes_v1(
          budget_executor, &seed, &read_options, completed_without_taking,
          &budget_contexts[0], &retained_result) != PLAINROOT_CORE_FS_OK)
    return 21;
  if (!dispatch_until(budget_executor, 1, budget_contexts) ||
      !budget_contexts[0].valid)
    return 22;
  plainroot_core_fs_async_request* over_budget_request = nullptr;
  if (plainroot_core_fs_async_read_bytes_v1(
          budget_executor, &seed, &read_options, completed_without_taking,
          &budget_contexts[1], &over_budget_request) !=
          PLAINROOT_CORE_FS_BUSY ||
      over_budget_request != nullptr)
    return 23;
  plainroot_core_fs_buffer* retained_buffer = nullptr;
  if (plainroot_core_fs_async_request_take_buffer_v1(
          retained_result, &retained_buffer) != PLAINROOT_CORE_FS_OK ||
      plainroot_core_fs_buffer_size_v1(retained_buffer) != 11)
    return 24;
  plainroot_core_fs_buffer_release_v1(retained_buffer);
  if (plainroot_core_fs_async_request_take_buffer_v1(
          retained_result, &retained_buffer) !=
      PLAINROOT_CORE_FS_ALREADY_CONSUMED)
    return 25;
  plainroot_core_fs_async_request* after_take_request = nullptr;
  if (plainroot_core_fs_async_read_bytes_v1(
          budget_executor, &seed, &read_options, completed_without_taking,
          &budget_contexts[1], &after_take_request) != PLAINROOT_CORE_FS_OK)
    return 26;
  if (!dispatch_until(budget_executor, 2, budget_contexts) ||
      !budget_contexts[1].valid)
    return 27;
  plainroot_core_fs_buffer* second_buffer = nullptr;
  if (plainroot_core_fs_async_request_take_buffer_v1(
          after_take_request, &second_buffer) != PLAINROOT_CORE_FS_OK)
    return 28;
  plainroot_core_fs_buffer_release_v1(second_buffer);
  plainroot_core_fs_async_request_release_v1(retained_result);
  plainroot_core_fs_async_request_release_v1(after_take_request);
  if (plainroot_core_fs_async_executor_shutdown_v1(budget_executor) !=
      PLAINROOT_CORE_FS_OK)
    return 29;
  if (plainroot_core_fs_async_executor_release_v1(budget_executor) !=
      PLAINROOT_CORE_FS_OK)
    return 30;

  plainroot::core::filesystem::AsyncExecutor cpp_executor;
  if (plainroot::core::filesystem::AsyncExecutor::create(
          nullptr, cpp_executor) != PLAINROOT_CORE_FS_OK)
    return 31;
  plainroot::core::filesystem::AsyncRequest cpp_request;
  plainroot::core::filesystem::AsyncRequest cpp_stat_request;
  int cpp_callbacks = 0;
  bool cpp_callback_ok = true;
  if (cpp_executor.read_utf8(
          seed_path, cpp_request, {},
          [&](plainroot::core::filesystem::AsyncRequest& callback_request,
              plainroot::core::filesystem::Result result, int32_t native_code) {
            plainroot::core::filesystem::Buffer buffer;
            cpp_callback_ok = cpp_callback_ok &&
                result == PLAINROOT_CORE_FS_OK && native_code == 0 &&
                callback_request.take_buffer(buffer) == PLAINROOT_CORE_FS_OK &&
                buffer.text() == "hello world";
            ++cpp_callbacks;
          }) != PLAINROOT_CORE_FS_OK)
    return 32;
  if (cpp_executor.stat(
          seed_path, cpp_stat_request, false,
          [&](plainroot::core::filesystem::AsyncRequest& callback_request,
              plainroot::core::filesystem::Result result, int32_t native_code) {
            plainroot::core::filesystem::Metadata metadata;
            cpp_callback_ok = cpp_callback_ok &&
                result == PLAINROOT_CORE_FS_OK && native_code == 0 &&
                callback_request.metadata(metadata) == PLAINROOT_CORE_FS_OK &&
                metadata.size_bytes == 11;
            ++cpp_callbacks;
          }) != PLAINROOT_CORE_FS_OK)
    return 33;
  const auto cpp_deadline = std::chrono::steady_clock::now() +
                            std::chrono::seconds(5);
  while (cpp_callbacks != 2 &&
         std::chrono::steady_clock::now() < cpp_deadline) {
    pollfd cpp_descriptor{cpp_executor.notification_fd(), POLLIN, 0};
    if (poll(&cpp_descriptor, 1, 1000) <= 0 ||
        cpp_executor.dispatch() != PLAINROOT_CORE_FS_OK)
      return 34;
  }
  if (cpp_callbacks != 2 || !cpp_callback_ok) return 35;
  if (cpp_executor.close() != PLAINROOT_CORE_FS_OK) return 36;

  std::filesystem::remove_all(directory);
  return 0;
}
