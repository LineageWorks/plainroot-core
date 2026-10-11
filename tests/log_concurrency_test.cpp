#include <plainroot/core/log.hpp>

#include "stderr_capture.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr int kThreadCount = 4;
constexpr int kMessagesPerThread = 50;

void writer(int index, std::array<plainroot_log_result_v1, kMessagesPerThread>* results) {
  for (int message = 0; message < kMessagesPerThread; ++message) {
    const std::string text = "worker-" + std::to_string(index) + "-message-" +
                             std::to_string(message);
    (*results)[message] = plainroot::core::logging::write(
        PLAINROOT_LOG_LEVEL_INFO, "concurrency", text);
  }
}

int fail(const char* message) {
  std::fprintf(stderr, "concurrent logging test failed: %s\n", message);
  return 1;
}

}  // namespace

int main() {
  using namespace plainroot::core::logging;
  if (configure({"plainroot-core-concurrency", PLAINROOT_LOG_LEVEL_INFO}) !=
      PLAINROOT_LOG_RESULT_OK)
    return fail("could not configure logger");

  stderr_capture capture{};
  if (!stderr_capture_begin(&capture)) {
    shutdown();
    return fail("could not capture stderr");
  }

  std::array<std::array<plainroot_log_result_v1, kMessagesPerThread>,
             kThreadCount>
      results{};
  std::vector<std::thread> workers;
  workers.reserve(kThreadCount);
  for (int index = 0; index < kThreadCount; ++index)
    workers.emplace_back(writer, index, &results[index]);
  for (auto& worker_thread : workers) worker_thread.join();

  const auto flush_result = flush();
  shutdown();
  char* output = stderr_capture_end(&capture);
  stderr_capture_dispose(&capture);
  if (output == nullptr) return fail("could not read captured stderr");

  const std::string captured(output);
  std::free(output);

  size_t line_count = 0;
  for (const char character : captured)
    if (character == '\n') ++line_count;
  bool all_records_once = true;
  for (int thread = 0; thread < kThreadCount; ++thread) {
    for (int message = 0; message < kMessagesPerThread; ++message) {
      const std::string record = "[concurrency] worker-" +
          std::to_string(thread) + "-message-" + std::to_string(message) +
          "\n";
      const size_t first = captured.find(record);
      if (first == std::string::npos ||
          captured.find(record, first + record.size()) != std::string::npos) {
        all_records_once = false;
      }
    }
  }

  for (const auto& thread_results : results) {
    for (const auto result : thread_results) {
      if (result != PLAINROOT_LOG_RESULT_OK)
        return fail("a concurrent write failed");
    }
  }
  if (flush_result != PLAINROOT_LOG_RESULT_OK)
    return fail("flush failed after concurrent writes");
  if (!all_records_once || line_count != kThreadCount * kMessagesPerThread)
    return fail("concurrent records were lost or interleaved");
  return 0;
}
