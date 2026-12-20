/* External ABI examination only; never linked into the operating environment. */
#include "nsh-pipeline.h"
#include <asm/unistd.h>
#include <asm/ioctls.h>
#include <asm/signal.h>
#include <linux/wait.h>
#include <linux/types.h>
#define CHECK(a,b) static_assert((a)==(b), #a " does not match the selected kernel ABI")
CHECK(N_PIPE_PIPE2,__NR_pipe2); CHECK(N_PIPE_SETPGID,__NR_setpgid);
CHECK(N_PIPE_GETPGRP,__NR_getpgrp); CHECK(N_PIPE_KILL,__NR_kill);
CHECK(N_PIPE_SIGPROCMASK,__NR_rt_sigprocmask);
CHECK(N_PIPE_SIG_BLOCK,SIG_BLOCK); CHECK(N_PIPE_SIG_SETMASK,SIG_SETMASK);
CHECK(N_PIPE_SIGKILL,SIGKILL); CHECK(N_PIPE_SIGPIPE,SIGPIPE); CHECK(N_PIPE_SIGTTOU,SIGTTOU);
CHECK(N_PIPE_TIOCGPGRP,TIOCGPGRP); CHECK(N_PIPE_TIOCSPGRP,TIOCSPGRP);
CHECK(N_PIPE_WNOHANG,WNOHANG); CHECK(N_PIPE_WUNTRACED,WUNTRACED);
CHECK(sizeof(uint64_t),sizeof(sigset_t)); CHECK(sizeof(int),sizeof(__kernel_pid_t));
