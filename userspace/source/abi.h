#ifndef NOCTURNE_ABI_H
#define NOCTURNE_ABI_H
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#if !defined(__STDC_VERSION__) || __STDC_VERSION__ != 202311L || __STDC_HOSTED__ != 0
#error Finalized freestanding C23 is required
#endif
#if !defined(__x86_64__) || !defined(__LP64__)
#error The native executable contract requires x86-64 LP64
#endif
static_assert(sizeof(uint8_t) == 1 && sizeof(uintptr_t) == 8 && sizeof(long) == 8 && sizeof(int) == 4);
/* Native x86-64 syscall interface; signed results are returned unchanged. */
enum n_syscall {
    N_READ=0, N_WRITE=1, N_CLOSE=3, N_SIGACTION=13, N_IOCTL=16,
    N_PAUSE=34, N_GETPID=39, N_FORK=57, N_EXECVE=59, N_WAIT4=61,
    N_UNAME=63, N_GETCWD=79, N_CHDIR=80, N_GETUID=102, N_GETGID=104,
    N_GETEUID=107, N_GETEGID=108, N_SETSID=112, N_GETGROUPS=115, N_SETGROUPS=116,
    N_SETRESUID=117, N_SETRESGID=119, N_PRCTL=157, N_MOUNT=165,
    N_REBOOT=169, N_GETDENTS64=217, N_EXIT_GROUP=231, N_OPENAT=257,
    N_DUP3=292
};
#define N_ARG(value) ((uintptr_t)(value))
static inline long n_call0(long number)
{
    long result;
    __asm__ volatile("syscall" : "=a"(result) : "a"(number) : "rcx", "r11", "cc", "memory");
    return result;
}
static inline long n_call1(long number, uintptr_t a)
{
    long result;
    __asm__ volatile("syscall" : "=a"(result) : "a"(number), "D"(a) : "rcx", "r11", "cc", "memory");
    return result;
}
static inline long n_call2(long number, uintptr_t a, uintptr_t b)
{
    long result;
    __asm__ volatile("syscall" : "=a"(result) : "a"(number), "D"(a), "S"(b) : "rcx", "r11", "cc", "memory");
    return result;
}
static inline long n_call3(long number, uintptr_t a, uintptr_t b, uintptr_t c)
{
    long result;
    __asm__ volatile("syscall" : "=a"(result) : "a"(number), "D"(a), "S"(b), "d"(c) : "rcx", "r11", "cc", "memory");
    return result;
}
static inline long n_call4(long number, uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d)
{
    long result;
    register uintptr_t r10 __asm__("r10") = d;
    __asm__ volatile("syscall" : "=a"(result) : "a"(number), "D"(a), "S"(b), "d"(c), "r"(r10) : "rcx", "r11", "cc", "memory");
    return result;
}
static inline long n_call5(long number, uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d, uintptr_t e)
{
    long result;
    register uintptr_t r10 __asm__("r10") = d;
    register uintptr_t r8 __asm__("r8") = e;
    __asm__ volatile("syscall" : "=a"(result) : "a"(number), "D"(a), "S"(b), "d"(c), "r"(r10), "r"(r8) : "rcx", "r11", "cc", "memory");
    return result;
}
enum {
    N_EPERM=1, N_ENOENT=2, N_EINTR=4, N_EIO=5, N_ENOEXEC=8,
    N_EBADF=9, N_ECHILD=10, N_EAGAIN=11, N_ENOMEM=12, N_EACCES=13,
    N_EFAULT=14, N_EBUSY=16, N_EEXIST=17, N_ENODEV=19, N_ENOTDIR=20,
    N_EISDIR=21, N_EINVAL=22, N_ENFILE=23, N_EMFILE=24, N_ENOSPC=28,
    N_EROFS=30, N_EPIPE=32, N_ERANGE=34, N_ENAMETOOLONG=36, N_ENOSYS=38,
    N_ELOOP=40,
    N_AT_FDCWD=-100, N_O_RDONLY=0, N_O_RDWR=2, N_O_NOCTTY=0400,
    N_O_DIRECTORY=0200000, N_O_CLOEXEC=02000000,
    N_MS_RDONLY=1, N_MS_NOSUID=2, N_MS_NODEV=4, N_MS_NOEXEC=8,
    N_TCGETS=0x5401, N_TIOCSCTTY=0x540e, N_ISIG=1, N_ICANON=2, N_ECHO=8,
    N_SIGINT=2, N_SIGQUIT=3, N_SIGTSTP=20,
    N_PR_SET_NO_NEW_PRIVS=38, N_PR_GET_NO_NEW_PRIVS=39, N_AT_RANDOM=25,
    N_SESSION_POWEROFF=40, N_SESSION_REBOOT=41
};
#define N_REBOOT_MAGIC1 UINT32_C(0xfee1dead)
#define N_REBOOT_MAGIC2 UINT32_C(672274793)
#define N_REBOOT_RESTART UINT32_C(0x01234567)
#define N_REBOOT_POWEROFF UINT32_C(0x4321fedc)
struct n_sigaction { uintptr_t handler; unsigned long flags; uintptr_t restorer; uint64_t mask; };
struct n_termios { uint32_t iflag, oflag, cflag, lflag; uint8_t line; uint8_t cc[19]; };
struct n_utsname { char sysname[65], nodename[65], release[65], version[65], machine[65], domainname[65]; };
static_assert(sizeof(struct n_sigaction)==32 && offsetof(struct n_sigaction,mask)==24);
static_assert(sizeof(struct n_termios)==36 && offsetof(struct n_termios,lflag)==12);
static_assert(sizeof(struct n_utsname)==390 && offsetof(struct n_utsname,release)==130);
#endif
