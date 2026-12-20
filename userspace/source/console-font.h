#ifndef NOCTURNE_CONSOLE_FONT_H
#define NOCTURNE_CONSOLE_FONT_H
#include "abi.h"
/* The native console ioctl contract is checked against the selected kernel. */
enum {
    N_KDFONTOP=0x4b72, N_GIO_UNIMAP=0x4b66, N_PIO_UNIMAP=0x4b67,
    N_PIO_UNIMAPCLR=0x4b68, N_FONT_SET=0, N_FONT_GET=1,
    N_FONT_WIDTH=12, N_FONT_HEIGHT=24, N_FONT_PITCH=32, N_FONT_SLOTS=256,
    N_FONT_ROW_BYTES=(N_FONT_WIDTH+7)/8,
    N_FONT_GLYPH_BYTES=N_FONT_ROW_BYTES*N_FONT_PITCH,
    N_FONT_STORAGE=N_FONT_SLOTS*N_FONT_GLYPH_BYTES, N_FONT_MAP_COUNT=207
};
struct n_console_font_op {
    uint32_t op, flags, width, height, charcount;
    uintptr_t data;
};
struct n_unipair { uint16_t unicode, fontpos; };
struct n_unimapdesc { uint16_t entry_ct; uintptr_t entries; };
struct n_unimapinit { uint16_t advised_hashsize, advised_hashstep, advised_hashlevel; };
#endif
