#include "nsh-terminal.h"
#include <asm-generic/termios.h>
#define CHECK(a,b) static_assert((a)==(b), #a " does not match the selected kernel ABI")
CHECK(N_EDIT_TCSETS,TCSETS); CHECK(N_EDIT_TIOCGWINSZ,TIOCGWINSZ);
CHECK(N_EDIT_IGNCR,IGNCR); CHECK(N_EDIT_INLCR,INLCR); CHECK(N_EDIT_ICRNL,ICRNL);
CHECK(N_EDIT_ISTRIP,ISTRIP); CHECK(N_EDIT_PARMRK,PARMRK);
CHECK(N_EDIT_IXON,IXON); CHECK(N_EDIT_IXOFF,IXOFF);
CHECK(N_EDIT_ECHONL,ECHONL); CHECK(N_EDIT_IEXTEN,IEXTEN);
CHECK(N_EDIT_VMIN,VMIN); CHECK(N_EDIT_VTIME,VTIME);
CHECK(sizeof(struct n_edit_winsize),sizeof(struct winsize));
CHECK(offsetof(struct n_edit_winsize,rows),offsetof(struct winsize,ws_row));
CHECK(offsetof(struct n_edit_winsize,columns),offsetof(struct winsize,ws_col));
CHECK(offsetof(struct n_edit_winsize,xpixel),offsetof(struct winsize,ws_xpixel));
CHECK(offsetof(struct n_edit_winsize,ypixel),offsetof(struct winsize,ws_ypixel));
CHECK(offsetof(struct n_termios,iflag),offsetof(struct termios,c_iflag));
CHECK(offsetof(struct n_termios,oflag),offsetof(struct termios,c_oflag));
CHECK(offsetof(struct n_termios,cflag),offsetof(struct termios,c_cflag));
CHECK(offsetof(struct n_termios,lflag),offsetof(struct termios,c_lflag));
CHECK(offsetof(struct n_termios,line),offsetof(struct termios,c_line));
CHECK(offsetof(struct n_termios,cc),offsetof(struct termios,c_cc));
CHECK(sizeof(struct n_termios),sizeof(struct termios));
