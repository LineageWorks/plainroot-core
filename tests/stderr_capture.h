#ifndef PLAINROOT_CORE_TEST_STDERR_CAPTURE_H
#define PLAINROOT_CORE_TEST_STDERR_CAPTURE_H

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

typedef struct stderr_capture {
  FILE *file;
  int saved_fd;
} stderr_capture;

static inline int stderr_capture_begin(stderr_capture *capture) {
  if (capture == NULL) return 0;
  capture->file = NULL;
  capture->saved_fd = -1;
  if (fflush(stderr) != 0) return 0;
  capture->file = tmpfile();
  if (capture->file == NULL) return 0;
  capture->saved_fd = dup(STDERR_FILENO);
  if (capture->saved_fd < 0 ||
      dup2(fileno(capture->file), STDERR_FILENO) < 0) {
    if (capture->saved_fd >= 0) close(capture->saved_fd);
    fclose(capture->file);
    capture->file = NULL;
    capture->saved_fd = -1;
    return 0;
  }
  return 1;
}

static inline char *stderr_capture_end(stderr_capture *capture) {
  if (capture == NULL || capture->file == NULL || capture->saved_fd < 0)
    return NULL;
  fflush(stderr);
  if (dup2(capture->saved_fd, STDERR_FILENO) < 0) return NULL;
  close(capture->saved_fd);
  capture->saved_fd = -1;

  if (fseek(capture->file, 0, SEEK_END) != 0) return NULL;
  const long length = ftell(capture->file);
  if (length < 0 || fseek(capture->file, 0, SEEK_SET) != 0) return NULL;
  char *contents = (char *)malloc((size_t)length + 1);
  if (contents == NULL) return NULL;
  const size_t read_length = fread(contents, 1, (size_t)length, capture->file);
  contents[read_length] = '\0';
  fclose(capture->file);
  capture->file = NULL;
  return contents;
}

static inline void stderr_capture_dispose(stderr_capture *capture) {
  if (capture == NULL) return;
  if (capture->saved_fd >= 0) {
    dup2(capture->saved_fd, STDERR_FILENO);
    close(capture->saved_fd);
    capture->saved_fd = -1;
  }
  if (capture->file != NULL) {
    fclose(capture->file);
    capture->file = NULL;
  }
}

#endif
