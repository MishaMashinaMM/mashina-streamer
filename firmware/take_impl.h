/* Live takes share the EDIT workspace. No USB access from the audio IRQ. */
static const char *const take_actions[]={"ARM","DELETE","END","STOP","KEEP","REPLACE","CLOSE"};
static const char *const take_file_actions[]={"LOAD","SAVE","SAVE AS","DELETE","REFRESH"};
static unsigned take_files_ready;
static unsigned take_slot;
static int take_lease(void){
    if(take_work)return 1;
    if((uintptr_t)_chop_end-(uintptr_t)_chop_start<sizeof(pr_work))return 0;
    tools_release();take_work=(pr_work *)(void *)_chop_start;
    memset(take_work,0,sizeof *take_work);take_files_ready=0;
    pr_init(&take_work->take,take_source,macros.meter_beats,macros.meter_unit,macros.bpm);
    return 1;
}
static void take_release(void){
    take_work=0;take_recording=take_playing=take_started=take_dirty=take_pending_valid=take_fault=0;
    take_row=take_confirm=take_files_ready=0;take_active_name[0]=0;
}
static void take_cancel(const char *why){
    if(!take_active())return;
    if(take_recording&&take_work&&take_work->take.count){
        pr_take *p=&take_work->take;uint32_t end=pv_clock_time(&player)-take_origin,last=p->event[p->count-1u].at;
        if(end<=last)end=last+1;
        p->end=end>PR_MAX_TIME?PR_MAX_TIME:end;take_dirty=1;
    }
    take_recording=take_playing=take_pending_valid=0;take_status=why;dirty=1;
}
static void take_capture_irq(uint32_t before){
    if(!take_recording||!take_work||before==sequence_transport.launch_serial||!take_pending_valid)return;
    take_pending_valid=0;
    uint32_t at=sequence_transport.launch_time;
    if(!take_started){take_origin=at-at%SQ_PHASES;take_started=1;}
    take_pending.at=at-take_origin;
    if(pr_append(&take_work->take,&take_pending)){take_fault=1;return;}
    take_dirty=1;dirty=1;
}
static int take_song_pending(unsigned slot){
    if(pattern_dirty&(1u<<slot))return -1;
    const sg_row *r=&song.row[song_pending];
    int id=pr_reference(&take_work->take,r->bank,r->name,0);
    if(id<0)return -1;
    take_pending=(pr_event){0};take_pending.cmd[0]=(uint16_t)id;take_pending.once=(uint8_t)!!song.once;return 0;
}
static int take_scene_pending(void){
    pr_event e={0};
    for(unsigned t=0;t<6;t++)if(scene_want_mask&(1u<<t)){
        unsigned k=scene_wanted[t];if(k==SL_STOP)e.cmd[t]=PR_STOP;
        else{const sl_clip *r=&scene.clip[t][k-SL_PLAY];
            int id=pr_reference(&take_work->take,r->bank,r->name,r->lane);if(id<0)return -1;
            e.cmd[t]=(uint16_t)id;e.once|=(uint8_t)(scene.once&(1u<<t));}
    }
    take_pending=e;return 0;
}
static void take_finish(const char *why){
    uint32_t ie=fm1_icfg();fm1_irq_off();
    take_cancel(why);pv_seq_stop(&player);pattern_loading=0;song_interrupt();
    fm1_icfg_set(ie);fm1_irq_on();scene_interrupt();
    seq_page=TAKE_ARR_PAGE;take_row=0;song_routes();dirty=1;
}
static void take_arm(void){
    if(take_dirty&&take_confirm!=1){take_confirm=1;take_status="DISCARD TAKE? OCT+ AGAIN";return;}
    if(!project_name[0]||!mounted||!sel_quiet()||sequence_record||song_run||scene_mode||pattern_loading){take_status="SAVE PROJECT / STOP SOUND FIRST";return;}
    if(take_source==PR_SONG){song_prepare();if(!song_indexed||!song.count){take_status="PREPARE SONG FIRST";return;}}
    else{scene_prepare();if(!scene_indexed){take_status="PREPARE SCENE FIRST";return;}}
    if(render_gate!=1u||!player.sequence||!take_lease()){take_status="WAIT MIDI / WORKSPACE";return;}
    pr_init(&take_work->take,take_source,macros.meter_beats,macros.meter_unit,macros.bpm);
    take_active_name[0]=0;take_confirm=take_started=take_fault=take_dirty=take_pending_valid=0;
    take_recording=1;take_row=0;scene_bank_mode=0;
    seq_page=take_source==PR_SONG?6u:8u;song_routes();take_status="ARMED | LAUNCH A CLIP";dirty=1;
}
static void take_load_failed(void){take_finish("TAKE STOPPED: CLIP NOT READY");}
static void take_loaded(unsigned slot,unsigned kind){
    (void)kind;
    if(!take_playing)return;
    if(pattern_dirty&(1u<<slot)){take_load_failed();return;}
    take_slot=slot;take_ready_mask=1;
}
static void take_lane_loaded(void){
    if(!take_playing||take_play_row>=take_work->take.count)return;
    unsigned t=take_load_track,a=take_work->stage[t],p=SQ_SCENE_FIRST+a;
    unsigned cmd=take_work->take.event[take_play_row].cmd[t],src=take_work->take.ref[cmd-PR_PLAY].lane;
    int n=mp_lane_events(pattern_wire,pattern_reader.entry.size,src);
    if(n<0){take_load_failed();return;}
    mp_lane_clear(&sequence_bank,p,t);take_work->resident[a][t]=0;
    while((unsigned)n>SQ_POOL_EVENTS-sequence_bank.count){
        int victim=-1;
        for(unsigned i=0;i<SQ_PATTERNS;i++)if(!pattern_protected(i)&&sequence_bank.used[i]&&(victim<0||pattern_cache[i].age<pattern_cache[victim].age))victim=(int)i;
        if(victim>=0){mp_clear(&sequence_bank,(unsigned)victim);memset(&pattern_cache[victim],0,sizeof pattern_cache[0]);continue;}
        unsigned evicted=0;
        for(unsigned j=0;j<2&&!evicted;j++)for(unsigned k=0;k<6;k++)
            if(take_work->resident[j][k]&&(!(sequence_transport.scene_active&(1u<<k))||sequence_transport.scene_slot[k]!=j)&&(!(take_ready_mask&(1u<<k))||take_work->stage[k]!=j)){
                mp_lane_clear(&sequence_bank,SQ_SCENE_FIRST+j,k);take_work->resident[j][k]=0;evicted=1;break;}
        if(!evicted){take_load_failed();return;}
    }
    if(mp_lane_decode(&sequence_bank,p,t,pattern_wire,pattern_reader.entry.size,src)){take_load_failed();return;}
    take_work->resident[a][t]=(uint16_t)cmd;take_ready_mask|=1u<<t;
}
static void take_schedule(const pr_event *event){
    uint32_t ie=fm1_icfg();fm1_irq_off();
    uint32_t now=pv_clock_time(&player);
    if(!take_clock_started){take_play_origin=now-now%SQ_PHASES+2u*SQ_PHASES;take_clock_started=1;}
    uint32_t at=take_play_origin+(event?event->at:take_work->take.end);
    if((int32_t)(at-now)<=0){fm1_icfg_set(ie);fm1_irq_on();take_load_failed();return;}
    int rc=0;
    if(!event||(take_work->take.mode==PR_SONG&&event->cmd[0]==PR_STOP))sq_timed(&sequence_transport,at,1);
    else if(take_work->take.mode==PR_SONG){
        unsigned ticks=event->once&1u?sg_ticks_meter(&sequence_bank,take_slot,1,musical_bar()):0;
        sq_request(&sequence_transport,take_slot,0,ticks,0);if(!sequence_transport.armed)rc=-1;
        if(!rc)sq_timed(&sequence_transport,at,0);
    }else{
        uint8_t keys[6]={0};unsigned mask=0;
        for(unsigned t=0;t<6;t++)if(event->cmd[t]){mask|=1u<<t;keys[t]=event->cmd[t]==PR_STOP?SQ_SCENE_STOP:0;}
        rc=sq_scene_request(&sequence_transport,mask,take_work->stage,keys,event->once,0);
        if(!rc)sq_timed(&sequence_transport,at,0);
    }
    take_seen_launch=sequence_transport.launch_serial;take_queued=!rc;take_final=!event;
    fm1_icfg_set(ie);fm1_irq_on();if(rc)take_load_failed();
}
static void take_service(void){
    if(take_recording){
        if(take_fault){take_finish("TAKE FULL: SAVE CAPTURED PART");return;}
        if(take_started&&pv_clock_time(&player)-take_origin>=PR_MAX_TIME){take_finish("TAKE TIME LIMIT");return;}
        return;
    }
    if(!take_playing)return;
    pr_take *p=&take_work->take;
    if(take_queued){
        if(sequence_transport.timed)return;
        if(take_final){take_finish("TAKE COMPLETE");return;}
        if(!(p->mode==PR_SONG&&p->event[take_play_row].cmd[0]==PR_STOP)&&take_seen_launch==sequence_transport.launch_serial){take_load_failed();return;}
        take_play_row++;take_queued=take_ready_mask=0;dirty=1;
    }
    if(take_play_row>=p->count){take_schedule(0);return;}
    const pr_event *e=&p->event[take_play_row];
    if(take_clock_started&&(int32_t)(take_play_origin+e->at-pv_clock_time(&player))<=0){take_load_failed();return;}
    if(pattern_loading)return;
    if(p->mode==PR_SONG){
        unsigned cmd=e->cmd[0];
        if(cmd>=PR_PLAY&&!take_ready_mask){
            unsigned id=cmd-PR_PLAY;sg_ref *r=&take_work->resolved[id];mf_entry f={.cluster=r->cluster,.size=r->size};
            if(mp_name(p->ref[id].name,f.name)){take_load_failed();return;}
            int slot=pattern_fetch(r->parent,&f,TAKE_LOAD_SONG);
            if(slot==-2){take_load_failed();return;}if(slot<0)return;
            take_loaded((unsigned)slot,TAKE_LOAD_SONG);if(!take_playing)return;
        }
    }else for(unsigned t=0;t<6;t++)if(e->cmd[t]>=PR_PLAY&&!(take_ready_mask&(1u<<t))){
        unsigned cmd=e->cmd[t],id=cmd-PR_PLAY,active=sequence_transport.scene_active&(1u<<t);
        unsigned a=active?1u-sequence_transport.scene_slot[t]:take_work->resident[1][t]==cmd?1u:0u;
        take_work->stage[t]=(uint8_t)a;
        if(take_work->resident[a][t]==cmd){take_ready_mask|=1u<<t;continue;}
        sg_ref *r=&take_work->resolved[id];mf_entry f={.cluster=r->cluster,.size=r->size};
        if(mp_name(p->ref[id].name,f.name)||mf_open(&vol,&pattern_reader,&f)){take_load_failed();return;}
        pattern_offset=0;pattern_loading=1;pattern_load_kind=TAKE_LOAD_SCENE;take_load_track=t;return;
    }
    take_schedule(e);
}
static void take_play_action(void){
    if(take_active()){take_finish(take_recording?"TAKE RECORDED | SAVE IN TAKE FILE":"TAKE STOPPED");return;}
    if(!take_work||!pr_valid(&take_work->take)){take_status="RECORD OR LOAD A TAKE FIRST";dirty=1;return;}
    pr_take *p=&take_work->take;
    if(p->beats!=macros.meter_beats||p->unit!=macros.meter_unit){take_status="SET RECORDED METER IN HOME";dirty=1;return;}
    unsigned paused;if(sequence_record||pattern_loading||song_run||scene_mode||!sel_lock(&paused)){take_status="STOP SOUND FIRST";dirty=1;return;}
    mf_entry project,root;int rc=song_project(&project)||mf_find_dir(&vol,project.cluster,"PATTERNS",&root)!=1?-1:pr_resolve(&vol,root.cluster,p,take_work->resolved);
    buffering=0;resume_performance(paused);
    if(rc||render_gate!=1u||!player.sequence){take_status=rc?"MISSING TAKE PATTERN":"WAIT MIDI READY";dirty=1;return;}
    memset(take_work->resident,0,sizeof take_work->resident);memset(take_work->stage,0,sizeof take_work->stage);
    take_play_row=take_clock_started=take_queued=take_final=take_ready_mask=0;
    take_playing=1;scene_mode=p->mode==PR_SCENE;seq_page=TAKE_ARR_PAGE;song_routes();take_status="REPLAY | PLAY: STOP";dirty=1;
}
static int take_files_locked(void){
    mf_entry p,e;if(song_project(&p))return -1;
    int rc=mf_find_dir(&vol,p.cluster,"TAKES",&e);if(rc<0)return -1;
    if(mp_list_scan(&vol,&take_work->files,rc?e.cluster:0,4,0))return -1;
    take_files_ready=1;return 0;
}
static void take_file_refresh(void){
    unsigned paused;dirty=1;
    if(!project_name[0]||!take_lease()){take_status="SAVE PROJECT / WORKSPACE";return;}
    if(!sel_lock(&paused)){take_status="STOP SOUND FIRST";return;}
    take_status=take_files_locked()?"TAKE LIST FAILED":"TAKE FILES READY";buffering=0;resume_performance(paused);
}
static void take_file_action(unsigned b){
    if(b&PREV){take_confirm=0;take_status="CANCELLED";return;}
    if(!take_work||!take_files_ready||take_file_op==4){take_file_refresh();return;}
    if(!sel_quiet()){take_status="STOP SOUND FIRST";return;}
    unsigned op=take_file_op;const mf_entry *e=pattern_selected(&take_work->files);
    if((op==0||op==3)&&!e){take_status="SELECT TAKE FILE";return;}
    if((op==1||op==2)&&!pr_valid(&take_work->take)){take_status="NO TAKE TO SAVE";return;}
    if(!take_confirm){
        if(op==2||(op==1&&!take_active_name[0])){
            if(mp_generic(take_work->files.highest,take_name))memcpy(take_name,"TAKE",5);else memcpy(take_name,"TAK",3);
            take_char=0;take_confirm=1;take_status="EDIT NAME | OCT+ SAVE";
        }else{take_confirm=2;take_status=(op==0&&take_dirty)?"DISCARD EDITS? OCT+ AGAIN":"OCT+ AGAIN TO CONFIRM";}
        return;
    }
    unsigned paused;if(!sel_lock(&paused)){take_status="STOP SOUND FIRST";return;}
    int rc=-1;mf_entry p,root,saved;take_confirm=0;
    if(op==0){
        mf_file f;if(e->size<=PR_WIRE_MAX&&!mf_open(&vol,&f,e)&&!mf_read_at(&f,0,take_work->wire,e->size)&&!pr_decode(&take_work->take,take_work->wire,e->size)){
            memset(take_active_name,0,9);memcpy(take_active_name,e->name,strlen(e->name)-4u);
            take_dirty=0;take_row=0;take_source=take_work->take.mode;rc=0;}
    }else if(!song_project(&p)&&!mf_write_begin(&vol,write_sector,sync_usb)){
        if(op==3)rc=mf_mut_remove(&vol,take_work->files.parent,e,0);
        else if(!mf_mkdir(&vol,p.cluster,"TAKES",&root)){
            unsigned replace=op==1&&take_active_name[0];
            if(replace)memcpy(take_name,take_active_name,9);
            rc=pr_save(&vol,root.cluster,take_name,&take_work->take,take_work->wire,replace,&saved);
        }
        if(mf_write_end(&vol))rc=-1;
        if(!rc){
            if(op==3){char base[9]={0};memcpy(base,e->name,strlen(e->name)-4u);if(!strcmp(base,take_active_name)){take_active_name[0]=0;take_dirty=1;}}
            else{memcpy(take_active_name,take_name,9);take_dirty=0;}
            if(take_files_locked())rc=-1;else if(op!=3&&mp_list_focus(&vol,&take_work->files,saved.cluster))rc=-1;
        }
    }
    take_status=rc?"TAKE FILE ACTION FAILED":"TAKE READY";buffering=0;if(!vol.write_failed)resume_performance(paused);else request_prepare();
}
static void take_knobs(const int32_t *k){
    if(take_active())return;
    dirty=1;
    if(seq_page==TAKE_FILE_PAGE){
        if(k[1]){take_file_op=clamped(take_file_op,k[1],4);take_confirm=0;}
        if(take_confirm==1){
            if(k[2])take_char=clamped(take_char,k[2],7);
            if(k[3]){memcpy(pattern_name,take_name,9);pattern_char=take_char;pattern_name_edit(k[3]);memcpy(take_name,pattern_name,9);}
        }else if(k[0]&&take_work){unsigned paused;if(sel_lock(&paused)){if(!take_files_ready)take_files_locked();if(pattern_move_locked(&take_work->files,k[0]))take_status="TAKE LIST FAILED";buffering=0;resume_performance(paused);}else take_status="STOP SOUND FIRST";take_confirm=0;}
        return;
    }
    if(k[0]){take_source=clamped(take_source,k[0],1);take_confirm=0;}
    if(k[2]){take_action=clamped(take_action,k[2],6);take_confirm=0;}
    if(!take_work||!take_work->take.count)return;
    pr_take *p=&take_work->take;
    if(k[1])take_row=clamped(take_row,k[1],p->count-1u);
    if(k[4])take_track=clamped(take_track,k[4],p->mode==PR_SONG?0:5);
    if(k[3]){
        uint32_t last=p->event[p->count-1u].at;
        if(take_action==2){p->end=last+1u+clamped(p->end-last-1u,k[3],PR_MAX_TIME-last-1u);take_dirty=1;}
        else{uint32_t a=clamped(p->event[take_row].at,k[3],p->end-1u);if(!pr_shift(p,take_row,a))take_dirty=1;}
    }
}
static void take_buttons(unsigned b){
    dirty=1;if(take_active()){if(b&PREV)take_finish("TAKE STOPPED");return;}
    if(seq_page==TAKE_FILE_PAGE){take_file_action(b);return;}
    if(b&PREV){take_confirm=0;take_status="CANCELLED";return;}
    if(take_action==0){take_arm();return;}
    if(take_action==6){
        if(take_dirty&&take_confirm!=1){take_confirm=1;take_status="DISCARD TAKE? OCT+ AGAIN";return;}
        take_release();take_status="TAKE CLOSED";return;
    }
    if(!take_work||!take_work->take.count)return;
    pr_take *p=&take_work->take;pr_event *e=&p->event[take_row];
    unsigned t=p->mode==PR_SONG?0:take_track;
    if(take_action==1){pr_remove(p,take_row);}
    else if(take_action==3||take_action==4){e->cmd[t]=take_action==3?PR_STOP:PR_KEEP;e->once&=(uint8_t)~(1u<<t);unsigned mask=0;for(unsigned j=0;j<6;j++)mask|=e->cmd[j];if(!mask)pr_remove(p,take_row);}
    else if(take_action==5){
        const mf_entry *bank=pattern_selected(&pattern_banks),*f=pattern_selected(&pattern_files);if(!bank||!f){take_status="SELECT SAVED PATTERN ON BANK PAGE";return;}
        char name[9]={0};memcpy(name,f->name,strlen(f->name)-4u);
        int id=pr_reference(p,bank->name,name,p->mode==PR_SONG?0:scene_src_lane);
        if(id<0){take_status="TAKE REFERENCE LIMIT";return;}e->cmd[t]=(uint16_t)id;
    }else return;
    if(take_row>=p->count)take_row=p->count?p->count-1u:0;
    take_dirty=1;take_status="TAKE EDITED";
}
static void ui_take(void){
    char s[48];unsigned n;pr_take *p=take_work?&take_work->take:0;
    text_region(0,25,240,seq_page==TAKE_ARR_PAGE?"TAKE ARR 11/12":"TAKE FILE 12/12",BLUE,0,2,1);
    if(seq_page==TAKE_FILE_PAGE){
        const mf_entry *e=take_work?pattern_selected(&take_work->files):0;
        n=0;s[0]=0;if(e)name_add(s,&n,e->name,strlen(e->name)-4u);else str_add(s,&n,"NONE");pattern_cell(0,"K1 FILE",s);pattern_cell(1,"K2 ACTION",take_file_actions[take_file_op]);
        n=0;s[0]=0;num_add(s,&n,take_char+1u);pattern_cell(2,"K3 CHAR",take_confirm==1?s:"--");
        pattern_cell(3,"K4 NAME",take_confirm==1?take_name:take_active_name);
        if(take_confirm==1)textline(142,take_name,GREEN,1);
        textline(191,take_dirty?"UNSAVED TAKE":"TAKES / MPR",take_dirty?GREEN:WHITE,1);
        textline(215,"OCT+: APPLY | OCT-: CANCEL",BLUE,1);return;
    }
    if(take_playing||take_recording){
        n=0;s[0]=0;str_add(s,&n,take_playing?"REPLAY ROW ":"CAPTURED ");num_add(s,&n,take_playing?take_play_row+1u:p->count);str_add(s,&n," / ");num_add(s,&n,take_playing?p->count:PR_EVENTS);
        text_region(0,70,240,s,GREEN,0,2,1);textline(130,"PLAY: FINISH / STOP",WHITE,2);return;
    }
    pattern_cell(0,"K1 ARM SOURCE",take_source==PR_SONG?"SONG":"SCENE");
    n=0;s[0]=0;num_add(s,&n,p&&p->count?take_row+1u:0);str_add(s,&n," / ");num_add(s,&n,p?p->count:0);pattern_cell(1,"K2 ROW",s);
    pattern_cell(2,"K3 ACTION",take_actions[take_action]);
    n=0;s[0]=0;uint32_t at=p&&p->count?(take_action==2?p->end:p->event[take_row].at):0;num_add(s,&n,at/SQ_PHASES);str_add(s,&n,"+");num_add(s,&n,at%SQ_PHASES);pattern_cell(3,take_action==2?"K4 END":"K4 TIME",s);
    if(p&&p->count){
        unsigned t=p->mode==PR_SONG?0:take_track;unsigned cmd=p->event[take_row].cmd[t];
        n=0;s[0]=0;str_add(s,&n,p->mode==PR_SONG?"SONG ":"T");if(p->mode==PR_SCENE){num_add(s,&n,t+1);str_add(s,&n," ");}
        if(cmd>=PR_PLAY){str_add(s,&n,p->ref[cmd-PR_PLAY].bank);str_add(s,&n,"/");str_add(s,&n,p->ref[cmd-PR_PLAY].name);if(p->event[take_row].once&(1u<<t))str_add(s,&n," 1X");}
        else str_add(s,&n,cmd==PR_STOP?"STOP":"KEEP");
        textline(139,s,GREEN,1);
        n=0;s[0]=0;str_add(s,&n,"END ");num_add(s,&n,p->end/SQ_PHASES);str_add(s,&n,"+");num_add(s,&n,p->end%SQ_PHASES);str_add(s,&n," | BPM ");num_add(s,&n,p->bpm);textline(158,s,WHITE,1);
    }
    textline(178,take_dirty?"UNSAVED | SAVE IN TAKE FILE":"TIME: STEP + 1/24 STEP",WHITE,1);
    textline(201,"PRESET: TRACK | OCT+: ACTION",BLUE,1);
    textline(215,"PLAY: REPLAY | SELECT: PAGE",BLUE,1);
}
