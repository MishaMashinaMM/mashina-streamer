/* Fixed cell geometry allows independent redraws even for a merged row.
 * The regular 20-line text cache remains unchanged for all other screens. */
#include "matrix_display.h"
static void matrix_short_name(char *dst,const char *name,unsigned chars){
    unsigned len=strlen(name),n=0;
    if(len<=chars)name_add(dst,&n,name,chars);
    else{unsigned prefix=chars/2;name_add(dst,&n,name,prefix);name_add(dst,&n,name+len-(chars-prefix),chars-prefix);}
}
static void matrix_multi_label(char *s,const sm_ref *ref){
    unsigned n=0;str_add(s,&n,ref->name);str_add(s,&n," // ");
    unsigned any=0;for(unsigned t=0;t<6;t++)if(ref->mask&(1u<<t)){if(any)s[n++]=',';s[n++]=(char)('1'+t);any=1;}s[n]=0;
}
static void ui_song_matrix(void){
    char s[48]={0};unsigned n=0;
    if(seq_page==7){
        textline(31,"SEQ 5/9 // SONG / LIVE FILE",BLUE,1);
        for(unsigned j=0;j<MP_ROWS;j++){
            n=0;s[0]=0;if(song_files_ready&&j<song_files.count){str_add(s,&n,j==song_files.selected?"> ":"  ");name_add(s,&n,song_files.row[j].name,strlen(song_files.row[j].name)-4u);}
            text_region(6,44+j*10,228,s,j==song_files.selected?GREEN:WHITE,0,1,0);
        }
        compact_cell_at(0,124,"K1 FILE",song_files_ready&&song_files.count?song_files.row[song_files.selected].name:"NONE");
        compact_cell_at(1,124,"K2 ACTION",song_file_actions[song_file_op]);
        n=0;s[0]=0;num_add(s,&n,song_char+1);compact_cell_at(2,124,"K3 CHAR",song_confirm==1?s:"--");
        compact_cell_at(3,124,"K4 NAME",song_confirm==1?song_name:song_active_name);
        seq_feedback(170,song_status,song_dirty?RED:GREEN);textline(214,"OCT+ APPLY // OCT- CANCEL",BLUE,1);return;
    }
    unsigned live=seq_page==8,rows=live?live_rows():matrix.rows,sel=live?live_row:song_row;
    unsigned target=live?live_target:song_col+1u,first=sel>=MATRIX_VISIBLE?sel-MATRIX_VISIBLE+1:0;
    unsigned w=live?35:28,x=21;
    textline(31,live?(scene_mode?"SEQ 7/9 // LIVE ARMED":"SEQ 7/9 // LIVE"):"SEQ 4/9 // SONG ARRANGE",BLUE,1);
    textline(43,live?"ROW   T1    T2    T3    T4    T5    T6":"ROW T1   T2   T3   T4   T5   T6   R   L",BLUE,1);
    unsigned row_cursor=0;int row_ok=!rows||!sm_db_row_offset(&matrix,first,&row_cursor);
    for(unsigned j=0;j<MATRIX_VISIBLE;j++){
        unsigned row=first+j,exists=row<rows;sm_row r;sm_row_init(&r,16);
        if(exists&&row_ok&&sm_db_next_row(&matrix,&row_cursor,&r))row_ok=0;
        unsigned multi=sm_is_multi(&r),pending=!live&&row==sel&&candidate_valid==1;
        if(pending){const sm_ref *ref=&r.cell[multi?0:song_col];if(ref->mask==candidate.mask&&!strcmp(ref->bank,candidate.bank)&&!strcmp(ref->name,candidate.name))pending=0;}
        unsigned cm=pending&&(candidate.mask&(candidate.mask-1u)),conflict=0,other=0;
        if(cm)for(unsigned t=0;t<6;t++)if(r.cell[t].mask)other=1;
        conflict=cm&&!multi&&other;
        n=0;s[0]=0;if(exists||(!rows&&!j))num_add(s,&n,row+1);
        matrix_cell(j,0,0,21,s,WHITE,row==sel?BG:0,row==sel);
        char merged[32]={0};if(multi)matrix_multi_label(merged,&r.cell[0]);
        unsigned merged_len=strlen(merged);
        for(unsigned t=0;t<6;t++){
            unsigned current=row==sel&&(target==t+1||(!target&&live));
            unsigned active=live&&scene_mode&&(sequence_transport.scene_active&(1u<<t))&&sequence_transport.scene_key[t]==row;
            unsigned queued=live&&scene_mode&&(scene_want_mask&(1u<<t))&&scene_wanted[t]==row+SL_PLAY;
            uint16_t fg=WHITE,bg=0;unsigned chars=w/7;
            memset(s,0,sizeof s);
            if(multi){for(unsigned k=0;k<chars;k++){unsigned at=t*chars+k;if(at<merged_len)s[k]=merged[at];else s[k]=' ';}
                bg=MATRIX_MULTI;fg=0;
            }else if(r.cell[t].mask){matrix_short_name(s,r.cell[t].name,chars);bg=MATRIX_SINGLE;}
            else if(exists)str_add(s,&(unsigned){0},"-");
            if(pending&&t==song_col){memset(s,0,sizeof s);matrix_short_name(s,candidate.name,chars);bg=cm?(conflict?RED:MATRIX_MULTI):multi?RED:MATRIX_SINGLE;fg=WHITE;}
            else if(cm&&!conflict&&!multi){bg=MATRIX_MULTI_DIM;}
            if(!live&&row==sel&&candidate_valid==2&&t==song_col){s[0]='-';s[1]=0;bg=BG;fg=WHITE;}
            if(current&&!multi&&!pending){fg=WHITE;if(!bg)bg=BG;else bg=bg==MATRIX_SINGLE?0x1a66u:bg;}
            if(current&&multi)fg=WHITE;
            if(active)bg=GREEN,fg=0;else if(queued)bg=BLUE,fg=0;
            matrix_cell(j,t+1,x+t*w,w,s,fg,bg,current);
        }
        if(!live){
            n=0;s[0]=0;if(exists)num_add(s,&n,r.repeat);matrix_cell(j,7,189,22,s,WHITE,0,0);
            n=0;s[0]=0;if(exists)num_add(s,&n,r.steps);matrix_cell(j,8,211,29,s,WHITE,0,0);
        }
    }
    if(live){
        sm_row r;sm_row_init(&r,16);if(rows)sm_db_row(&matrix,sel,&r);
        unsigned actual=sm_is_multi(&r)&&live_action<=SM_TOGGLE?0:target;
        n=0;s[0]=0;str_add(s,&n,"K1 ");str_add(s,&n,live_actions[live_action]);str_add(s,&n,"  K2 ");str_add(s,&n,r.once&(1u<<actual)?"ONCE":"LOOP");
        textline(158,s,WHITE,1);
        n=0;s[0]=0;str_add(s,&n,"K3 ");str_add(s,&n,song_quant_names[matrix.quant]);str_add(s,&n,"  K4 ");str_add(s,&n,r.layer?"LAYER":"REPLACE");textline(170,s,WHITE,1);
        n=0;s[0]=0;for(unsigned i=0;i<matrix.bindings;i++){sm_binding b;if(sm_db_binding(&matrix,i,&b))continue;
            if(b.action!=live_action||b.target!=(live_action==SM_STOP_ALL?0:actual)||(b.action<SM_STOP_TRACK&&b.row!=sel))continue;
            if(b.kind==SM_LOCAL){str_add(s,&n,"KEY ");num_add(s,&n,b.a+1);str_add(s,&n,"/");num_add(s,&n,b.b+1);str_add(s,&n," ");}
            else{str_add(s,&n,"CC ");num_add(s,&n,b.b);str_add(s,&n,"=");num_add(s,&n,b.c);str_add(s,&n," CH");num_add(s,&n,b.a+1);}
        }
        textline(182,n?s:"NO TRIGGER ASSIGNED",BLUE,1);
        n=0;s[0]=0;
        if(sm_is_multi(&r))matrix_multi_label(s,&r.cell[0]);
        else if(target&&r.cell[target-1].mask){str_add(s,&n,r.cell[target-1].bank);str_add(s,&n,"/");str_add(s,&n,r.cell[target-1].name);}
        else str_add(s,&n,target?"EMPTY":"ENTIRE ROW");
        textline(194,s,WHITE,1);
        textline(207,scene_mode?"PLAY DISARM":"SEQ LEARN // OCT+ SAVE",WHITE,1);
        textline(216,"OCT- REMOVE // PRESET ROW // ALGO TARGET",BLUE,1);
    }else{
        n=0;s[0]=0;if(candidate_valid==1){str_add(s,&n,"K1 ");str_add(s,&n,candidate.bank);str_add(s,&n,"  K2 ");str_add(s,&n,candidate.name);}else str_add(s,&n,"K1 BANK // K2 PATTERN");
        textline(158,s,WHITE,1);textline(170,"K3 REPEAT // K4 LENGTH",BLUE,1);
        textline(182,song_status,song_dirty?GREEN:WHITE,1);
        textline(194,"SEQ ASSIGN / HOLD EDIT // PLAY AUDITION",WHITE,1);
        textline(206,"OCT+ DUP/HOLD EMPTY // OCT- DEL/CLR",BLUE,1);
        textline(218,"HOLD PLAY SONG // SEQ+PRESET MOVE",BLUE,1);
    }
}
