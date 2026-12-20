#include "console-font.h"
#include <linux/kd.h>
#define CHECK(a,b) static_assert((a)==(b), #a " does not match the selected kernel ABI")
CHECK(N_KDFONTOP,KDFONTOP); CHECK(N_GIO_UNIMAP,GIO_UNIMAP);
CHECK(N_PIO_UNIMAP,PIO_UNIMAP); CHECK(N_PIO_UNIMAPCLR,PIO_UNIMAPCLR);
CHECK(N_FONT_SET,KD_FONT_OP_SET); CHECK(N_FONT_GET,KD_FONT_OP_GET);
CHECK(sizeof(struct n_console_font_op),sizeof(struct console_font_op));
CHECK(offsetof(struct n_console_font_op,op),offsetof(struct console_font_op,op));
CHECK(offsetof(struct n_console_font_op,flags),offsetof(struct console_font_op,flags));
CHECK(offsetof(struct n_console_font_op,width),offsetof(struct console_font_op,width));
CHECK(offsetof(struct n_console_font_op,height),offsetof(struct console_font_op,height));
CHECK(offsetof(struct n_console_font_op,charcount),offsetof(struct console_font_op,charcount));
CHECK(offsetof(struct n_console_font_op,data),offsetof(struct console_font_op,data));
CHECK(sizeof(struct n_unipair),sizeof(struct unipair));
CHECK(offsetof(struct n_unipair,unicode),offsetof(struct unipair,unicode));
CHECK(offsetof(struct n_unipair,fontpos),offsetof(struct unipair,fontpos));
CHECK(sizeof(struct n_unimapdesc),sizeof(struct unimapdesc));
CHECK(offsetof(struct n_unimapdesc,entry_ct),offsetof(struct unimapdesc,entry_ct));
CHECK(offsetof(struct n_unimapdesc,entries),offsetof(struct unimapdesc,entries));
CHECK(sizeof(struct n_unimapinit),sizeof(struct unimapinit));
CHECK(offsetof(struct n_unimapinit,advised_hashsize),offsetof(struct unimapinit,advised_hashsize));
CHECK(offsetof(struct n_unimapinit,advised_hashstep),offsetof(struct unimapinit,advised_hashstep));
CHECK(offsetof(struct n_unimapinit,advised_hashlevel),offsetof(struct unimapinit,advised_hashlevel));
