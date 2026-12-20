#include "runtime.h"
/* The initial stack and syscall instruction are the architecture-specific boundary. */
__asm__(".pushsection .text.start,\"ax\",@progbits\n"
        ".globl _start\n.type _start,@function\n_start:\n"
        "endbr64\nxor %ebp,%ebp\nmov %rsp,%rdi\nand $-16,%rsp\ncall n_start\nud2\n"
        ".size _start,.-_start\n.popsection\n");
uintptr_t __stack_chk_guard;
[[noreturn, gnu::no_stack_protector, gnu::used]] void n_start(const uintptr_t *stack);
[[noreturn, gnu::no_stack_protector]] void __stack_chk_fail(void);
void *memcpy(void *restrict dst, const void *restrict src, size_t n);
void *memmove(void *dst, const void *src, size_t n);
void *memset(void *dst, int value, size_t n);
int memcmp(const void *a, const void *b, size_t n);
[[noreturn]] void n_exit(int status)
{
    (void)n_call1(N_EXIT_GROUP, N_ARG(status));
    __builtin_trap();
}
[[noreturn, gnu::no_stack_protector]] void __stack_chk_fail(void)
{
    static const char message[]="Nocturne: stack integrity failure\n";
    (void)n_call3(N_WRITE,2,N_ARG(message),sizeof(message)-1);
    n_exit(127);
}
[[noreturn, gnu::no_stack_protector, gnu::used]] void n_start(const uintptr_t *stack)
{
    const uintptr_t count=stack[0];
    if (count>(uintptr_t)INT32_MAX) n_exit(127);
    char *const *argv=(char *const *)(stack+1);
    /* The kernel supplies a terminated argument vector, environment and auxiliary vector. */
    if (stack[count+1]!=0) n_exit(127);
    const uintptr_t *aux=stack+count+2;
    while (*aux!=0) ++aux;
    ++aux;
    const uint8_t *random_bytes=NULL;
    for (;aux[0]!=0;aux+=2) {
        if (aux[0]==N_AT_RANDOM) {
            if (random_bytes!=NULL || aux[1]==0) n_exit(127);
            random_bytes=(const uint8_t *)aux[1];
        }
    }
    if (random_bytes==NULL) n_exit(127);
    uintptr_t guard=0;
    for (size_t i=0;i<sizeof(guard);++i) guard|=(uintptr_t)random_bytes[i]<<(i*8u);
    if (guard==0) n_exit(127);
    __stack_chk_guard=guard;
    n_exit(n_main((int)count,argv));
}
void *memcpy(void *restrict dst, const void *restrict src, size_t n)
{
    unsigned char *d=dst; const unsigned char *s=src;
    for(size_t i=0;i<n;++i) d[i]=s[i];
    return dst;
}
void *memmove(void *dst, const void *src, size_t n)
{
    unsigned char *d=dst; const unsigned char *s=src;
    if (N_ARG(d)<=N_ARG(s) || N_ARG(d)-N_ARG(s)>=n) {
        for(size_t i=0;i<n;++i) d[i]=s[i];
    } else {
        while(n!=0) { --n; d[n]=s[n]; }
    }
    return dst;
}
void *memset(void *dst, int value, size_t n)
{
    unsigned char *d=dst;
    for(size_t i=0;i<n;++i) d[i]=(unsigned char)value;
    return dst;
}
int memcmp(const void *a, const void *b, size_t n)
{
    const unsigned char *p=a,*q=b;
    for(size_t i=0;i<n;++i) if(p[i]!=q[i]) return (int)p[i]-(int)q[i];
    return 0;
}
size_t n_length(const char *text)
{
    const char *p=text;
    while(*p!='\0') ++p;
    return (size_t)(p-text);
}
bool n_equal(const char *a,const char *b)
{
    while(*a==*b) { if(*a=='\0') return true; ++a; ++b; }
    return false;
}
long n_write(unsigned fd,const char *text,size_t size)
{
    while(size!=0) {
        const long result=n_call3(N_WRITE,fd,N_ARG(text),size);
        if(result==-N_EINTR) continue;
        if(result<0) return result;
        if(result==0 || (unsigned long)result>size) return -N_EIO;
        text+=(size_t)result; size-=(size_t)result;
    }
    return 0;
}
long n_text(unsigned fd,const char *text) { return n_write(fd,text,n_length(text)); }
long n_number(unsigned fd,unsigned long value)
{
    char digits[20]; size_t pos=sizeof(digits);
    do { digits[--pos]=(char)('0'+(int)(value%10)); value/=10; } while(value!=0);
    return n_write(fd,digits+pos,sizeof(digits)-pos);
}
long n_error(const char *operation,long result)
{
    long rc=n_text(2,operation);
    if(rc==0) rc=n_text(2,": error ");
    if(rc==0) rc=n_number(2,result<0 ? 0UL-(unsigned long)result : (unsigned long)result);
    if(rc==0 && result<0) {
        switch(result) {
            case -N_EPERM: rc=n_write(2," (operation not permitted)",sizeof(" (operation not permitted)")-1); break;
            case -N_ENOENT: rc=n_write(2," (no such file or directory)",sizeof(" (no such file or directory)")-1); break;
            case -N_EINTR: rc=n_write(2," (interrupted operation)",sizeof(" (interrupted operation)")-1); break;
            case -N_EIO: rc=n_write(2," (input/output failure)",sizeof(" (input/output failure)")-1); break;
            case -N_ENOEXEC: rc=n_write(2," (unsupported executable format)",sizeof(" (unsupported executable format)")-1); break;
            case -N_EBADF: rc=n_write(2," (invalid file descriptor)",sizeof(" (invalid file descriptor)")-1); break;
            case -N_ECHILD: rc=n_write(2," (no child process)",sizeof(" (no child process)")-1); break;
            case -N_EAGAIN: rc=n_write(2," (resource temporarily unavailable)",sizeof(" (resource temporarily unavailable)")-1); break;
            case -N_ENOMEM: rc=n_write(2," (insufficient memory)",sizeof(" (insufficient memory)")-1); break;
            case -N_EACCES: rc=n_write(2," (permission denied)",sizeof(" (permission denied)")-1); break;
            case -N_EFAULT: rc=n_write(2," (invalid memory address)",sizeof(" (invalid memory address)")-1); break;
            case -N_EBUSY: rc=n_write(2," (resource busy)",sizeof(" (resource busy)")-1); break;
            case -N_EEXIST: rc=n_write(2," (file or object already exists)",sizeof(" (file or object already exists)")-1); break;
            case -N_ENODEV: rc=n_write(2," (device unavailable)",sizeof(" (device unavailable)")-1); break;
            case -N_ENOTDIR: rc=n_write(2," (not a directory)",sizeof(" (not a directory)")-1); break;
            case -N_EISDIR: rc=n_write(2," (is a directory)",sizeof(" (is a directory)")-1); break;
            case -N_EINVAL: rc=n_write(2," (invalid argument)",sizeof(" (invalid argument)")-1); break;
            case -N_ENFILE: rc=n_write(2," (system file table full)",sizeof(" (system file table full)")-1); break;
            case -N_EMFILE: rc=n_write(2," (process file descriptor limit reached)",sizeof(" (process file descriptor limit reached)")-1); break;
            case -N_ENOSPC: rc=n_write(2," (no space available)",sizeof(" (no space available)")-1); break;
            case -N_EROFS: rc=n_write(2," (read-only filesystem)",sizeof(" (read-only filesystem)")-1); break;
            case -N_EPIPE: rc=n_write(2," (broken pipe)",sizeof(" (broken pipe)")-1); break;
            case -N_ERANGE: rc=n_write(2," (result or buffer out of range)",sizeof(" (result or buffer out of range)")-1); break;
            case -N_ENAMETOOLONG: rc=n_write(2," (path or name too long)",sizeof(" (path or name too long)")-1); break;
            case -N_ENOSYS: rc=n_write(2," (operation not implemented)",sizeof(" (operation not implemented)")-1); break;
            case -N_ELOOP: rc=n_write(2," (too many symbolic link traversals)",sizeof(" (too many symbolic link traversals)")-1); break;
            default: break;
        }
    }
    if(rc==0) rc=n_text(2,"\n");
    return rc;
}
long n_wait(long pid,int *status)
{
    long result;
    do { result=n_call4(N_WAIT4,N_ARG(pid),N_ARG(status),0,0); } while(result==-N_EINTR);
    return result;
}
long n_signal(int signal,bool ignore)
{
    const struct n_sigaction action={.handler=ignore?1u:0u,.flags=0,.restorer=0,.mask=0};
    return n_call4(N_SIGACTION,N_ARG(signal),N_ARG(&action),0,sizeof(action.mask));
}
