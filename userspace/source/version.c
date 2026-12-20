#include "runtime.h"
int n_main(int argc,char *const argv[])
{
    (void)argv;
    if(argc!=1) return n_text(2,"Usage: version\n")<0?125:2;
    struct n_utsname identity;
    const long result=n_call1(N_UNAME,N_ARG(&identity));
    if(result<0) return n_error("kernel identity",result)<0?125:1;
    /* The kernel supplies fixed-width, terminated identity fields. */
    if(identity.release[64]!=0 || identity.machine[64]!=0) return n_error("kernel identity bounds",-N_EIO)<0?125:1;
    long rc=n_text(1,"Nocturne kernel release: ");
    if(rc==0) rc=n_text(1,identity.release);
    if(rc==0) rc=n_text(1,"\nArchitecture: ");
    if(rc==0) rc=n_text(1,identity.machine);
    if(rc==0) rc=n_text(1,"\n");
    return rc<0?125:0;
}
