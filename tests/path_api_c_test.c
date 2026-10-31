#include <plainroot/core/path.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(void) {
  if (setenv("HOME", "/tmp/plainroot-path-c-test", 1) != 0) return 1;

  plainroot_core_fs_path_v1 input = {0};
  input.struct_size = sizeof(input);
  input.data = "~./myfile.xx";
  input.size = strlen(input.data);

  plainroot_core_path *resolved = NULL;
  const plainroot_core_fs_result_v1 result =
      plainroot_core_path_resolve_v1(&input, NULL, &resolved, NULL);
  if (result != PLAINROOT_CORE_FS_OK || resolved == NULL) {
    fprintf(stderr, "C path API failed to resolve ~./ path: %d\n", result);
    plainroot_core_path_release_v1(resolved);
    return 2;
  }

  const char *bytes = plainroot_core_path_data_v1(resolved);
  const size_t size = plainroot_core_path_size_v1(resolved);
  const char expected[] = "/tmp/plainroot-path-c-test/myfile.xx";
  const int matches = bytes != NULL && size == sizeof(expected) - 1 &&
                      memcmp(bytes, expected, size) == 0;
  plainroot_core_path_release_v1(resolved);
  if (!matches) {
    fprintf(stderr, "C path API returned unexpected resolved bytes\n");
    return 3;
  }
  return 0;
}
