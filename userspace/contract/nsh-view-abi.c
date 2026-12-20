/* External ABI verification only; not linked into the operating environment. */
#include "nsh-view.h"
#include <asm/unistd.h>
#include <linux/fcntl.h>
#include <linux/stat.h>
#include <asm-generic/poll.h>
#include <asm/ioctls.h>
#include <asm/termbits.h>
#define CHECK(a,b) static_assert((a)==(b), #a " does not match the selected kernel ABI")
CHECK(N_VIEW_POLL,__NR_poll); CHECK(N_VIEW_STATX,__NR_statx);
CHECK(N_VIEW_O_PATH,O_PATH); CHECK(N_VIEW_O_NONBLOCK,O_NONBLOCK);
CHECK(N_VIEW_AT_EMPTY_PATH,AT_EMPTY_PATH); CHECK(N_VIEW_STATX_TYPE,STATX_TYPE);
CHECK(N_VIEW_S_IFMT,S_IFMT); CHECK(N_VIEW_S_IFREG,S_IFREG);
CHECK(N_VIEW_POLLIN,POLLIN); CHECK(N_VIEW_POLLERR,POLLERR);
CHECK(N_VIEW_POLLHUP,POLLHUP); CHECK(N_VIEW_POLLNVAL,POLLNVAL);
CHECK(N_VIEW_TCFLSH,TCFLSH); CHECK(N_VIEW_TCIFLUSH,TCIFLUSH);
CHECK(sizeof(struct n_view_statx),sizeof(struct statx));
CHECK(alignof(struct n_view_statx),alignof(struct statx));
CHECK(offsetof(struct n_view_statx,mask),offsetof(struct statx,stx_mask));
CHECK(offsetof(struct n_view_statx,mode),offsetof(struct statx,stx_mode));
CHECK(sizeof(((struct n_view_statx *)0)->mask),sizeof(((struct statx *)0)->stx_mask));
CHECK(sizeof(((struct n_view_statx *)0)->mode),sizeof(((struct statx *)0)->stx_mode));
CHECK(sizeof(struct n_view_pollfd),sizeof(struct pollfd));
CHECK(alignof(struct n_view_pollfd),alignof(struct pollfd));
CHECK(offsetof(struct n_view_pollfd,fd),offsetof(struct pollfd,fd));
CHECK(offsetof(struct n_view_pollfd,events),offsetof(struct pollfd,events));
CHECK(offsetof(struct n_view_pollfd,revents),offsetof(struct pollfd,revents));
