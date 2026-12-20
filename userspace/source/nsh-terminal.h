#ifndef NOCTURNE_NSH_TERMINAL_H
#define NOCTURNE_NSH_TERMINAL_H
#include "abi.h"
/* Native terminal values are checked by the separate editor ABI producer. */
enum {
    N_EDIT_TCSETS=0x5402, N_EDIT_TIOCGWINSZ=0x5413,
    N_EDIT_IGNCR=0000200, N_EDIT_INLCR=0000100, N_EDIT_ICRNL=0000400,
    N_EDIT_ISTRIP=0000040, N_EDIT_PARMRK=0000010,
    N_EDIT_IXON=0002000, N_EDIT_IXOFF=0010000,
    N_EDIT_ECHONL=0000100, N_EDIT_IEXTEN=0100000,
    N_EDIT_VMIN=6, N_EDIT_VTIME=5
};
struct n_edit_winsize { uint16_t rows, columns, xpixel, ypixel; };
#endif
