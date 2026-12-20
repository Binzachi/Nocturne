#include "runtime.h"
/* Read an explicitly selected file and write its bytes to the command output. */
int n_main(int argc,char *const argv[])
{
    if(argc!=2) return n_text(2,"Usage: cat PATH\n")<0?125:2;
    const long fd=n_call4(N_OPENAT,N_ARG(N_AT_FDCWD),N_ARG(argv[1]),N_O_RDONLY|N_O_CLOEXEC,0);
    if(fd<0) return n_error("cat open",fd)<0?125:1;
    char block[4096];
    long error=0;
    const char *operation="cat read";
    for(;;) {
        const long count=n_call3(N_READ,N_ARG(fd),N_ARG(block),sizeof(block));
        if(count==-N_EINTR) continue;
        if(count<0) { error=count; break; }
        if(count==0) break;
        if((unsigned long)count>sizeof(block)) { error=-N_EIO; break; }
        const long written=n_write(1,block,(size_t)count);
        if(written<0) { error=written; operation="cat write"; break; }
    }
    const long closed=n_call1(N_CLOSE,N_ARG(fd));
    int result=0;
    if(error<0) result=n_error(operation,error)<0?125:1;
    if(closed<0) {
        if(n_error("cat close",closed)<0) result=125;
        else if(result==0) result=1;
    }
    return result;
}
