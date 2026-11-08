#include <plainroot/core/stream.h>

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int fail(const char *message, int line) {
  fprintf(stderr, "C stream reader test failed at line %d: %s\n", line,
          message);
  return 1;
}

#define CHECK(condition, message) \
  do {                            \
    if (!(condition))             \
      return fail(message, __LINE__); \
  } while (0)

static plainroot_core_fs_path_v1 make_path(const char *path) {
  plainroot_core_fs_path_v1 value = {0};
  value.struct_size = sizeof(value);
  value.data = path;
  value.size = strlen(path);
  return value;
}

static int write_all(int fd, const unsigned char *data, size_t size) {
  size_t written = 0;
  while (written < size) {
    const ssize_t count = write(fd, data + written, size - written);
    if (count < 0 && errno == EINTR) continue;
    if (count <= 0) return 0;
    written += (size_t)count;
  }
  return 1;
}

int main(void) {
  plainroot_core_stream_reader *reader = NULL;
  plainroot_core_stream_info_v1 info = {0};
  info.struct_size = sizeof(info);
  uint64_t position = UINT64_MAX;
  unsigned char scratch[8192];
  size_t bytes_read = SIZE_MAX;

  CHECK(plainroot_core_stream_reader_open_memory_v1(NULL, 0, &reader) ==
            PLAINROOT_CORE_STREAM_OK &&
        reader != NULL,
        "empty borrowed-memory reader did not open");
  CHECK(plainroot_core_stream_reader_get_info_v1(reader, &info, NULL) ==
            PLAINROOT_CORE_STREAM_OK &&
        info.size_bytes == 0 &&
        (info.capabilities & PLAINROOT_CORE_STREAM_CAPABILITY_SIZE_KNOWN) &&
        (info.capabilities & PLAINROOT_CORE_STREAM_CAPABILITY_SEEKABLE),
        "empty reader capabilities or size are wrong");
  {
    plainroot_core_stream_file_version_v1 version = {0};
    version.struct_size = sizeof(version);
    CHECK(plainroot_core_stream_reader_get_file_version_v1(
              reader, &version, NULL) == PLAINROOT_CORE_STREAM_NOT_SUPPORTED,
          "memory reader unexpectedly reported a file version");
  }
  CHECK(plainroot_core_stream_reader_tell_v1(reader, &position, NULL) ==
            PLAINROOT_CORE_STREAM_OK &&
        position == 0,
        "empty reader position is not zero");
  CHECK(plainroot_core_stream_reader_read_v1(reader, scratch, 1, &bytes_read,
                                              NULL) ==
            PLAINROOT_CORE_STREAM_END_OF_STREAM &&
        bytes_read == 0,
        "empty reader did not report EOF with no bytes");
  CHECK(plainroot_core_stream_reader_read_v1(reader, scratch, 1, &bytes_read,
                                              NULL) ==
            PLAINROOT_CORE_STREAM_END_OF_STREAM,
        "repeated EOF changed result");
  plainroot_core_stream_reader_release_v1(reader);

  reader = (plainroot_core_stream_reader *)(uintptr_t)1;
  CHECK(plainroot_core_stream_reader_open_memory_v1(NULL, 1, &reader) ==
            PLAINROOT_CORE_STREAM_INVALID_ARGUMENT &&
        reader == NULL,
        "invalid borrowed-memory input was accepted or output was not cleared");
  CHECK(plainroot_core_stream_reader_open_memory_v1(NULL, 0, NULL) ==
            PLAINROOT_CORE_STREAM_INVALID_ARGUMENT,
        "missing output handle was accepted");

  {
    const unsigned char input[] = {0x00, 0x7f, 0xff, 0x41, 0x00};
    CHECK(plainroot_core_stream_reader_open_memory_v1(input, sizeof(input),
                                                       &reader) ==
              PLAINROOT_CORE_STREAM_OK,
          "short borrowed-memory reader did not open");
    CHECK(plainroot_core_stream_reader_read_v1(reader, scratch, 2, &bytes_read,
                                                NULL) ==
              PLAINROOT_CORE_STREAM_OK &&
          bytes_read == 2 && memcmp(scratch, input, 2) == 0,
          "first partial memory read is wrong");
    CHECK(plainroot_core_stream_reader_tell_v1(reader, &position, NULL) ==
              PLAINROOT_CORE_STREAM_OK &&
          position == 2,
          "tell did not follow partial memory read");
    info.struct_size = sizeof(info);
    CHECK(plainroot_core_stream_reader_get_info_v1(reader, &info, NULL) ==
              PLAINROOT_CORE_STREAM_OK &&
          info.size_bytes == sizeof(input),
          "memory reader size changed");
    CHECK(plainroot_core_stream_reader_seek_v1(
              reader, 1, PLAINROOT_CORE_STREAM_SEEK_CURRENT, &position,
              NULL) == PLAINROOT_CORE_STREAM_OK &&
          position == 3,
          "relative memory seek failed");
    CHECK(plainroot_core_stream_reader_read_v1(reader, scratch, sizeof(scratch),
                                                &bytes_read, NULL) ==
              PLAINROOT_CORE_STREAM_OK &&
          bytes_read == 2 && memcmp(scratch, input + 3, 2) == 0,
          "short final memory chunk is wrong");
    CHECK(plainroot_core_stream_reader_read_v1(reader, scratch, sizeof(scratch),
                                                &bytes_read, NULL) ==
              PLAINROOT_CORE_STREAM_END_OF_STREAM &&
          bytes_read == 0,
          "memory reader did not report EOF after final chunk");
    CHECK(plainroot_core_stream_reader_seek_v1(
              reader, -2, PLAINROOT_CORE_STREAM_SEEK_END, &position,
              NULL) == PLAINROOT_CORE_STREAM_OK &&
          position == 3,
          "seek relative to memory end failed");
    CHECK(plainroot_core_stream_reader_seek_v1(
              reader, -1, PLAINROOT_CORE_STREAM_SEEK_BEGIN, &position,
              NULL) == PLAINROOT_CORE_STREAM_INVALID_ARGUMENT,
          "memory seek before the beginning was accepted");
    plainroot_core_stream_reader_release_v1(reader);
  }

  {
    char directory_template[] = "/tmp/plainroot-core-stream-XXXXXX";
    char *directory = mkdtemp(directory_template);
    char file_path[512];
    char missing_path[528];
    unsigned char *payload = NULL;
    const size_t payload_size = 131101;
    const size_t chunk_size = 4093;
    size_t total_read = 0;
    int fd = -1;
    plainroot_core_stream_file_version_v1 opened_version = {0};
    plainroot_core_stream_file_version_v1 changed_version = {0};

    CHECK(directory != NULL, "could not create temporary directory");
    CHECK(snprintf(file_path, sizeof(file_path), "%s/data-XXXXXX", directory) > 0,
          "could not form temporary file path");
    fd = mkstemp(file_path);
    CHECK(fd >= 0, "could not create temporary file");
    payload = (unsigned char *)malloc(payload_size);
    CHECK(payload != NULL, "could not allocate large-source payload");
    for (size_t index = 0; index < payload_size; ++index)
      payload[index] = (unsigned char)((index * 37u) % 251u);
    CHECK(write_all(fd, payload, payload_size),
          "could not write large-source payload");
    CHECK(close(fd) == 0, "could not close temporary file");

    {
      const plainroot_core_fs_path_v1 path = make_path(file_path);
      CHECK(plainroot_core_stream_reader_open_file_v1(&path, &reader, NULL) ==
                PLAINROOT_CORE_STREAM_OK,
            "regular file reader did not open");
    }
    info.struct_size = sizeof(info);
    CHECK(plainroot_core_stream_reader_get_info_v1(reader, &info, NULL) ==
              PLAINROOT_CORE_STREAM_OK &&
          info.size_bytes == payload_size &&
          (info.capabilities & PLAINROOT_CORE_STREAM_CAPABILITY_SIZE_KNOWN) &&
          (info.capabilities & PLAINROOT_CORE_STREAM_CAPABILITY_SEEKABLE),
          "file reader info is wrong");
    opened_version.struct_size = sizeof(opened_version);
    CHECK(plainroot_core_stream_reader_get_file_version_v1(
              reader, &opened_version, NULL) == PLAINROOT_CORE_STREAM_OK &&
          opened_version.size_bytes == payload_size &&
          opened_version.file_id != 0,
          "file reader did not report its opened file version");
    while (total_read < payload_size) {
      const size_t capacity = payload_size - total_read < chunk_size
                                  ? payload_size - total_read
                                  : chunk_size;
      CHECK(plainroot_core_stream_reader_read_v1(
                reader, scratch, capacity, &bytes_read, NULL) ==
                PLAINROOT_CORE_STREAM_OK &&
            bytes_read > 0 &&
            memcmp(scratch, payload + total_read, bytes_read) == 0,
            "large file chunk differs from source");
      total_read += bytes_read;
    }
    CHECK(plainroot_core_stream_reader_read_v1(reader, scratch, sizeof(scratch),
                                                &bytes_read, NULL) ==
              PLAINROOT_CORE_STREAM_END_OF_STREAM &&
          bytes_read == 0,
          "large file reader did not report EOF");
    position = UINT64_MAX;
    CHECK(plainroot_core_stream_reader_seek_v1(
              reader, -1, PLAINROOT_CORE_STREAM_SEEK_BEGIN, &position,
              NULL) == PLAINROOT_CORE_STREAM_INVALID_ARGUMENT,
          "file seek before the beginning was not classified as invalid");
    CHECK(plainroot_core_stream_reader_seek_v1(
              reader, -7, PLAINROOT_CORE_STREAM_SEEK_END, &position,
              NULL) == PLAINROOT_CORE_STREAM_OK &&
          position == payload_size - 7,
          "file seek from end failed");
    CHECK(plainroot_core_stream_reader_read_v1(reader, scratch, sizeof(scratch),
                                                &bytes_read, NULL) ==
              PLAINROOT_CORE_STREAM_OK &&
          bytes_read == 7 &&
          memcmp(scratch, payload + payload_size - 7, 7) == 0,
          "file tail read after seeking is wrong");
    fd = open(file_path, O_WRONLY | O_CLOEXEC);
    CHECK(fd >= 0 && write(fd, "Z", 1) == 1 && close(fd) == 0,
          "could not modify the opened file in place");
    changed_version.struct_size = sizeof(changed_version);
    CHECK(plainroot_core_stream_reader_get_file_version_v1(
              reader, &changed_version, NULL) == PLAINROOT_CORE_STREAM_OK &&
          changed_version.device == opened_version.device &&
          changed_version.file_id == opened_version.file_id &&
          changed_version.size_bytes == opened_version.size_bytes &&
          (changed_version.modified_unix_seconds !=
               opened_version.modified_unix_seconds ||
           changed_version.modified_nanoseconds !=
               opened_version.modified_nanoseconds ||
           changed_version.changed_unix_seconds !=
               opened_version.changed_unix_seconds ||
           changed_version.changed_nanoseconds !=
               opened_version.changed_nanoseconds),
          "file version did not notice an in-place edit");
    plainroot_core_stream_reader_release_v1(reader);
    reader = NULL;

    {
      const plainroot_core_fs_path_v1 path = make_path(directory);
      CHECK(plainroot_core_stream_reader_open_file_v1(&path, &reader, NULL) ==
                PLAINROOT_CORE_STREAM_NOT_SUPPORTED &&
            reader == NULL,
            "directory source was accepted as a byte stream");
    }
    CHECK(snprintf(missing_path, sizeof(missing_path), "%s/missing", directory) > 0,
          "could not form missing path");
    {
      const plainroot_core_fs_path_v1 path = make_path(missing_path);
      int32_t native_error = 0;
      CHECK(plainroot_core_stream_reader_open_file_v1(
                &path, &reader, &native_error) ==
                PLAINROOT_CORE_STREAM_NOT_FOUND &&
            reader == NULL && native_error == ENOENT,
            "missing file result or native error is wrong");
    }

    free(payload);
    CHECK(unlink(file_path) == 0, "could not remove temporary file");
    CHECK(rmdir(directory) == 0, "could not remove temporary directory");
  }

  return 0;
}
