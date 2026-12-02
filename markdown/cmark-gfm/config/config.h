/* config.h of cmark-gfm for its bundled build (CMake generates it from
 * src/config.h.in): C99 with the GCC/Clang extensions */
#ifndef CMARK_CONFIG_H
#define CMARK_CONFIG_H

#ifdef __cplusplus
extern "C" {
#endif

#define HAVE_STDBOOL_H
#include <stdbool.h>

#if defined(__GNUC__) || defined(__clang__)
  #define HAVE___BUILTIN_EXPECT
  #define HAVE___ATTRIBUTE__
#endif

#ifdef HAVE___ATTRIBUTE__
  #define CMARK_ATTRIBUTE(list) __attribute__ (list)
#else
  #define CMARK_ATTRIBUTE(list)
#endif

#ifndef CMARK_INLINE
  #define CMARK_INLINE inline
#endif

#ifdef __cplusplus
}
#endif

#endif
