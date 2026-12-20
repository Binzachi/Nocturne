/* External ABI examination only; never linked into the operating environment. */
#include "abi.h"
#include <asm/unistd.h>
#include <linux/fcntl.h>
#include <asm/ioctls.h>
#include <asm/termbits.h>
#include <asm/signal.h>
#include <linux/auxvec.h>
#include <linux/errno.h>
#include <linux/mount.h>
#include <linux/prctl.h>
#include <linux/reboot.h>
#include <linux/utsname.h>
#define CHECK(a,b) static_assert((a)==(b), #a " does not match the selected kernel ABI")
CHECK(N_READ,__NR_read); CHECK(N_WRITE,__NR_write); CHECK(N_CLOSE,__NR_close);
CHECK(N_SIGACTION,__NR_rt_sigaction); CHECK(N_IOCTL,__NR_ioctl); CHECK(N_PAUSE,__NR_pause);
CHECK(N_GETPID,__NR_getpid); CHECK(N_FORK,__NR_fork); CHECK(N_EXECVE,__NR_execve);
CHECK(N_WAIT4,__NR_wait4); CHECK(N_UNAME,__NR_uname); CHECK(N_GETCWD,__NR_getcwd);
CHECK(N_CHDIR,__NR_chdir); CHECK(N_GETUID,__NR_getuid); CHECK(N_GETGID,__NR_getgid);
CHECK(N_GETEUID,__NR_geteuid); CHECK(N_GETEGID,__NR_getegid); CHECK(N_SETSID,__NR_setsid);
CHECK(N_GETGROUPS,__NR_getgroups); CHECK(N_SETGROUPS,__NR_setgroups); CHECK(N_SETRESUID,__NR_setresuid); CHECK(N_SETRESGID,__NR_setresgid);
CHECK(N_PRCTL,__NR_prctl); CHECK(N_MOUNT,__NR_mount); CHECK(N_REBOOT,__NR_reboot);
CHECK(N_GETDENTS64,__NR_getdents64); CHECK(N_EXIT_GROUP,__NR_exit_group);
CHECK(N_OPENAT,__NR_openat); CHECK(N_DUP3,__NR_dup3);
CHECK(N_EPERM,EPERM); CHECK(N_ENOENT,ENOENT); CHECK(N_EINTR,EINTR);
CHECK(N_EIO,EIO); CHECK(N_ENOEXEC,ENOEXEC); CHECK(N_EBADF,EBADF);
CHECK(N_ECHILD,ECHILD); CHECK(N_EAGAIN,EAGAIN); CHECK(N_ENOMEM,ENOMEM);
CHECK(N_EACCES,EACCES); CHECK(N_EFAULT,EFAULT); CHECK(N_EBUSY,EBUSY);
CHECK(N_EEXIST,EEXIST); CHECK(N_ENODEV,ENODEV); CHECK(N_ENOTDIR,ENOTDIR);
CHECK(N_EISDIR,EISDIR); CHECK(N_EINVAL,EINVAL); CHECK(N_ENFILE,ENFILE);
CHECK(N_EMFILE,EMFILE); CHECK(N_ENOSPC,ENOSPC); CHECK(N_EROFS,EROFS);
CHECK(N_EPIPE,EPIPE); CHECK(N_ERANGE,ERANGE); CHECK(N_ENAMETOOLONG,ENAMETOOLONG);
CHECK(N_ENOSYS,ENOSYS); CHECK(N_ELOOP,ELOOP);
CHECK(N_AT_FDCWD,AT_FDCWD); CHECK(N_O_RDONLY,O_RDONLY); CHECK(N_O_RDWR,O_RDWR);
CHECK(N_O_NOCTTY,O_NOCTTY); CHECK(N_O_DIRECTORY,O_DIRECTORY); CHECK(N_O_CLOEXEC,O_CLOEXEC);
CHECK(N_MS_RDONLY,MS_RDONLY); CHECK(N_MS_NOSUID,MS_NOSUID); CHECK(N_MS_NODEV,MS_NODEV); CHECK(N_MS_NOEXEC,MS_NOEXEC);
CHECK(N_TCGETS,TCGETS); CHECK(N_TIOCSCTTY,TIOCSCTTY); CHECK(N_ISIG,ISIG); CHECK(N_ICANON,ICANON); CHECK(N_ECHO,ECHO);
CHECK(N_SIGINT,SIGINT); CHECK(N_SIGQUIT,SIGQUIT); CHECK(N_SIGTSTP,SIGTSTP);
CHECK(N_PR_SET_NO_NEW_PRIVS,PR_SET_NO_NEW_PRIVS); CHECK(N_PR_GET_NO_NEW_PRIVS,PR_GET_NO_NEW_PRIVS); CHECK(N_AT_RANDOM,AT_RANDOM);
CHECK(N_REBOOT_MAGIC1,LINUX_REBOOT_MAGIC1); CHECK(N_REBOOT_MAGIC2,LINUX_REBOOT_MAGIC2);
CHECK(N_REBOOT_RESTART,LINUX_REBOOT_CMD_RESTART); CHECK(N_REBOOT_POWEROFF,LINUX_REBOOT_CMD_POWER_OFF);
CHECK(sizeof(struct n_sigaction),sizeof(struct sigaction));
CHECK(offsetof(struct n_sigaction,flags),offsetof(struct sigaction,sa_flags));
CHECK(offsetof(struct n_sigaction,restorer),offsetof(struct sigaction,sa_restorer));
CHECK(offsetof(struct n_sigaction,mask),offsetof(struct sigaction,sa_mask));
CHECK(sizeof(struct n_termios),sizeof(struct termios));
CHECK(offsetof(struct n_termios,lflag),offsetof(struct termios,c_lflag));
CHECK(offsetof(struct n_termios,cc),offsetof(struct termios,c_cc));
CHECK(sizeof(struct n_utsname),sizeof(struct new_utsname));
CHECK(offsetof(struct n_utsname,release),offsetof(struct new_utsname,release));
CHECK(offsetof(struct n_utsname,machine),offsetof(struct new_utsname,machine));
