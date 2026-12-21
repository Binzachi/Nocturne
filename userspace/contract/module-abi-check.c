/* Public kernel ABI examination only; not linked into the initial environment. */
#include "module-abi.h"
#include "unistd_64.h"
#include "module.h"
#include <linux/fcntl.h>
static_assert(N_FINIT_MODULE == __NR_finit_module);
static_assert(N_O_NOFOLLOW == O_NOFOLLOW);
static_assert(N_MODULE_INIT_COMPRESSED_FILE == MODULE_INIT_COMPRESSED_FILE);
