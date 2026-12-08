/**
 * @file
 * @brief Native path operations, XDG path resolution, and path values for C callers.
 */

#ifndef PLAINROOT_CORE_PATH_H
#define PLAINROOT_CORE_PATH_H

#include <plainroot/core/filesystem.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct plainroot_core_path plainroot_core_path;

enum {
  /** Follow symlinks when evaluating the target's existence or type. Without
   * this flag, predicates inspect the final directory entry itself. */
  PLAINROOT_CORE_PATH_FOLLOW_SYMLINKS = 1u << 0,
};

/** Lexical path syntax queries. These do not access the filesystem or expand
 * home/environment variables. Results are written as 0 or 1. */
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_path_is_absolute_v1(const plainroot_core_fs_path_v1 *path,
                                   int *output);
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_path_is_relative_v1(const plainroot_core_fs_path_v1 *path,
                                   int *output);

/** Transformations return a separately owned native-byte path. The output is
 * NULL on failure and must be released with plainroot_core_path_release_v1.
 * normalize() is purely lexical: it collapses dot components without checking
 * whether any path component exists. */
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_path_normalize_v1(const plainroot_core_fs_path_v1 *path,
                                 plainroot_core_path **output);
/** Expand only the leading forms ~, ~/path, and ~./path. `~./path` becomes
 * `$HOME/./path` before normalization. The replacement comes from a nonempty
 * HOME value. Named-user forms such as ~alice remain literal; an unavailable
 * HOME returns PLAINROOT_CORE_FS_HOME_UNAVAILABLE. */
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_path_expand_home_v1(const plainroot_core_fs_path_v1 *path,
                                   plainroot_core_path **output);
/** Expand $NAME and ${NAME} once. Names use ASCII identifier syntax; unset
 * names return PLAINROOT_CORE_FS_ENVIRONMENT_VARIABLE_UNSET. A dollar not
 * followed by a name remains literal, while malformed braced forms are
 * invalid arguments. Replacement values are not rescanned. */
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_path_expand_environment_v1(
    const plainroot_core_fs_path_v1 *path, plainroot_core_path **output);

/** An optional base must be an absolute path. When omitted, absolute() and
 * resolve() capture the process working directory once. Absolute conversion
 * is lexical and does not require the target to exist or resolve symlinks.
 * resolve() expands a leading ~, ~/ or ~./ and $NAME/${NAME}, then returns a
 * lexically normalized absolute path. Substitution values are copied once and
 * are not recursively expanded. Process environment mutation must not race
 * these calls. */
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_path_absolute_v1(const plainroot_core_fs_path_v1 *path,
                                const plainroot_core_fs_path_v1 *base,
                                plainroot_core_path **output,
                                plainroot_core_fs_error_v1 *error);
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_path_resolve_v1(const plainroot_core_fs_path_v1 *path,
                               const plainroot_core_fs_path_v1 *base,
                               plainroot_core_path **output,
                               plainroot_core_fs_error_v1 *error);

/** canonical() follows symlinks and requires the target to exist. It performs
 * no home or environment expansion. */
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_path_canonical_v1(const plainroot_core_fs_path_v1 *path,
                                 plainroot_core_path **output,
                                 plainroot_core_fs_error_v1 *error);

/** A missing target (including a non-directory parent) returns OK and false.
 * Permission and other filesystem errors remain errors. Without FOLLOW, a
 * dangling symlink exists as an entry but is not a directory or regular file.
 */
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_path_exists_v1(const plainroot_core_fs_path_v1 *path,
                              uint32_t flags, int *output,
                              plainroot_core_fs_error_v1 *error);
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_path_is_directory_v1(const plainroot_core_fs_path_v1 *path,
                                    uint32_t flags, int *output,
                                    plainroot_core_fs_error_v1 *error);
PLAINROOT_CORE_API plainroot_core_fs_result_v1
plainroot_core_path_is_regular_file_v1(const plainroot_core_fs_path_v1 *path,
                                       uint32_t flags, int *output,
                                       plainroot_core_fs_error_v1 *error);

/** Path bytes are borrowed and remain valid until release. The path data may
 * be empty after explicit expansion of an empty environment variable. */
PLAINROOT_CORE_API const char *plainroot_core_path_data_v1(
    const plainroot_core_path *path);
PLAINROOT_CORE_API size_t plainroot_core_path_size_v1(
    const plainroot_core_path *path);
PLAINROOT_CORE_API void plainroot_core_path_release_v1(
    plainroot_core_path *path);

#ifdef __cplusplus
}
#endif

#endif
