#include <stdio.h>
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#if !defined(__STDC_VERSION__) || __STDC_VERSION__ != 202311L
#error Finalized C23 is required for the external build-time rasterizer adapter
#endif
/* The source has a 2048-unit em and 1024-unit fixed advance. A 24-pixel
 * unhinted em yields a 12-pixel cell and an 18-pixel baseline. No outline
 * changes, synthetic emboldening, hinting, scaling per glyph or cropping. */
enum { WIDTH=12, HEIGHT=24, BASELINE=18, PITCH=32, SLOTS=256,
       ROW_BYTES=(WIDTH+7)/8, GLYPH_BYTES=ROW_BYTES*PITCH,
       STORAGE=SLOTS*GLYPH_BYTES, MAP_COUNT=207 };
struct pair { uint16_t unicode, slot; };
static const uint16_t supplemental[]={0x2500,0x2502,0x250c,0x2510,0x2514,
    0x2518,0x251c,0x2524,0x252c,0x2534,0x253c,0x2588,0x2591,0x2592,0x2593};
static_assert(95+96+sizeof(supplemental)/sizeof(supplemental[0])+1==MAP_COUNT);
static bool rasterize(FT_Face face,struct pair p,uint8_t *bitmap)
{
    const FT_UInt glyph=FT_Get_Char_Index(face,(FT_ULong)p.unicode);
    if(glyph==0 || FT_Load_Glyph(face,glyph,FT_LOAD_NO_HINTING|FT_LOAD_NO_BITMAP|FT_LOAD_NO_AUTOHINT)!=0) return false;
    const FT_GlyphSlot g=face->glyph;
    if(g->format!=FT_GLYPH_FORMAT_OUTLINE || g->advance.x!=WIDTH*64L || g->advance.y!=0) return false;
    if(FT_Render_Glyph(g,FT_RENDER_MODE_MONO)!=0) return false;
    const FT_Bitmap *b=&g->bitmap;
    if(b->width>64u || b->rows>64u || b->pitch<0) return false;
    const bool blank=p.unicode==0x20u || p.unicode==0xa0u;
    if(b->width==0 || b->rows==0) return blank;
    if(b->pixel_mode!=FT_PIXEL_MODE_MONO || b->buffer==NULL || (unsigned)b->pitch<(b->width+7u)/8u) return false;
    bool ink=false;
    for(unsigned y=0;y<b->rows;++y) {
        const unsigned char *row=b->buffer+(size_t)y*(size_t)b->pitch;
        for(unsigned x=0;x<b->width;++x) {
            if((row[x/8u]&(0x80u>>(x%8u)))==0) continue;
            const long px=(long)g->bitmap_left+(long)x;
            const long py=(long)BASELINE-(long)g->bitmap_top+(long)y;
            if(px<0 || px>=WIDTH || py<0 || py>=HEIGHT) return false;
            const size_t i=(size_t)p.slot*GLYPH_BYTES+(size_t)py*ROW_BYTES+(size_t)px/8u;
            bitmap[i]|=(uint8_t)(0x80u>>((unsigned long)px%8u));
            ink=true;
        }
    }
    return ink!=blank;
}
int main(int argc,char **argv)
{
    if(argc!=3) { fputs("Usage: console-font-generator FONT OUTPUT\n",stderr); return 2; }
    FT_Library lib;
    if(FT_Init_FreeType(&lib)!=0) { fputs("Font rasterizer initialization failed\n",stderr); return 1; }
    FT_Face face;
    if(FT_New_Face(lib,argv[1],0,&face)!=0) {
        if(FT_Done_FreeType(lib)!=0) fputs("Font library release failed\n",stderr);
        fputs("Font open failed\n",stderr); return 1;
    }
    bool ok=FT_IS_SCALABLE(face) && face->units_per_EM==2048u &&
        FT_Select_Charmap(face,FT_ENCODING_UNICODE)==0 && FT_Set_Pixel_Sizes(face,0,HEIGHT)==0;
    struct pair map[MAP_COUNT]; size_t count=0;
    for(unsigned i=32;i<127;++i) map[count++]=(struct pair){(uint16_t)i,(uint16_t)i};
    for(unsigned i=160;i<256;++i) map[count++]=(struct pair){(uint16_t)i,(uint16_t)i};
    for(size_t i=0;i<sizeof(supplemental)/sizeof(supplemental[0]);++i)
        map[count++]=(struct pair){supplemental[i],(uint16_t)i};
    map[count++]=(struct pair){0xfffdu,127u};
    if(count!=MAP_COUNT) ok=false;
    uint8_t bitmap[STORAGE]={0};
    for(size_t i=0;ok && i<count;++i) {
        if(!rasterize(face,map[i],bitmap)) {
            fprintf(stderr,"Glyph U+%04X: missing ink, raster bounds or advance mismatch\n",(unsigned)map[i].unicode);
            ok=false;
        }
    }
    if(FT_Done_Face(face)!=0) { fputs("Font face release failed\n",stderr); ok=false; }
    if(FT_Done_FreeType(lib)!=0) { fputs("Font library release failed\n",stderr); ok=false; }
    if(!ok) { fputs("Console derivation rejected; master preserved\n",stderr); return 1; }
    FILE *out=fopen(argv[2],"wx");
    if(out==NULL) { perror("Create generated console bitmap"); return 1; }
    ok=fputs("/* Generated console resource; do not edit. */\nstatic const uint8_t n_console_bitmap[N_FONT_STORAGE]={\n",out)>=0;
    for(size_t i=0;ok && i<sizeof(bitmap);++i)
        if(bitmap[i]!=0) ok=fprintf(out,"[%zu]=0x%02X,\n",i,(unsigned)bitmap[i])>=0;
    if(ok) ok=fputs("};\nstatic const struct n_unipair n_console_map[N_FONT_MAP_COUNT]={\n",out)>=0;
    for(size_t i=0;ok && i<count;++i)
        ok=fprintf(out,"{0x%04X,%u},\n",(unsigned)map[i].unicode,(unsigned)map[i].slot)>=0;
    if(ok) ok=fputs("};\n",out)>=0;
    if(fclose(out)!=0) ok=false;
    if(!ok) fputs("Write generated console bitmap failed\n",stderr);
    return ok?0:1;
}
