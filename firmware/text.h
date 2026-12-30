/* SPDX-License-Identifier: GPL-3.0-only */
/* Small font and line renderer adapted from MASHINA LOADER src/ui/main.c. */
static const uint8_t font[][7]={
 {14,17,17,31,17,17,17},{30,17,17,30,17,17,30},{14,17,16,16,16,17,14},
 {30,17,17,17,17,17,30},{31,16,16,30,16,16,31},{31,16,16,30,16,16,16},
 {14,17,16,23,17,17,15},{17,17,17,31,17,17,17},{14,4,4,4,4,4,14},
 {7,2,2,2,18,18,12},{17,18,20,24,20,18,17},{16,16,16,16,16,16,31},
 {17,27,21,21,17,17,17},{17,25,21,19,17,17,17},{14,17,17,17,17,17,14},
 {30,17,17,30,16,16,16},{14,17,17,17,21,18,13},{30,17,17,30,20,18,17},
 {15,16,16,14,1,1,30},{31,4,4,4,4,4,4},{17,17,17,17,17,17,14},
 {17,17,17,17,17,10,4},{17,17,17,21,21,21,10},{17,17,10,4,10,17,17},
 {17,17,10,4,4,4,4},{31,1,2,4,8,16,31},
 {14,17,19,21,25,17,14},{4,12,4,4,4,4,14},{14,17,1,2,4,8,31},
 {30,1,1,14,1,1,30},{2,6,10,18,31,2,2},{31,16,16,30,1,1,30},
 {14,16,16,30,17,17,14},{31,1,2,4,8,8,8},{14,17,17,14,17,17,14},
 {14,17,17,15,1,1,14},{0,0,0,31,0,0,0},{0,4,4,0,4,4,0},
 {0,0,0,0,0,6,6},{1,2,2,4,8,8,16},{0,0,0,0,0,0,0},
 {14,17,1,2,4,0,4},{0,0,0,0,0,0,31},{0,4,4,31,4,4,0},
 {0,0,9,22,0,0,0},{2,4,8,8,8,4,2},{8,4,2,2,2,4,8},
 {14,8,8,8,8,8,14},{14,2,2,2,2,2,14},{4,4,4,4,4,0,4},
 {4,4,8,0,0,0,0},{12,18,20,8,21,18,13},{0,0,0,0,0,4,8},
 {0,0,31,0,31,0,0},{10,10,31,10,31,10,10},{14,17,23,21,23,16,14},
 {17,2,4,8,16,17,0},{4,15,20,14,5,30,4}
};
static unsigned glyph(char c){if(c>='A'&&c<='Z')return (unsigned)(c-'A');if(c>='0'&&c<='9')return 26u+(unsigned)(c-'0');switch(c){case '-':return 36;case ':':return 37;case '.':return 38;case '/':return 39;case ' ':return 40;case '?':return 41;case '_':return 42;case '+':return 43;case '~':return 44;case '(':return 45;case ')':return 46;case '[':return 47;case ']':return 48;case '!':return 49;case '\'':return 50;case '&':return 51;case ',':return 52;case '=':return 53;case '#':return 54;case '@':return 55;case '%':return 56;case 36:return 57;default:return 41;}}
static uint16_t rowpixels[240*8] __attribute__((aligned(4)));
static void textline_bg(unsigned y,const char *s,uint16_t color,uint16_t bg,unsigned scale){
    unsigned h=8u*scale;uint16_t swap=(uint16_t)((color>>8)|(color<<8));
    uint16_t bgswap=(uint16_t)((bg>>8)|(bg<<8));
    /* Draw eight rows at a time. Only the boot title uses scale 2; this
       releases 3840 bytes of RAM without adding playback LCD transfers. */
    for(unsigned band=0;band<h;band+=8u){
        lcd_sync();
        if(!bg)memset(rowpixels,0,sizeof rowpixels);
        else for(unsigned i=0;i<240u*8u;i++)rowpixels[i]=bgswap;
        for(unsigned j=0;s[j]&&j<240u/(6u*scale);j++){
            const uint8_t *g=font[glyph(s[j])];
            for(unsigned r=0;r<7;r++)for(unsigned x=0;x<5;x++)if(g[r]&(16u>>x))
                for(unsigned dy=0;dy<scale;dy++)for(unsigned dx=0;dx<scale;dx++){
                    unsigned yy=r*scale+dy;
                    if(yy>=band&&yy<band+8u)
                        rowpixels[(yy-band)*240+j*6*scale+x*scale+dx]=swap;
                }
        }
        lcd_blit(0,y+band,240,8,rowpixels);lcd_sync();
    }

}
static void textline(unsigned y,const char *s,uint16_t color,unsigned scale){textline_bg(y,s,color,0,scale);}
