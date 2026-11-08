#include <plainroot/core/stream.hpp>

#include <array>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <string>
#include <type_traits>
#include <utility>

#include <fcntl.h>
#include <unistd.h>

namespace {

using plainroot::core::stream::Info;
using plainroot::core::stream::FileVersion;
using plainroot::core::stream::Reader;
using plainroot::core::stream::Result;
using plainroot::core::stream::SeekOrigin;

static_assert(!std::is_copy_constructible_v<Reader>);
static_assert(!std::is_copy_assignable_v<Reader>);
static_assert(std::is_move_constructible_v<Reader>);
static_assert(std::is_move_assignable_v<Reader>);

bool check(bool condition, const char* message) {
  if (!condition) std::fprintf(stderr, "C++ stream reader test failed: %s\n", message);
  return condition;
}

bool write_all(int fd, const char* data, size_t size) {
  size_t written = 0;
  while (written < size) {
    const ssize_t count = write(fd, data + written, size - written);
    if (count <= 0) return false;
    written += static_cast<size_t>(count);
  }
  return true;
}

}  // namespace

int main() {
  const std::array<std::byte, 5> input{
      std::byte{0x10}, std::byte{0x20}, std::byte{0x30}, std::byte{0x40},
      std::byte{0x50}};
  Reader reader;
  if (!check(Reader::open_memory(input, reader) == PLAINROOT_CORE_STREAM_OK &&
                 static_cast<bool>(reader),
             "borrowed memory reader did not open"))
    return 1;

  Info info;
  if (!check(reader.info(info) == PLAINROOT_CORE_STREAM_OK &&
                 info.size_known() && info.seekable() && info.size_bytes == 5,
             "memory reader info is wrong"))
    return 2;
  FileVersion unsupported_version;
  if (!check(reader.file_version(unsupported_version) ==
                 PLAINROOT_CORE_STREAM_NOT_SUPPORTED,
             "memory reader unexpectedly reported a file version"))
    return 23;

  std::array<std::byte, 16> output{};
  size_t bytes_read = 99;
  if (!check(reader.read(std::span(output).first(2), bytes_read) ==
                     PLAINROOT_CORE_STREAM_OK &&
                 bytes_read == 2 && output[0] == input[0] &&
                 output[1] == input[1],
             "first memory chunk is wrong"))
    return 3;
  uint64_t position = UINT64_MAX;
  if (!check(reader.tell(position) == PLAINROOT_CORE_STREAM_OK && position == 2,
             "tell did not follow memory read"))
    return 4;
  if (!check(reader.seek(1, SeekOrigin::current, position) ==
                     PLAINROOT_CORE_STREAM_OK &&
                 position == 3,
             "relative memory seek failed"))
    return 5;
  if (!check(reader.read(output, bytes_read) == PLAINROOT_CORE_STREAM_OK &&
                 bytes_read == 2 && output[0] == input[3] &&
                 output[1] == input[4],
             "short final memory chunk is wrong"))
    return 6;
  if (!check(reader.read(output, bytes_read) ==
                     PLAINROOT_CORE_STREAM_END_OF_STREAM &&
                 bytes_read == 0,
             "memory reader did not report EOF"))
    return 7;
  if (!check(reader.seek(-1, SeekOrigin::begin, position) ==
                     PLAINROOT_CORE_STREAM_INVALID_ARGUMENT,
             "memory seek before start was accepted"))
    return 8;
  bytes_read = 99;
  if (!check(reader.read(std::span<std::byte>{}, bytes_read) ==
                     PLAINROOT_CORE_STREAM_INVALID_ARGUMENT &&
                 bytes_read == 0,
             "zero-capacity read was not rejected cleanly"))
    return 9;

  Reader moved(std::move(reader));
  if (!check(!reader && static_cast<bool>(moved),
             "move construction did not transfer reader ownership"))
    return 10;
  if (!check(moved.c_handle() != nullptr,
             "borrowed C handle is not available"))
    return 22;
  Reader replacement;
  if (!check(Reader::open_memory(std::span<const std::byte>{}, replacement) ==
                 PLAINROOT_CORE_STREAM_OK,
             "empty reader did not open"))
    return 11;
  replacement = std::move(moved);
  if (!check(!moved && static_cast<bool>(replacement),
             "move assignment did not replace reader ownership"))
    return 12;

  char path_template[] = "/tmp/plainroot-core-stream-cpp-XXXXXX";
  const int fd = mkstemp(path_template);
  if (!check(fd >= 0, "could not create temporary file")) return 13;
  constexpr char file_contents[] = "stream file";
  const bool wrote = write_all(fd, file_contents, sizeof(file_contents) - 1);
  const bool closed = close(fd) == 0;
  if (!check(wrote && closed, "could not write temporary file")) {
    unlink(path_template);
    return 14;
  }

  Reader file_reader;
  Result result = Reader::open_file(path_template, file_reader);
  if (!check(result == PLAINROOT_CORE_STREAM_OK,
             "C++ file reader did not open")) {
    unlink(path_template);
    return 15;
  }
  if (!check(file_reader.info(info) == PLAINROOT_CORE_STREAM_OK &&
                 info.size_known() && info.seekable() &&
                 info.size_bytes == sizeof(file_contents) - 1,
             "C++ file reader info is wrong")) {
    unlink(path_template);
    return 16;
  }
  FileVersion opened_version;
  if (!check(file_reader.file_version(opened_version) ==
                 PLAINROOT_CORE_STREAM_OK &&
                 opened_version.size_bytes == sizeof(file_contents) - 1 &&
                 opened_version.file_id != 0,
             "file reader did not report its opened file version")) {
    unlink(path_template);
    return 24;
  }
  output.fill(std::byte{});
  if (!check(file_reader.read(output, bytes_read) == PLAINROOT_CORE_STREAM_OK &&
                 bytes_read == sizeof(file_contents) - 1 &&
                 std::memcmp(output.data(), file_contents, bytes_read) == 0,
             "C++ file bytes differ from source")) {
    unlink(path_template);
    return 17;
  }
  if (!check(file_reader.read(output, bytes_read) ==
                     PLAINROOT_CORE_STREAM_END_OF_STREAM &&
                 bytes_read == 0,
             "C++ file reader did not report EOF")) {
    unlink(path_template);
    return 18;
  }
  if (!check(file_reader.seek(0, SeekOrigin::begin, position) ==
                     PLAINROOT_CORE_STREAM_OK &&
                 position == 0,
             "C++ file reader seek failed")) {
    unlink(path_template);
    return 19;
  }
  if (!check(file_reader.tell(position) == PLAINROOT_CORE_STREAM_OK &&
                 position == 0,
             "C++ file reader position after seek is wrong")) {
    unlink(path_template);
    return 20;
  }

  const int external_fd = open(path_template, O_WRONLY | O_CLOEXEC);
  constexpr char changed_contents[] = "Stream file";
  if (!check(external_fd >= 0 &&
                 pwrite(external_fd, changed_contents,
                        sizeof(changed_contents) - 1, 0) ==
                     static_cast<ssize_t>(sizeof(changed_contents) - 1) &&
                 close(external_fd) == 0,
             "could not modify the opened file in place")) {
    if (external_fd >= 0) close(external_fd);
    unlink(path_template);
    return 25;
  }
  FileVersion changed_version;
  if (!check(file_reader.file_version(changed_version) ==
                 PLAINROOT_CORE_STREAM_OK &&
                 changed_version.device == opened_version.device &&
                 changed_version.file_id == opened_version.file_id &&
                 changed_version.size_bytes == opened_version.size_bytes &&
                 changed_version != opened_version,
             "file version did not notice an in-place edit")) {
    unlink(path_template);
    return 26;
  }

  const std::string missing_path = std::string(path_template) + ".missing";
  Reader missing;
  int32_t native_error = 0;
  result = Reader::open_file(missing_path, missing, &native_error);
  const bool missing_result = result == PLAINROOT_CORE_STREAM_NOT_FOUND &&
                              !missing && native_error != 0;
  unlink(path_template);
  if (!check(missing_result, "C++ missing-file error was not reported"))
    return 21;
  return 0;
}
