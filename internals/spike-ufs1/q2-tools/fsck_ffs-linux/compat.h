/* Minimal NetBSD-isms so that fsck_ffs compiles with glibc. */
#ifndef Q2_COMPAT_H
#define Q2_COMPAT_H
#define _GNU_SOURCE
#define daddr_t q2_glibc_daddr_t
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <err.h>
#include <sys/types.h>
#include <sys/param.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <endian.h>
#include <bsd/string.h>
#include <bsd/stdlib.h>
#include <bsd/unistd.h>
#ifndef __RCSID
#define __RCSID(x)
#endif
#define __KERNEL_RCSID(n, x)
#define __COPYRIGHT(x)
#define __dead __attribute__((noreturn))
#define __unused __attribute__((unused))
#define __printflike(a,b) __attribute__((format(printf,a,b)))
#define __packed __attribute__((packed))
#define __aligned(x) __attribute__((aligned(x)))
#ifndef __arraycount
#define __arraycount(a) (sizeof(a)/sizeof((a)[0]))
#endif
#ifndef __BIT
#define __BIT(n) (1U << (n))
#endif
#ifndef __USE
#define __USE(a) ((void)(a))
#endif
#define __predict_false(x) __builtin_expect((x) != 0, 0)
#define __predict_true(x) __builtin_expect((x) != 0, 1)
#define __CTASSERT(x) _Static_assert(x, "ctassert")
#define __CONCAT(a,b) a##b
#ifndef DEV_BSIZE
#define DEV_BSIZE 512
#endif
#define dbtob(x) ((x) << 9)
#define btodb(x) ((x) >> 9)
#ifndef MAXBSIZE
#define MAXBSIZE 65536
#endif
#define bswap16(x) __builtin_bswap16(x)
#define bswap32(x) __builtin_bswap32(x)
#define bswap64(x) __builtin_bswap64(x)
#define be16toh(x) __builtin_bswap16(x)
#undef daddr_t
typedef int64_t daddr_t;
typedef uint64_t u_quad_t;
typedef int64_t quad_t;
typedef uint8_t u_int8_t;
typedef unsigned char uchar_t;
#define MAXFRAG 8
#define howmany(x,y) (((x)+((y)-1))/(y))
#include <inttypes.h>
#include <arpa/inet.h>
#include <sys/statvfs.h>
#include <signal.h>
#include <stdbool.h>
#define __UNCONST(a) ((void *)(uintptr_t)(const void *)(a))
#define SF_SNAPSHOT 0x00200000
#define SIGINFO SIGUSR2
#define UQUAD_MAX UINT64_MAX
struct export_args30 { char pad[64]; };
const char *getdiskrawname(char *, size_t, const char *);
const char *getdiskcookedname(char *, size_t, const char *);
#define ilog2(x) (63 - __builtin_clzll(x))
#include <time.h>
#define MNT_RDONLY 1
#define MNT_UPDATE 2
#define MNT_RELOAD 4
#define MOUNT_FFS "ffs"
#include <sys/mount.h>
#define mount(a,b,c,d,e) (-1)
#define EFTYPE EINVAL
#define SF_LOG 0x00800000
typedef int kmutex_t, krwlock_t, kcondvar_t;
#endif
