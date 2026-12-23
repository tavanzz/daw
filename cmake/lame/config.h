/* Our configuration of LAME, instead of its autotools' (cmake/Lame.cmake): the encoder
   and its command line, plain C, no decoder, no hand-written vector code. */
#ifndef DAW_LAME_CONFIG_H
#define DAW_LAME_CONFIG_H

#define STDC_HEADERS 1
#define HAVE_ERRNO_H 1
#define HAVE_FCNTL_H 1
#define HAVE_LIMITS_H 1
#define HAVE_STDINT_H 1
#define HAVE_STRCHR 1
#define HAVE_MEMCPY 1
#define PACKAGE "lame"
#define PROTOTYPES 1
#define USE_FAST_LOG 1
#define LAME_LIBRARY_BUILD 1

#ifdef _WIN32
#define _CRT_SECURE_NO_WARNINGS 1
#define _CRT_NONSTDC_NO_WARNINGS 1
#define HAVE_SYS_UTIME_H 1
#define HAVE_UTIME 1
#else
#define HAVE_UTIME_H 1
#define HAVE_UTIME 1
#define HAVE_SYS_TIME_H 1
#define TIME_WITH_SYS_TIME 1
#define HAVE_UNISTD_H 1
#define HAVE_STRINGS_H 1
#endif

typedef double ieee754_float64_t;
typedef float ieee754_float32_t;

#endif
