/**
 * @file
 * @brief Symbol visibility annotations for the Core shared library.
 */

#ifndef PLAINROOT_CORE_EXPORT_H
#define PLAINROOT_CORE_EXPORT_H

#if defined _WIN32 || defined __CYGWIN__
#  ifdef PLAINROOT_CORE_BUILD
#    define PLAINROOT_CORE_API __declspec(dllexport)
#  else
#    define PLAINROOT_CORE_API __declspec(dllimport)
#  endif
#elif defined __GNUC__
#  define PLAINROOT_CORE_API __attribute__((visibility("default")))
#else
#  define PLAINROOT_CORE_API
#endif

#endif
