#include "runtime.h"
#include "module-abi.h"
#include "initial-module.h"
#include "console-font.h"
#include "console-bitmap.h"
/* The initial console has a disposable unprivileged identity. This is not an account database. */
#define SESSION_ID UINT32_C(65534)
/* Both diagnostics must be attempted, even if reporting the first fails.
 * A failed stderr stream must not prevent the secondary report or fatal stop. */
static void report_failure(const char *operation,long error,
                           const char *secondary_operation,long secondary_error)
{
    const long primary_report=n_error(operation,error);
    const long secondary_report=secondary_error<0?n_error(secondary_operation,secondary_error):0;
    if(primary_report<0 || secondary_report<0) {
        /* Fallback console reporting attempt; failure cannot permit
         * initialization to continue or create an endless reporting cycle. */
        (void)n_text(1,"Initialization stopped; console output failed\n");
    }
}
[[noreturn]] static void stop(const char *operation,long error,
                              const char *secondary_operation,long secondary_error)
{
    report_failure(operation,error,secondary_operation,secondary_error);
    /* Keep PID 1 alive; reclaim descendants if an error ends the session. */
    for(;;) {
        int status;
        const long child=n_wait(-1,&status);
        if(child<0) {
            if(child!=-N_ECHILD) report_failure("wait for descendants",child,NULL,0);
            (void)n_call0(N_PAUSE);
        }
    }
}
static void require(long result,const char *operation)
{
    if(result<0) stop(operation,result,NULL,0);
}
static void mount_fs(const char *type,const char *path,uintptr_t flags)
{
    require(n_call5(N_MOUNT,N_ARG(type),N_ARG(path),N_ARG(type),flags,0),path);
}
/* The initial module is a build-selected, root-owned initial filesystem input.
 * No command-session input can reach this privileged operation. Do not ignore
 * signature, version or relocation checks; require actual kernel enforcement. */
static void load_initial_module(void)
{
    const long sigfd=n_call4(N_OPENAT,N_ARG(N_AT_FDCWD),
        N_ARG("/sys/module/module/parameters/sig_enforce"),
        N_O_RDONLY|N_O_CLOEXEC|N_O_NOFOLLOW,0);
    require(sigfd,"open module signature policy");
    char policy[3];
    size_t used=0;
    while(used<sizeof(policy)) {
        const long count=n_call3(N_READ,N_ARG(sigfd),N_ARG(policy+used),sizeof(policy)-used);
        if(count==-N_EINTR) continue;
        if(count<0 || (unsigned long)count>sizeof(policy)-used) {
            const long closed=n_call1(N_CLOSE,N_ARG(sigfd));
            stop("read module signature policy",count<0?count:-N_EIO,
                "close module signature policy",closed);
        }
        if(count==0) break;
        used+=(size_t)count;
    }
    const long policy_closed=n_call1(N_CLOSE,N_ARG(sigfd));
    if(used!=2 || policy[0]!='Y' || policy[1]!='\n')
        stop("module signature enforcement is not enabled",-N_EPERM,
            "close module signature policy",policy_closed);
    require(policy_closed,"close module signature policy");
    const long fd=n_call4(N_OPENAT,N_ARG(N_AT_FDCWD),N_ARG(N_INITIAL_MODULE_PATH),
        N_O_RDONLY|N_O_CLOEXEC|N_O_NOFOLLOW,0);
    require(fd,"open initial module");
    const long loaded=n_call3(N_FINIT_MODULE,N_ARG(fd),N_ARG(""),N_MODULE_INIT_COMPRESSED_FILE);
    const long closed=n_call1(N_CLOSE,N_ARG(fd));
    if(loaded!=0) stop("load signed initial module",loaded<0?loaded:-N_EIO,
        "close initial module",closed);
    require(closed,"close initial module");
    require(n_text(1,"Nocturne: signed initial module loaded: " N_INITIAL_MODULE_NAME "\n"),
        "write initial module status");
}
[[noreturn]] static void child_failure(const char *operation,long result)
{
    if(n_error(operation,result)<0) n_exit(125);
    n_exit(126);
}
static void child_require(long result,const char *operation)
{
    if(result<0) child_failure(operation,result);
}
/* Install and read back the approved bitmap and Unicode mapping on tty1,
 * before dropping the console session's privileges. No userspace font engine
 * or privileged font command is needed by the unprivileged session. */
static void load_console_font(void)
{
    struct n_console_font_op op={N_FONT_SET,0,N_FONT_WIDTH,N_FONT_HEIGHT,N_FONT_SLOTS,N_ARG(n_console_bitmap)};
    child_require(n_call3(N_IOCTL,0,N_KDFONTOP,N_ARG(&op)),"install Nocturne console font");
    struct n_unimapinit clear={0,0,0};
    child_require(n_call3(N_IOCTL,0,N_PIO_UNIMAPCLR,N_ARG(&clear)),"clear console Unicode map");
    struct n_unimapdesc map={N_FONT_MAP_COUNT,N_ARG(n_console_map)};
    child_require(n_call3(N_IOCTL,0,N_PIO_UNIMAP,N_ARG(&map)),"install Nocturne Unicode map");
    uint8_t bitmap[N_FONT_STORAGE];
    op=(struct n_console_font_op){N_FONT_GET,0,N_FONT_WIDTH,N_FONT_HEIGHT,N_FONT_SLOTS,N_ARG(bitmap)};
    child_require(n_call3(N_IOCTL,0,N_KDFONTOP,N_ARG(&op)),"read back console font");
    if(op.width!=N_FONT_WIDTH || op.height!=N_FONT_HEIGHT || op.charcount!=N_FONT_SLOTS)
        child_failure("console font dimensions",-N_EIO);
    /* Only visible raster rows are defined by the font driver. The 32-row
     * kernel ABI pitch is retained, including for our 24-row cell. */
    for(size_t slot=0;slot<N_FONT_SLOTS;++slot) {
        const size_t offset=slot*N_FONT_GLYPH_BYTES;
        for(size_t i=0;i<N_FONT_HEIGHT*N_FONT_ROW_BYTES;++i)
            if(bitmap[offset+i]!=n_console_bitmap[offset+i]) child_failure("console font readback",-N_EIO);
    }
    struct n_unipair entries[N_FONT_MAP_COUNT];
    map=(struct n_unimapdesc){N_FONT_MAP_COUNT,N_ARG(entries)};
    child_require(n_call3(N_IOCTL,0,N_GIO_UNIMAP,N_ARG(&map)),"read back console Unicode map");
    if(map.entry_ct!=N_FONT_MAP_COUNT) child_failure("console Unicode map count",-N_EIO);
    for(size_t i=0;i<N_FONT_MAP_COUNT;++i) {
        if(entries[i].unicode!=n_console_map[i].unicode || entries[i].fontpos!=n_console_map[i].fontpos)
            child_failure("console Unicode map readback",-N_EIO);
    }
}
[[noreturn]] static void start_session(void)
{
    child_require(n_call0(N_SETSID),"create console session");
    const long fd=n_call4(N_OPENAT,N_ARG(N_AT_FDCWD),N_ARG("/dev/tty1"),N_O_RDWR|N_O_NOCTTY,0);
    child_require(fd,"open initial virtual terminal");
    child_require(n_call3(N_IOCTL,N_ARG(fd),N_TIOCSCTTY,0),"acquire controlling terminal");
    for(unsigned i=0;i<3;++i) {
        if((unsigned long)fd!=i) child_require(n_call3(N_DUP3,N_ARG(fd),i,0),"attach console descriptor");
    }
    if(fd>2) child_require(n_call1(N_CLOSE,N_ARG(fd)),"close extra console descriptor");
    load_console_font();
    child_require(n_call2(N_SETGROUPS,0,0),"remove supplementary groups");
    child_require(n_call3(N_SETRESGID,SESSION_ID,SESSION_ID,SESSION_ID),"set session group");
    child_require(n_call3(N_SETRESUID,SESSION_ID,SESSION_ID,SESSION_ID),"set session identity");
    child_require(n_call5(N_PRCTL,N_PR_SET_NO_NEW_PRIVS,1,0,0,0),"prevent privilege acquisition");
    if(n_call0(N_GETUID)!=SESSION_ID || n_call0(N_GETEUID)!=SESSION_ID ||
       n_call0(N_GETGID)!=SESSION_ID || n_call0(N_GETEGID)!=SESSION_ID) child_failure("session identity",-N_EINVAL);
    char name[]="nsh";
    char *const argv[]={name,NULL};
    char *const env[]={NULL};
    child_failure("execute nsh",n_call3(N_EXECVE,N_ARG("/bin/nsh"),N_ARG(argv),N_ARG(env)));
}
int n_main(int argc,char *const argv[])
{
    (void)argc; (void)argv;
    if(n_call0(N_GETPID)!=1) return 126;
    require(n_text(1,"Nocturne: initializing RAM-root userspace\n"),"write initialization status");
    mount_fs("devtmpfs","/dev",N_MS_NOSUID|N_MS_NOEXEC);
    mount_fs("proc","/proc",N_MS_RDONLY|N_MS_NOSUID|N_MS_NODEV|N_MS_NOEXEC);
    mount_fs("sysfs","/sys",N_MS_RDONLY|N_MS_NOSUID|N_MS_NODEV|N_MS_NOEXEC);
    load_initial_module();
    const long session=n_call0(N_FORK);
    require(session,"create command session");
    if(session==0) start_session();
    for(;;) {
        int status;
        const long child=n_wait(-1,&status);
        require(child,"wait for command session");
        if(child!=session) continue;
        if((status&127)!=0) stop("command session terminated by signal",(long)(status&127),NULL,0);
        const int code=(status>>8)&255;
        if(code!=N_SESSION_POWEROFF && code!=N_SESSION_REBOOT) stop("command session ended unexpectedly",code,NULL,0);
        require(n_text(1,code==N_SESSION_REBOOT?"Nocturne: restarting\n":"Nocturne: powering off\n"),"write shutdown status");
        const long result=n_call4(N_REBOOT,N_REBOOT_MAGIC1,N_REBOOT_MAGIC2,
            code==N_SESSION_REBOOT?N_REBOOT_RESTART:N_REBOOT_POWEROFF,0);
        stop("power transition returned",result,NULL,0);
    }
}
