/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAMER_MIXER_UI_H
#define STREAMER_MIXER_UI_H
/* The 240px display fits five 48px columns of four double-size glyphs.
   Each track is one retained text row, so a knob changes only the differing
   glyphs of its own value. No extra cache slots or framebuffer are needed. */
static void ui_mixer_header(uint16_t fg,uint16_t line){
    static const char *const labels[]={"VOL %","PAN","TRANS.","OFFSET"};
    text_region(6,53,36,"TRACK",fg,0,1,0);
    for(unsigned k=0;k<4;k++){
        unsigned x=48u*(k+1u);
        static const char *const knobs[]={"K1","K2","K3","K4"};
        ui_border(x,45,48,30,line);
        ui_k_option(x,45,48,knobs[k],fg);
        text_region(x+6,64,36,labels[k],fg,0,1,0);
    }
}
static void ui_mixer_field(char *dst,unsigned value,char prefix){
    char rev[3],s[4];unsigned n=0,j=0;
    do{rev[n++]=(char)('0'+value%10u);value/=10u;}while(value&&n<3);
    if(prefix)s[j++]=prefix;
    while(n)s[j++]=rev[--n];
    unsigned at=(4u-j)/2u;
    for(unsigned i=0;i<j;i++)dst[at+i]=s[i];
}
static void ui_mixer_row(unsigned t,unsigned enabled,unsigned volume,int pan,int transpose,
                         unsigned offset,unsigned selected,uint16_t fg,uint16_t inactive,uint16_t highlight){
    char row[21];memset(row,' ',20);row[20]=0;
    row[0]='T';row[1]=(char)('1'+t);if(!enabled)row[2]='-';
    ui_mixer_field(row+4,volume,0);
    if(pan)ui_mixer_field(row+8,(unsigned)(pan<0?-pan:pan),pan<0?'L':'R');
    else row[9]='C';
    ui_mixer_field(row+12,(unsigned)(transpose<0?-transpose:transpose),transpose<0?'-':transpose>0?'+':0);
    ui_mixer_field(row+16,offset,0);
    textline_bg(82+22*t,row,selected?fg:inactive,selected?highlight:0,2);
}
#endif
