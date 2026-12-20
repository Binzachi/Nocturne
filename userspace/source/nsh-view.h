#ifndef NOCTURNE_NSH_VIEW_H
#define NOCTURNE_NSH_VIEW_H
#include "abi.h"
/* Independently checked native interfaces for pinned-file inspection and
 * cancellation during active reading. */
enum {
    N_VIEW_POLL=7, N_VIEW_STATX=332,
    N_VIEW_O_PATH=010000000, N_VIEW_O_NONBLOCK=00004000,
    N_VIEW_AT_EMPTY_PATH=0x1000, N_VIEW_STATX_TYPE=1,
    N_VIEW_S_IFMT=0170000, N_VIEW_S_IFREG=0100000,
    N_VIEW_POLLIN=1, N_VIEW_POLLERR=8, N_VIEW_POLLHUP=16, N_VIEW_POLLNVAL=32,
    N_VIEW_TCFLSH=0x540b, N_VIEW_TCIFLUSH=0
};
struct n_view_pollfd { int32_t fd; int16_t events,revents; };
/* Only mask and mode are consumed. All other returned bytes have storage,
 * with the exact public object size and alignment checked at build time. */
struct n_view_statx {
    uint32_t mask;
    uint8_t before_mode[24];
    uint16_t mode,spare;
    uint64_t remainder[28];
};
#endif
