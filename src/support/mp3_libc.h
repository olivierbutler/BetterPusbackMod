/* Standard-libc branch of minimp3's public-domain libc shim. */
#ifndef BP_SUPPORT_MP3_LIBC_H
#define BP_SUPPORT_MP3_LIBC_H
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef M_PI
#define M_PI 3.14159265358979
#endif
#define INLINE inline
#define libc_malloc malloc
#define libc_calloc calloc
#define libc_realloc realloc
#define libc_free free
#define libc_memset memset
#define libc_memcpy memcpy
#define libc_memmove memmove
#define libc_frexp frexp
#define libc_pow pow
#endif

/* BPB libc-shim adaptation by wahltho (2026); original public-domain shim. */
