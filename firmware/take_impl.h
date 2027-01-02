/* Live capture/replay borrows CHOP only; USB is exclusively foreground-owned.
 * MPR2 is a stream of named launch commands. */
static const char *const take_actions[]={"ARM","DELETE","END","STOP","KEEP","REPLACE","CLOSE"};
static const char *const take_file_actions[]={"LOAD","SAVE","SAVE AS","DELETE","REFRESH","RENAME"};
static unsigned take_files_ready,take_slot;
static int take_lease(void){
    if(take_work)return 1;
    if((uintptr_t)_chop_end-(uintptr_t)_chop_start<sizeof(lt_work))return 0;
    tools_release();take_work=(lt_work *)(void *)_chop_start;memset(take_work,0,sizeof *take_work);take_files_ready=0;return 1;
}
static void take_release(void){
    /* Media loss/project reset must never resume writes to an abandoned chain. */
    if(take_finalize||take_recording){if(vol.writing){vol.write_failed=1;vol.writing=0;}}
    take_motion_reset();take_work=0;take_recording=take_playing=take_finalize=take_dirty=take_pending_valid=take_fault=0;
    take_row=take_confirm=take_files_ready=0;take_active_name[0]=0;
}
static void take_cancel(const char *why){
    take_motion_reset();
    if(take_recording){
        take_end=pv_clock_time(&player)-take_origin;
        take_recording=take_pending_valid=0;take_finalize=1;
    }else if(!take_playing)return;
    take_playing=0;take_status=why;dirty=1;
}
static void take_capture_irq(uint32_t before){
    if(!take_recording||!take_work||take_fault||before==sequence_transport.launch_serial||!take_pending_valid)return;
    lt_capture *c=&take_work->cap;
    c->pending.at=sequence_transport.launch_time-take_origin;
    if(c->pending.at>=LT_MAX_TIME){take_fault=1;return;}
    take_pending_valid=0;
    if(c->info.type==LT_MOTION)return;
    if(lt_event_push(c,&c->pending)){take_fault=1;return;}
    dirty=1;
}
/* Called under IRQ exclusion for foreground parameter changes. */
static int take_motion_capture(unsigned t,unsigned id,unsigned value){
    if(!take_recording||!take_work||take_fault)return -1;
    lt_capture *c=&take_work->cap;lt_row row;
    uint32_t at=pv_clock_time(&player)-take_origin;
    if(at>=LT_MAX_TIME){take_fault=1;return -1;}
    unsigned key=t*SQ_AUTO_TARGETS+id;
    lt_motion_row(&row,at,key,value);
    if(lt_event_push(c,&row)){take_fault=1;return -1;}
    if(value==SG_AUTO_RELEASE)c->motion_mask[t]&=~(1u<<id);
    else{c->motion_mask[t]|=1u<<id;c->motion_value[key]=(uint8_t)value;}
    motion_apply(t,id);return 0;
}
static void take_motion_reset(void){
    player.motion_grid=0;
    if(take_work&&take_playing)memset(take_work->edit.ramp_mask,0,sizeof take_work->edit.ramp_mask);
    if(!take_work||(!take_recording&&!take_playing))return;
    uint32_t *mask=take_recording?take_work->cap.motion_mask:take_work->edit.motion_mask;
    for(unsigned t=0;t<SQ_TRACKS;t++){
        uint32_t old=mask[t];mask[t]=0;
        for(;old;old&=old-1u)motion_apply(t,sq_first_bit(old));
    }
}
static void take_motion_tick(uint32_t now){
    if(!take_playing||!take_clock_started||!take_work||take_fault)return;
    lt_edit *w=&take_work->edit;
    if(!w->info.type)return;
    if((int32_t)(now-take_play_origin)<0){player.motion_deadline=take_play_origin;return;}
    uint32_t at=now-take_play_origin;
    if(at>=w->info.end){take_motion_reset();return;}
    if(!w->motion_eof&&w->motion_horizon<=at){take_fault=5;player.motion_grid=0;return;}
    uint32_t rd=w->motion_rd;
    while(rd!=w->motion_wr){
        __asm__ volatile("" ::: "memory");
        lt_motion_point a=w->motion[rd&(LT_MOTION_QUEUE-1u)];
        if(a.at>at)break;
        if(a.at<at){take_fault=5;player.motion_grid=0;return;}
        unsigned t=a.key/SQ_AUTO_TARGETS,id=a.key%SQ_AUTO_TARGETS;
        w->ramp_mask[t]&=~(1u<<id);
        if(a.length){w->ramp[a.key]=(lt_ramp){a.at,a.length,a.value,a.end_value};w->ramp_mask[t]|=1u<<id;}
        if(a.value==SG_AUTO_RELEASE)w->motion_mask[t]&=~(1u<<id);
        else{w->motion_mask[t]|=1u<<id;w->motion_value[a.key]=a.value;}
        motion_apply(t,id);rd++;w->motion_rd=rd;
    }
    unsigned ramps=0;
    for(unsigned t=0;t<SQ_TRACKS;t++){
        for(uint32_t bits=w->ramp_mask[t];bits;bits&=bits-1u){
            unsigned id=sq_first_bit(bits),key=t*SQ_AUTO_TARGETS+id;
            lt_ramp *r=&w->ramp[key];unsigned elapsed=at-r->at,value=r->last;
            if(elapsed>=r->length)w->ramp_mask[t]&=~(1u<<id);
            else value=(unsigned)((int)r->first+((int)r->last-(int)r->first)*(int)elapsed/(int)r->length);
            if(value!=w->motion_value[key]){w->motion_value[key]=(uint8_t)value;motion_apply(t,id);}
        }
        ramps|=w->ramp_mask[t];
    }
    /* The read-ahead horizon is also a deadline. No unseen event can be
       earlier than this monotonically published timestamp. If foreground
       prefetch stalls, fail at that edge, not one block later. */
    uint32_t next=w->info.end;
    if(!w->motion_eof&&w->motion_horizon<next)next=w->motion_horizon;
    if(rd!=w->motion_wr){
        __asm__ volatile("" ::: "memory");
        uint32_t point=w->motion[rd&(LT_MOTION_QUEUE-1u)].at;if(point<next)next=point;
    }
    if(ramps&&at+1u<next)next=at+1u;
    player.motion_deadline=take_play_origin+next;
}
/* A separate sequential reader gives automation lookahead even when the
 * launch reader is waiting for a scheduled pattern. No USB in the IRQ. */
static int take_motion_prefetch(lt_edit *w){
    if(!w->info.type||w->motion_eof||w->motion_wr-w->motion_rd>=LT_MOTION_QUEUE)return 0;
    if(take_clock_started){
        uint32_t now=pv_clock_time(&player),at=(int32_t)(now-take_play_origin)<0?0:now-take_play_origin;
        if(w->motion_horizon>at&&w->motion_horizon-at>4u*musical_bar()*SQ_PHASES)return 0;
    }
    if(w->motion_index==w->info.count){__asm__ volatile("" ::: "memory");w->motion_eof=1;return 0;}
    lt_row r;if(lt_read_row(&w->motion_file,&w->info,w->motion_index,&r)||(w->motion_index&&r.at<w->motion_horizon))return -1;
    if(lt_is_motion(&r)){
        uint32_t wr=w->motion_wr;w->motion[wr&(LT_MOTION_QUEUE-1u)]=(lt_motion_point){r.at,lt_motion_length(&r),r.cmd[0].lane,(uint8_t)r.cmd[0].bank[0],(uint8_t)lt_motion_end_value(&r)};
        __asm__ volatile("" ::: "memory");w->motion_wr=wr+1;
    }
    w->motion_index++;__asm__ volatile("" ::: "memory");w->motion_horizon=r.at;
    if(w->motion_index==w->info.count){__asm__ volatile("" ::: "memory");w->motion_eof=1;}
    return 0;
}
static void take_command(lt_cmd *c,const char *bank,const char *name,unsigned lane,unsigned once){
    *c=(lt_cmd){.op=(uint8_t)(PR_PLAY|(once?LT_ONCE:0)),.lane=(uint8_t)lane};
    memcpy(c->bank,bank,strlen(bank));memcpy(c->name,name,strlen(name));
}
static int take_song_pending(unsigned slot){
    if(pattern_dirty&(1u<<slot))return -1;
    const sg_row *r=&song.row[song_pending];lt_row *p=&take_work->cap.pending;*p=(lt_row){0};
    take_command(&p->cmd[0],r->bank,r->name,0,song.once);return 0;
}
static int take_scene_pending(void){
    lt_row *p=&take_work->cap.pending;*p=(lt_row){0};
    for(unsigned t=0;t<6;t++)if(scene_want_mask&(1u<<t)){
        unsigned k=scene_wanted[t];if(k==SL_STOP)p->cmd[t].op=PR_STOP;
        else{const sl_clip *r=&scene.clip[t][k-SL_PLAY];take_command(&p->cmd[t],r->bank,r->name,r->lane,scene.once&(1u<<t));}
    }return 0;
}
static int take_write_event(lt_capture *c){
    if(!c->held_valid)return 0;
    if(c->rows>=LT_MAX_ROWS)return -2;
    uint8_t row[LT_ROW];if(lt_row_encode(&c->held,c->info.mode,row))return -1;
    int rc=mf_record_append(&c->mpr,row,LT_ROW);
    if(!rc){c->last_at=c->held.at;c->rows++;c->held_valid=0;}return rc;
}
/* Delay each timestamp's launch row until all automation rows at that
 * timestamp have been consumed. This preserves the old simultaneous launch
 * merge even when knob events are interleaved at the same 96-PPQN tick. */
static int take_flush_launch(lt_capture *c){
    if(!c->launch_held_valid)return 0;
    int rc=take_write_event(c);if(rc)return rc;
    c->held=c->launch_held;c->held_valid=1;c->launch_held_valid=0;
    return take_write_event(c);
}
static int take_drain_event(lt_capture *c){
    uint32_t rd=c->event_rd;if(rd==c->event_wr)return 0;
    __asm__ volatile("" ::: "memory");
    const lt_row *r=&c->event[rd&(LT_EVENT_RING-1u)];
    if(c->launch_held_valid&&c->launch_held.at!=r->at){
        if(c->launch_held.at>r->at)return -1;
        int rc=take_flush_launch(c);if(rc)return rc;
    }
    if(c->held_valid&&(c->held.at!=r->at||(lt_is_motion(r)&&c->held.cmd[0].lane!=r->cmd[0].lane))){
        if(c->held.at>r->at)return -1;
        int rc=take_write_event(c);if(rc)return rc;
    }
    if(lt_is_motion(r)){c->held=*r;c->held_valid=1;}
    else if(!c->launch_held_valid){c->launch_held=*r;c->launch_held_valid=1;}
    else for(unsigned t=0;t<6;t++)if(r->cmd[t].op)c->launch_held.cmd[t]=r->cmd[t];
    __asm__ volatile("" ::: "memory");c->event_rd=rd+1u;return 0;
}
static void take_drain_live(void){
    if(!take_recording||take_fault||!take_work||!pv_headroom(&player))return;
    lt_capture *c=&take_work->cap;
    /* One arrangement row at most, then give sample refill priority. */
    int rc=take_drain_event(c);
    if(rc)take_fault=rc==-2?3u:4u;
}
static void take_verify_progress(void *ctx,unsigned pct){
    (void)ctx;char s[40]={0};unsigned n=0;str_add(s,&n,"VERIFYING TAKE ");num_add(s,&n,pct);str_add(s,&n,"%");probe_status(s);fm1_wdt_feed();
}
static int take_open_stream(lt_capture *c,mf_record *r,mf_record_run *runs,unsigned cap){
    char file[13];lt_filename(file,c->base);
    int rc=mf_record_open_stream(&vol,r,c->folder,file,44100,runs,cap);
    if(!rc)rc=mf_record_set_stream(r,us_record_blocks,us_record_readback,take_verify_progress);
    /* First reservation is large and made while quiet. Live growth is shorter
       and scans at most 256 clusters to bound a write-scheduling stall. */
    if(!rc)r->grow_limit=128;
    return rc;
}
static void take_abort_files(lt_capture *c){
    if(!vol.write_failed&&!sie_fault){
        if(c->mpr.v)mf_record_abort(&c->mpr);
    }
    if(vol.writing){if(sie_fault){vol.write_failed=1;vol.writing=0;}else mf_write_end(&vol);}
}
static int take_files_locked(void);
static int take_select_row(uint32_t row);
static int take_find_row(int direction,unsigned motion,unsigned key,unsigned start);
static void take_arrangement_window(void);
static void take_browser_metadata(void);
static int take_select_file(const mf_entry *e,uint32_t parent);
static void take_finalize_files(void){
    if(!take_finalize||!take_work)return;
    lt_capture *c=&take_work->cap;unsigned fault=take_fault,paused=suspend_performance();
    buffering=1;take_status="FINALIZING USB TAKE";probe_status(take_status);
    int rc=0,arr_saved=0;mf_entry mpr={0};uint32_t parent=c->folder;
    if(!vol.write_failed&&!sie_fault){
        /* Capture is stopped. Drain only contiguous accepted data; clean
           no-space leaves the persisted prefix eligible for verification. */
        rc=0;while(c->event_rd!=c->event_wr){rc=take_drain_event(c);if(rc)break;fm1_wdt_feed();}
        if(!rc)rc=take_flush_launch(c);
        if(!rc)rc=take_write_event(c);
        if(rc)fault=rc==-2?3u:4u;
        if(c->rows&&!vol.write_failed&&!sie_fault){
            c->info.count=c->rows;c->info.end=take_end;
            if(c->info.end<=c->last_at)c->info.end=c->last_at+1u;
            if(c->info.end>LT_MAX_TIME)c->info.end=LT_MAX_TIME;
            uint8_t h[LT_HEADER];if(!lt_header_encode(&c->info,h)&&!mf_record_finish_header(&c->mpr,&mpr,c->rows*LT_ROW,h))arr_saved=1;else fault=4;
        }
    }
    take_abort_files(c);if(vol.write_failed||sie_fault)fault=4;
    take_finalize=take_fault=take_pending_valid=0;take_dirty=take_files_ready=0;take_row=0;
    memset(&take_work->edit,0,sizeof take_work->edit);
    take_active_name[0]=0;
    if(arr_saved&&!fault){(void)take_select_file(&mpr,parent);}
    else if(arr_saved&&!vol.write_failed&&!sie_fault){(void)take_select_file(&mpr,parent);}
    take_status=fault==4?"USB ERROR / CHECK STICK":fault?(arr_saved?"INTERRUPTED // PREFIX SAVED":"INTERRUPTED // NO TAKE"):
        arr_saved?"PERFORMANCE SAVED":"NO EVENTS / EMPTY TAKE";
    buffering=0;
    if(vol.write_failed||sie_fault){disconnect("USB ERROR - CHECK STICK");return;}
    if(auto_pending)request_prepare();else resume_performance(paused);
    seq_page=TAKE_ARR_PAGE;(void)enter_screen(SEQ);dirty=1;
}
static void take_finish(const char *why){
    uint32_t ie=fm1_icfg();fm1_irq_off();take_cancel(why);pv_seq_stop(&player);pattern_loading=0;song_interrupt();
    fm1_icfg_set(ie);fm1_irq_on();scene_interrupt();
    if(take_finalize){take_finalize_files();return;}
    seq_page=TAKE_ARR_PAGE;take_row=0;if(screen!=ARP)(void)enter_screen(SEQ);song_routes();dirty=1;
}
static void take_arm(void){
    if(take_dirty&&take_confirm!=1){take_confirm=1;take_status="DISCARD EDIT? OCT+ AGAIN";return;}
    if(!project_name[0]||!mounted||!sel_quiet()||sequence_record||auto_mode==1||song_run||scene_mode||pattern_loading){take_status="SAVE PROJECT / STOP SOUND FIRST";return;}
    if(take_source==PR_SONG&&(take_type!=LT_MOTION||song.count)){song_prepare();if((!song_indexed||!song.count)){take_status="PREPARE SONG FIRST";return;}}
    else if(take_source==PR_SCENE&&take_type!=LT_MOTION){scene_prepare();if(!scene_indexed){take_status="PREPARE SCENE FIRST";return;}}
    if(render_gate!=1u||!player.sequence||!take_lease()){take_status="WAIT MIDI / WORKSPACE";return;}
    unsigned paused;if(!sel_lock(&paused)){take_status="STOP SOUND FIRST";return;}
    lt_capture *c=&take_work->cap;memset(c,0,sizeof *c);
    c->info=(lt_info){.mode=(uint8_t)take_source,.beats=macros.meter_beats,.unit=macros.meter_unit,.bpm=macros.bpm,.type=(uint8_t)take_type};
    mf_entry project,root;int rc=song_project(&project);
    if(!rc)rc=mf_write_begin(&vol,write_sector,sync_usb);
    if(!rc)rc=mf_mkdir(&vol,project.cluster,"TAKES",&root);
    if(!rc){c->folder=root.cluster;rc=lt_next_name(&vol,c->folder,c->base);}
    if(!rc)rc=take_open_stream(c,&c->mpr,c->runs,MF_RECORD_RUN_CAP);
    if(rc){
        take_abort_files(c);memset(&take_work->edit,0,sizeof take_work->edit);take_files_ready=0;take_dirty=0;take_active_name[0]=0;buffering=0;
        if(vol.write_failed||sie_fault){disconnect("USB ERROR - CHECK STICK");return;}
        resume_performance(paused);take_status="CANNOT RESERVE TAKE / CHECK USB";dirty=1;return;
    }
    take_active_name[0]=0;take_confirm=take_fault=take_dirty=take_pending_valid=take_finalize=take_files_ready=0;
    buffering=0;resume_performance(paused);
    uint32_t ie=fm1_icfg();fm1_irq_off();
    /* Snapshot the actual clock after the idle reservation. */
    uint32_t now=pv_clock_time(&player);take_origin=now-now%SQ_PHASES;
    take_recording=1;fm1_icfg_set(ie);fm1_irq_on();
    take_row=0;scene_bank_mode=0;
    seq_page=take_source==PR_SONG?6u:8u;song_routes();
    take_status=take_type==LT_ARR?"ARMED // LAUNCH A CLIP":"ARMED // FX/GLO: AUTOMATION";dirty=1;
}
static void take_load_failed(void){take_finish("TAKE STOPPED: CLIP NOT READY");}
static void take_loaded(unsigned slot,unsigned kind){
    (void)kind;if(!take_playing)return;
    if(pattern_dirty&(1u<<slot)){take_load_failed();return;}
    take_slot=slot;take_ready_mask=1;
}
static void take_lane_loaded(void){
    if(!take_playing)return;
    lt_edit *w=&take_work->edit;unsigned t=take_load_track,a=w->stage[t],p=SQ_SCENE_FIRST+a;lt_cmd *cmd=&w->play.cmd[t];
    int n=mp_lane_events(pattern_wire,pattern_reader.entry.size,cmd->lane);
    if(n<0){take_load_failed();return;}
    mp_lane_clear(&sequence_bank,p,t);w->resident[a][t]=(lt_cmd){0};
    while((unsigned)n>SQ_POOL_EVENTS-sequence_bank.count){
        int victim=-1;
        for(unsigned i=0;i<SQ_PATTERNS;i++)if(!pattern_protected(i)&&sequence_bank.used[i]&&(victim<0||pattern_cache[i].age<pattern_cache[victim].age))victim=(int)i;
        if(victim>=0){mp_clear(&sequence_bank,(unsigned)victim);memset(&pattern_cache[victim],0,sizeof pattern_cache[0]);continue;}
        unsigned evicted=0;for(unsigned j=0;j<2&&!evicted;j++)for(unsigned k=0;k<6;k++)
            if(w->resident[j][k].op&&(!(sequence_transport.scene_active&(1u<<k))||sequence_transport.scene_slot[k]!=j)&&(!(take_ready_mask&(1u<<k))||w->stage[k]!=j)){
                mp_lane_clear(&sequence_bank,SQ_SCENE_FIRST+j,k);w->resident[j][k]=(lt_cmd){0};evicted=1;break;}
        if(!evicted){take_load_failed();return;}
    }
    if(mp_lane_decode(&sequence_bank,p,t,pattern_wire,pattern_reader.entry.size,cmd->lane)){take_load_failed();return;}
    w->resident[a][t]=*cmd;take_ready_mask|=1u<<t;
}
static void take_schedule(const lt_row *event){
    lt_edit *w=&take_work->edit;uint32_t ie=fm1_icfg();fm1_irq_off();uint32_t now=pv_clock_time(&player);
    if(!take_clock_started&&w->info.type&&!w->motion_eof&&w->motion_horizon<2u*SQ_PHASES&&w->motion_wr-w->motion_rd<LT_MOTION_QUEUE){fm1_icfg_set(ie);fm1_irq_on();return;}
    if(!take_clock_started){take_play_origin=now-now%SQ_PHASES+2u*SQ_PHASES;take_clock_started=1;player.motion_grid=w->info.type!=LT_ARR;player.motion_deadline=take_play_origin;}
    uint32_t at=take_play_origin+(event?event->at:w->info.end);
    if((int32_t)(at-now)<=0){fm1_icfg_set(ie);fm1_irq_on();take_load_failed();return;}
    int rc=0;
    if(!event||(w->info.mode==PR_SONG&&event->cmd[0].op==PR_STOP))sq_timed(&sequence_transport,at,1);
    else if(w->info.mode==PR_SONG){
        unsigned ticks=event->cmd[0].op&LT_ONCE?sg_ticks_meter(&sequence_bank,take_slot,1,musical_bar()):0;
        sq_request(&sequence_transport,take_slot,0,ticks,0);if(!sequence_transport.armed)rc=-1;if(!rc)sq_timed(&sequence_transport,at,0);
    }else{
        uint8_t keys[6]={0};unsigned mask=0,once=0;
        for(unsigned t=0;t<6;t++)if(event->cmd[t].op){mask|=1u<<t;keys[t]=event->cmd[t].op==PR_STOP?SQ_SCENE_STOP:0;if(event->cmd[t].op&LT_ONCE)once|=1u<<t;}
        rc=sq_scene_request(&sequence_transport,mask,w->stage,keys,once,0);if(!rc)sq_timed(&sequence_transport,at,0);
    }
    take_seen_launch=sequence_transport.launch_serial;take_queued=!rc;take_final=!event;
    fm1_icfg_set(ie);fm1_irq_on();if(rc)take_load_failed();
}
/* Bounded directory iteration and a non-authoritative rotating reference
 * cache: references remain portable names, never persist USB cluster IDs. */
static int take_name_equal(const char *a,const char *b){
    while(*a&&*b){unsigned x=(uint8_t)*a++,y=(uint8_t)*b++;if(x>='a'&&x<='z')x-=32;if(y>='a'&&y<='z')y-=32;if(x!=y)return 0;}return !*a&&!*b;
}
static int take_resolve(lt_edit *w,const lt_cmd *cmd,sg_ref *r,mf_entry *f){
    for(unsigned i=0;i<32;i++)if(w->cache[i].key.op&&lt_cmd_equal(&w->cache[i].key,cmd)){*r=w->cache[i].ref;*f=w->cache[i].entry;return 0;}
    if(!w->resolve_state){
        w->resolve_key=*cmd;if(mf_open_dir(&vol,w->root,&w->resolve_dir))return -1;w->resolve_state=1;return 1;
    }
    if(!lt_cmd_equal(&w->resolve_key,cmd))return -1;
    mf_entry e;
    if(w->resolve_state==1){
        int rc=mf_next_dir(&w->resolve_dir,&e);if(rc!=1)return -1;
        if(take_name_equal(e.name,cmd->bank)){w->resolve_parent=e.cluster;if(mf_open_dir(&vol,e.cluster,&w->resolve_dir))return -1;w->resolve_state=2;}
        return 1;
    }
    char name[13];if(mp_name(cmd->name,name))return -1;
    int rc=mf_next_file(&w->resolve_dir,&e);if(rc!=1)return -1;
    if(!take_name_equal(e.name,name))return 1;
    if(e.size<16||e.size>MP_WIRE_MAX)return -1;
    *r=(sg_ref){w->resolve_parent,e.cluster,e.size};*f=e;
    w->cache[w->resolve_next++&31u]=(lt_cached_ref){*cmd,*r,*f};w->resolve_state=0;return 0;
}
static void take_service(void){
    if(take_finalize){take_finalize_files();return;}
    if(take_recording){
        if(take_fault||pv_clock_time(&player)-take_origin>=LT_MAX_TIME){take_finish("TAKE INTERRUPTED");return;}
        take_drain_live();return;
    }
    if(!take_playing)return;
    lt_edit *w=&take_work->edit;
    if(take_fault){take_finish("TAKE MOTION NOT READY");return;}
    if(pv_headroom(&player)&&take_motion_prefetch(w)){take_load_failed();return;}
    if(take_queued){
        if(sequence_transport.timed)return;
        if(take_final){take_finish("TAKE COMPLETE");return;}
        if(!(w->info.mode==PR_SONG&&w->play.cmd[0].op==PR_STOP)&&take_seen_launch==sequence_transport.launch_serial){take_load_failed();return;}
        take_play_row++;take_queued=take_ready_mask=w->play_valid=0;dirty=1;
    }
    if(w->info.type==LT_MOTION||take_play_row>=w->info.count){take_schedule(0);return;}
    if(w->play_valid&&take_clock_started&&(int32_t)(take_play_origin+w->play.at-pv_clock_time(&player))<=0){take_load_failed();return;}
    if(pattern_loading||!pv_headroom(&player))return;
    if(!w->play_valid){
        uint32_t prior=w->play.at;
        if(lt_read_row(&w->file,&w->info,take_play_row,&w->play)||(take_play_row&&(w->play.at<prior||(!w->info.type&&w->play.at==prior)))){take_load_failed();return;}
        w->play_valid=1;
    }
    if(lt_is_motion(&w->play)){take_play_row++;w->play_valid=0;return;}
    const lt_row *e=&w->play;
    if(take_clock_started&&(int32_t)(take_play_origin+e->at-pv_clock_time(&player))<=0){take_load_failed();return;}
    if(w->info.mode==PR_SONG){
        if((e->cmd[0].op&~LT_ONCE)==PR_PLAY&&!take_ready_mask){
            sg_ref r;mf_entry f;int rc=take_resolve(w,&e->cmd[0],&r,&f);if(rc<0){take_load_failed();return;}if(rc)return;
            int slot=pattern_fetch(r.parent,&f,TAKE_LOAD_SONG);
            if(slot==-2){take_load_failed();return;}if(slot<0)return;
            take_loaded((unsigned)slot,TAKE_LOAD_SONG);if(!take_playing)return;
        }
    }else for(unsigned t=0;t<6;t++)if((e->cmd[t].op&~LT_ONCE)==PR_PLAY&&!(take_ready_mask&(1u<<t))){
        unsigned active=sequence_transport.scene_active&(1u<<t);
        unsigned a=active?1u-sequence_transport.scene_slot[t]:lt_cmd_equal(&w->resident[1][t],&e->cmd[t])?1u:0u;
        w->stage[t]=(uint8_t)a;
        if(lt_cmd_equal(&w->resident[a][t],&e->cmd[t])){take_ready_mask|=1u<<t;continue;}
        sg_ref r;mf_entry f;int rc=take_resolve(w,&e->cmd[t],&r,&f);if(rc<0){take_load_failed();return;}if(rc)return;if(mf_open(&vol,&pattern_reader,&f)){take_load_failed();return;}
        pattern_offset=0;pattern_loading=1;pattern_load_kind=TAKE_LOAD_SCENE;take_load_track=t;return;
    }
    take_schedule(e);
}
static int take_select_row(uint32_t row){
    lt_edit *w=&take_work->edit;lt_row e,neighbor;uint32_t lo=0,hi=w->info.end-1;
    if(lt_read_row(&w->file,&w->info,row,&e))return -1;
    if(row){if(lt_read_row(&w->file,&w->info,row-1,&neighbor)||neighbor.at>e.at||(!w->info.type&&neighbor.at==e.at))return -1;lo=neighbor.at+!w->info.type;}
    if(row+1<w->info.count){if(lt_read_row(&w->file,&w->info,row+1,&neighbor)||neighbor.at<e.at||(!w->info.type&&neighbor.at==e.at))return -1;hi=neighbor.at-!w->info.type;}
    w->selected=e;w->selected_index=row;w->min_time=lo;w->max_time=hi;w->selected_valid=1;take_row=row;return 0;
}
static int take_find_row(int direction,unsigned motion,unsigned key,unsigned start){
    lt_edit *w=&take_work->edit;if(!w->info.count)return 0;
    uint32_t row=start;
    while(row<w->info.count){
        lt_row r;if(lt_read_row(&w->file,&w->info,row,&r))return -1;
        if(lt_is_motion(&r)==motion&&(!motion||r.cmd[0].lane==key))return take_select_row(row)?-1:1;
        fm1_wdt_feed();
        if(direction<0){if(!row)break;row--;}else row++;
    }return 0;
}
static void take_arrangement_window(void){
    lt_edit *w=&take_work->edit;w->arrangement_count=0;
    if(!w->selected_valid||lt_is_motion(&w->selected))return;
    uint32_t row=w->selected_index;
    /* Show selected launch and the next three launches, skipping motion. */
    while(row<w->info.count&&w->arrangement_count<4u){
        lt_row r;if(lt_read_row(&w->file,&w->info,row,&r))break;
        if(!lt_is_motion(&r)){unsigned j=w->arrangement_count++;w->arrangement[j]=r;w->arrangement_index[j]=row;}
        row++;fm1_wdt_feed();
    }
}
static int take_select_file(const mf_entry *e,uint32_t parent){
    lt_edit *w=&take_work->edit;mf_file f;lt_info info;
    if(lt_open(&vol,&f,e,&info))return -1;
    lt_row selected={0};unsigned found=0;uint32_t row=0,lo=0,hi=info.end-1u;
    if(info.type!=LT_MOTION)for(;row<info.count;row++){
        if(lt_read_row(&f,&info,row,&selected))return -1;
        if(!lt_is_motion(&selected)){found=1;break;}lo=selected.at;fm1_wdt_feed();
    }
    if(found&&row+1u<info.count){lt_row next;if(lt_read_row(&f,&info,row+1u,&next)||next.at<selected.at||(!info.type&&next.at==selected.at))return -1;hi=next.at-!info.type;}
    w->file=f;w->info=info;w->entry=*e;w->parent=parent;w->change=0;w->selected_valid=found;w->arrangement_count=0;
    w->selected=selected;w->selected_index=take_row=found?row:0;w->min_time=lo;w->max_time=hi;
    if(found)take_arrangement_window();
    memset(take_active_name,0,9);memcpy(take_active_name,e->name,strlen(e->name)-4u);take_source=info.mode;take_type=info.type;take_dirty=0;return 0;
}
static void take_play_action(void){
    if(take_active()){take_finish("TAKE STOPPED");return;}
    if(screen==SEQ&&seq_page==TAKE_FILE_PAGE&&!take_dirty){
        if(!take_work||!take_files_ready){take_file_refresh();return;}
        lt_edit *browse=&take_work->edit;const mf_entry *e=pattern_selected(&browse->files);
        if(e&&e->cluster!=browse->entry.cluster){unsigned paused;if(!sel_lock(&paused)){take_status="STOP SOUND FIRST";dirty=1;return;}
            int rc=take_select_file(e,browse->files.parent);buffering=0;resume_performance(paused);if(rc){take_status="TAKE READ FAILED";dirty=1;return;}}
    }
    if(!take_work||!take_work->edit.info.count||take_dirty){take_status="LOAD TAKE / SAVE EDIT FIRST";dirty=1;return;}
    lt_edit *w=&take_work->edit;
    if(w->info.bpm!=macros.bpm){take_status="SET RECORDED BPM IN FX";dirty=1;return;}
    if(w->info.beats!=macros.meter_beats||w->info.unit!=macros.meter_unit){take_status="SET RECORDED METER IN HOME";dirty=1;return;}
    unsigned paused;if(sequence_record||auto_mode==1||pattern_loading||song_run||scene_mode||!sel_lock(&paused)){take_status="STOP SOUND FIRST";dirty=1;return;}
    mf_entry project,root;int rc=song_project(&project)||(w->info.type!=LT_MOTION&&mf_find_dir(&vol,project.cluster,"PATTERNS",&root)!=1);
    if(!rc){w->root=w->info.type==LT_MOTION?0:root.cluster;rc=mf_open(&vol,&w->file,&w->entry);if(!rc&&w->info.type)rc=mf_open(&vol,&w->motion_file,&w->entry);}
    buffering=0;resume_performance(paused);
    if(rc||render_gate!=1u||!player.sequence){take_status=rc?"MISSING TAKE PATTERN":"WAIT MIDI READY";dirty=1;return;}
    memset(w->resident,0,sizeof w->resident);memset(w->stage,0,sizeof w->stage);memset(w->cache,0,sizeof w->cache);w->resolve_state=w->resolve_next=w->play_valid=0;
    w->motion_rd=w->motion_wr=w->motion_horizon=w->motion_eof=w->motion_index=0;memset(w->motion_mask,0,sizeof w->motion_mask);memset(w->ramp_mask,0,sizeof w->ramp_mask);
    take_fault=0;take_play_row=take_clock_started=take_queued=take_final=take_ready_mask=0;
    take_playing=1;scene_mode=w->info.type!=LT_MOTION&&w->info.mode==PR_SCENE;seq_page=TAKE_ARR_PAGE;song_routes();take_status="REPLAY // PLAY: STOP";dirty=1;
}
static int take_files_locked(void){
    mf_entry p,e;if(song_project(&p))return -1;
    int rc=mf_find_dir(&vol,p.cluster,"TAKES",&e);if(rc<0)return -1;
    if(mp_list_scan(&vol,&take_work->edit.files,rc?e.cluster:0,4u,0))return -1;
    take_browser_metadata();take_files_ready=1;return 0;
}
static void take_browser_metadata(void){
    lt_edit *w=&take_work->edit;
    memset(w->browser_valid,0,sizeof w->browser_valid);
    for(unsigned j=0;j<w->files.count;j++){
        mf_file f;lt_info info;if(!lt_open(&vol,&f,&w->files.row[j],&info)){
            w->browser_valid[j]=1;w->browser_type[j]=info.type;w->browser_bpm[j]=info.bpm;
            w->browser_duration[j]=(info.end/96u*60u+(info.end%96u)*60u/96u)/info.bpm;
        }fm1_wdt_feed();
    }
}
static void take_file_refresh(void){
    unsigned paused;dirty=1;if(take_active())return;
    if(!project_name[0]||!take_lease()){take_status="SAVE PROJECT / WORKSPACE";return;}
    if(!sel_lock(&paused)){take_status="STOP SOUND FIRST";return;}
    take_status=take_files_locked()?"TAKE LIST FAILED":"TAKE FILES READY";buffering=0;resume_performance(paused);
}
static void take_file_action(unsigned b){
    if(b&PREV){take_confirm=0;take_status="CANCELLED";return;}
    if(!take_work||!take_files_ready||take_file_op==4){take_file_refresh();return;}
    if(!sel_quiet()){take_status="STOP SOUND FIRST";return;}
    lt_edit *w=&take_work->edit;unsigned op=take_file_op;const mf_entry *sel=pattern_selected(&w->files);
    if((op==0||op==3||op==5)&&!sel){take_status="SELECT TAKE FILE";return;}
    if((op==1||op==2)&&!take_active_name[0]){take_status="NO ARRANGEMENT";return;}
    if(op==5&&take_dirty){take_status="SAVE / CANCEL EDIT FIRST";return;}
    if(!take_confirm){
        if(op==5){memset(take_name,0,9);memcpy(take_name,sel->name,strlen(sel->name)-4u);take_char=0;take_confirm=1;take_status="EDIT NAME // OCT+ RENAME";}
        else if(op==2){unsigned paused;if(!sel_lock(&paused)){take_status="STOP SOUND FIRST";return;}int rc=lt_next_name(&vol,w->parent,take_name);buffering=0;resume_performance(paused);if(rc){take_status="TAKE NAME ERROR";return;}take_char=0;take_confirm=1;take_status="EDIT NAME // OCT+ SAVE";}
        else{take_confirm=2;take_status=(op==0&&take_dirty)?"DISCARD EDIT? OCT+ AGAIN":"OCT+ AGAIN TO CONFIRM";}return;
    }
    unsigned paused;if(!sel_lock(&paused)){take_status="STOP SOUND FIRST";return;}
    int rc=-1;mf_entry saved,e;if(sel)e=*sel;take_confirm=0;
    if(op==0)rc=take_select_file(&e,w->files.parent);
    else if(!mf_write_begin(&vol,write_sector,sync_usb)){
        if(op==3)rc=mf_mut_remove(&vol,w->files.parent,&e,0);
        else if(op==5){char filename[13];if(!mp_name(take_name,filename)){lt_filename(filename,take_name);rc=mf_mut_rename(&vol,w->files.parent,&e,0,filename,&saved);}}
        else if(op==1||op==2){
            if(op==1)memcpy(take_name,take_active_name,9);
            rc=w->change==LT_EDIT_CLEAR?lt_clear_copy(&vol,w->parent,take_name,&w->file,&w->info,w->clear_first,w->clear_last,w->clear_at,op==1,&saved):
                lt_edit_copy(&vol,w->parent,take_name,&w->file,&w->info,w->selected_index,w->change,&w->selected,w->max_time,op==1,&saved);
        }
        if(mf_write_end(&vol))rc=-1;
        if(!rc){
            if(op==3){if(e.cluster==w->entry.cluster){w->info.count=0;take_dirty=0;take_active_name[0]=0;}}
            else if(op!=5||e.cluster==w->entry.cluster)rc=take_select_file(&saved,op==5?w->files.parent:w->parent);
            if(!rc)rc=take_files_locked();
            if(!rc&&op!=3){rc=mp_list_focus(&vol,&w->files,saved.cluster);if(!rc)take_browser_metadata();}
        }
    }
    take_status=rc?"TAKE FILE ACTION FAILED":"TAKE READY";buffering=0;if(!vol.write_failed)resume_performance(paused);else request_prepare();
}
static void take_knobs(const int32_t *k){
    if(take_active())return;
    unsigned any=0;for(unsigned i=0;i<7;i++)if(k[i])any=1;if(!any)return;
    dirty=1;
    if(seq_page==TAKE_FILE_PAGE){
        if(k[1]){take_file_op=clamped(take_file_op,k[1],5);take_confirm=0;}
        if(take_confirm==1){if(k[2])take_char=clamped(take_char,k[2],7);if(k[3]){memcpy(pattern_name,take_name,9);pattern_char=take_char;pattern_name_edit(k[3]);memcpy(take_name,pattern_name,9);}}
        else if(k[0]&&take_work){unsigned paused;if(sel_lock(&paused)){if(!take_files_ready)take_files_locked();if(pattern_move_locked(&take_work->edit.files,k[0]))take_status="TAKE LIST FAILED";else take_browser_metadata();buffering=0;resume_performance(paused);}else take_status="STOP SOUND FIRST";take_confirm=0;}
        return;
    }
    if(k[6]){take_type=clamped(take_type,k[6],LT_BOTH);take_confirm=0;}
    if(k[0]){take_source=clamped(take_source,k[0],1);take_confirm=0;}
    if(k[2]){take_action=clamped(take_action,k[2],6);take_confirm=0;}
    if(!take_work||!take_work->edit.info.count)return;
    lt_edit *w=&take_work->edit;
    if(k[1]){if(take_dirty){take_status="SAVE OR CANCEL EDIT FIRST";}else{unsigned paused;if(sel_lock(&paused)){uint32_t from=w->selected_valid&&!lt_is_motion(&w->selected)?(k[1]>0?take_row+1u:take_row?take_row-1u:UINT32_MAX):0u;
        int found=take_find_row(k[1]>0?1:-1,0,0,from);if(found<0)take_status="ROW READ FAILED";else if(found)take_arrangement_window();buffering=0;resume_performance(paused);}else take_status="STOP SOUND FIRST";}}
    if(k[4])take_track=clamped(take_track,k[4],w->info.mode==PR_SONG?0:5);
    if(k[3]&&w->selected_valid&&!lt_is_motion(&w->selected)){
        if(take_action==2){
            if(take_dirty&&w->change!=LT_EDIT_END){take_status="SAVE OR CANCEL ROW EDIT";return;}
            if(!take_dirty){unsigned paused;lt_row last;if(!sel_lock(&paused)){take_status="STOP SOUND FIRST";return;}int rc=lt_read_row(&w->file,&w->info,w->info.count-1u,&last);buffering=0;resume_performance(paused);if(rc){take_status="ROW READ FAILED";return;}w->min_time=last.at+1;w->max_time=w->info.end;}
            w->max_time=w->min_time+clamped(w->max_time-w->min_time,k[3],LT_MAX_TIME-w->min_time);w->change=LT_EDIT_END;take_dirty=1;
        }else{
            if(take_dirty&&w->change!=LT_EDIT_ROW){take_status="SAVE OR CANCEL EDIT FIRST";return;}
            w->selected.at=w->min_time+clamped(w->selected.at-w->min_time,k[3],w->max_time-w->min_time);w->change=LT_EDIT_ROW;take_dirty=1;
        }
    }
}
static void take_buttons(unsigned b){
    dirty=1;if(take_active()){if(b&PREV)take_finish("TAKE STOPPED");return;}
    if(seq_page==TAKE_FILE_PAGE){take_file_action(b);return;}
    if(b&PREV){
        take_confirm=0;if(take_dirty&&take_work){unsigned paused;if(sel_lock(&paused)){if(!take_select_row(take_row)){take_dirty=0;take_work->edit.change=0;}buffering=0;resume_performance(paused);}}
        take_status="CANCELLED";return;
    }
    if(take_action==0){take_arm();return;}
    if(take_action==6){if(take_dirty&&take_confirm!=1){take_confirm=1;take_status="DISCARD EDIT? OCT+ AGAIN";return;}take_release();take_status="TAKE CLOSED";return;}
    if(!take_work||!take_work->edit.selected_valid||lt_is_motion(&take_work->edit.selected)){take_status="SELECT LAUNCH ROW";return;}
    lt_edit *w=&take_work->edit;unsigned t=w->info.mode==PR_SONG?0:take_track;
    if(take_dirty&&w->change!=LT_EDIT_ROW){take_status="SAVE OR CANCEL EDIT FIRST";return;}
    if(take_action==1){if(w->info.count<=1){take_status="DELETE FILE TO REMOVE LAST ROW";return;}w->change=LT_EDIT_DELETE;}
    else if(take_action==3||take_action==4){
        w->selected.cmd[t]=(lt_cmd){.op=take_action==3?PR_STOP:PR_KEEP};
        unsigned mask=0;for(unsigned j=0;j<6;j++)mask|=w->selected.cmd[j].op;
        if(!mask&&w->info.count<=1){unsigned paused;if(sel_lock(&paused)){(void)take_select_row(take_row);buffering=0;resume_performance(paused);}take_status="DELETE FILE TO REMOVE LAST ROW";return;}w->change=mask?LT_EDIT_ROW:LT_EDIT_DELETE;
    }else if(take_action==5){
        const mf_entry *bank=pattern_selected(&pattern_banks),*f=pattern_selected(&pattern_files);
        if(!bank||!f){take_status="SELECT PATTERN ON BANK PAGE";return;}
        char name[9]={0};memcpy(name,f->name,strlen(f->name)-4u);
        take_command(&w->selected.cmd[t],bank->name,name,w->info.mode==PR_SONG?0:scene_src_lane,w->selected.cmd[t].op&LT_ONCE);w->change=LT_EDIT_ROW;
    }else return;
    take_dirty=1;take_status="EDIT STAGED // SAVE IN TAKE FILE";
}
static void ui_take(void){
    char s[48];unsigned n;
    text_region(0,25,240,seq_page==TAKE_ARR_PAGE?"TAKE ARR 11/12":"TAKE FILE 12/12",BLUE,0,2,1);
    if(take_recording||take_finalize){
        lt_capture *c=&take_work->cap;n=0;s[0]=0;
        str_add(s,&n,"ROWS ");num_add(s,&n,c->rows+c->event_wr-c->event_rd+c->held_valid+c->launch_held_valid);
        text_region(0,70,240,s,GREEN,0,2,1);textline(130,"REC: FINISH",WHITE,2);return;
    }
    lt_edit *w=take_work?&take_work->edit:0;
    if(seq_page==TAKE_FILE_PAGE&&!take_playing){
        for(unsigned j=0;j<MP_ROWS;j++){
            n=0;s[0]=0;unsigned selected=w&&j==w->files.selected;
            if(w&&j<w->files.count){
                str_add(s,&n,selected?"> ":"  ");name_add(s,&n,w->files.row[j].name,strlen(w->files.row[j].name)-4u);
                while(n<13u)s[n++]=' ';
                s[n]=0;
                if(w->browser_valid[j]){
                    str_add(s,&n,w->browser_type[j]==LT_ARR?"ARR ":w->browser_type[j]==LT_MOTION?"AUTO ":"BOTH ");
                    unsigned seconds=w->browser_duration[j];num_add(s,&n,seconds/60u);str_add(s,&n,":");if(seconds%60u<10u)str_add(s,&n,"0");num_add(s,&n,seconds%60u);str_add(s,&n,"  ");num_add(s,&n,w->browser_bpm[j]);
                }else str_add(s,&n,"INVALID");
            }
            text_region(6,43+j*10u,228,s,selected?GREEN:WHITE,0,1,0);
        }
        char base[9]={0};if(w&&w->files.count){const char *name=w->files.row[w->files.selected].name;memcpy(base,name,strlen(name)-4u);}
        compact_cell_at(0,124,"K1 FILE",base[0]?base:"NONE");compact_cell_at(1,124,"K2 ACTION",take_file_actions[take_file_op]);
        n=0;s[0]=0;num_add(s,&n,take_char+1u);compact_cell_at(2,124,"K3 CHAR",take_confirm==1?s:"--");
        compact_cell_at(3,124,"K4 NAME",take_confirm==1?take_name:"--");
        seq_feedback(169,take_status,take_dirty?RED:GREEN);
        textline(215,take_confirm==1?"OCT+ SAVE // OCT- CANCEL":"OCT+ APPLY // OCT- CANCEL // PLAY",BLUE,1);return;
    }
    if(take_playing){n=0;s[0]=0;str_add(s,&n,"REPLAY ROW ");num_add(s,&n,take_play_row+1u);str_add(s,&n," / ");num_add(s,&n,w->info.count);text_region(0,70,240,s,GREEN,0,2,1);textline(130,"PLAY: STOP",WHITE,2);return;}
    compact_cell(0,"K1 SOURCE",take_source==PR_SONG?"SONG":"SCENE");
    n=0;s[0]=0;if(w&&w->selected_valid&&!lt_is_motion(&w->selected)){str_add(s,&n,"#");num_add(s,&n,take_row+1u);}else str_add(s,&n,"NONE");compact_cell(1,"K2 LAUNCH",s);
    compact_cell(2,"K3 ACTION",take_actions[take_action]);
    n=0;s[0]=0;uint32_t at=w&&w->selected_valid&&!lt_is_motion(&w->selected)?(take_action==2?(w->change==LT_EDIT_END?w->max_time:w->info.end):w->selected.at):0;num_add(s,&n,at/SQ_PHASES);str_add(s,&n,"+");num_add(s,&n,at%SQ_PHASES);compact_cell(3,take_action==2?"K4 END":"K4 TIME",s);
    for(unsigned j=0;j<4;j++){
        n=0;s[0]=0;if(w&&j<w->arrangement_count){
            const lt_row *r=j?&w->arrangement[j]:&w->selected;
            unsigned t=w->info.mode==PR_SONG?0:take_track;const lt_cmd *cmd=&r->cmd[t];
            num_add(s,&n,r->at/SQ_PHASES);str_add(s,&n,"+");num_add(s,&n,r->at%SQ_PHASES);str_add(s,&n," ");
            if((cmd->op&~LT_ONCE)==PR_PLAY){str_add(s,&n,cmd->bank);str_add(s,&n,"/");str_add(s,&n,cmd->name);}else str_add(s,&n,cmd->op==PR_STOP?"STOP":"KEEP");
        }
        text_region(6,93+j*11u,228,s,j?WHITE:GREEN,0,1,0);
    }
    n=0;s[0]=0;str_add(s,&n,take_type==LT_ARR?"ARR // ":take_type==LT_MOTION?"AUTO // ":"BOTH // ");str_add(s,&n,take_dirty?"SAVE EDIT":"AUTO SAVE");textline(139,s,GREEN,UI_MEDIUM);
    seq_feedback(163,take_status,take_dirty?RED:GREEN);
    textline(201,"ALGO: REC TYPE // OCT+: ACTION",BLUE,1);textline(215,"PLAY: REPLAY // SELECT: PAGE",BLUE,1);
}

/* ARP TAKE AUTO operates only on the selected MPR's automation rows.
 * All edits remain staged until TAKE FILE SAVE/SAVE AS. */
static unsigned take_auto_key(void){return active_slot*SQ_AUTO_TARGETS+auto_target;}
static void take_arr_focus(void){
    if(!take_work||take_active()||take_dirty)return;
    lt_edit *w=&take_work->edit;
    if(w->selected_valid&&!lt_is_motion(&w->selected))return;
    unsigned paused;if(!sel_lock(&paused))return;
    w->selected_valid=0;
    if(w->info.type!=LT_MOTION&&take_find_row(1,0,0,0)>0)take_arrangement_window();else w->arrangement_count=0;
    buffering=0;resume_performance(paused);
}
static void take_auto_focus(void){
    if(!take_work||take_active()||take_dirty)return;
    lt_edit *w=&take_work->edit;unsigned paused;
    if(!w->info.type||!sel_lock(&paused))return;
    w->selected_valid=0;int rc=take_find_row(1,1,take_auto_key(),0);
    take_status=rc<0?"MOTION READ ERROR":rc?"MOTION POINT SELECTED":"NO POINTS FOR TARGET";
    buffering=0;resume_performance(paused);
}
static void take_auto_knobs(const int32_t *k){
    if(!take_work||!take_work->edit.info.type){take_status="LOAD AUTO/BOTH TAKE IN SEQ";dirty=1;return;}
    lt_edit *w=&take_work->edit;
    if(k[0]||k[4]){
        if(take_dirty){take_status="SAVE / CANCEL EDIT FIRST";dirty=1;return;}
        active_slot=clamped(active_slot,k[4],SQ_TRACKS-1u);auto_target=clamped(auto_target,k[0],SQ_AUTO_TARGETS-1u);take_auto_focus();
    }
    if(k[1]&&!take_dirty){
        unsigned paused;if(sel_lock(&paused)){
            uint32_t from=w->selected_valid?(k[1]>0?w->selected_index+1u:w->selected_index?w->selected_index-1u:UINT32_MAX):0;
            int rc=take_find_row(k[1]>0?1:-1,1,take_auto_key(),from);
            if(rc<0)take_status="MOTION READ ERROR";
            buffering=0;resume_performance(paused);
        }
    }
    if(!w->selected_valid||!lt_is_motion(&w->selected)||w->selected.cmd[0].lane!=take_auto_key()){dirty=1;return;}
    if(take_dirty&&w->change!=LT_EDIT_ROW){take_status="SAVE / CANCEL EDIT FIRST";dirty=1;return;}
    unsigned value=(uint8_t)w->selected.cmd[0].bank[0];
    if(k[2]){
        value=clamped(value==SG_AUTO_RELEASE?0u:value,k[2],cc_specs[auto_target].max);
        w->selected.cmd[0].bank[0]=(char)value;w->change=LT_EDIT_ROW;take_dirty=1;
    }
    if(k[3]){
        w->selected.at=w->min_time+clamped(w->selected.at-w->min_time,k[3],w->max_time-w->min_time);
        w->change=LT_EDIT_ROW;take_dirty=1;
    }
    if(k[6]){
        unsigned mode=clamped(value==SG_AUTO_RELEASE?2u:lt_motion_length(&w->selected)?1u:0u,k[6],2u);
        if(mode==1){
            unsigned paused;if(!sel_lock(&paused)){take_status="STOP SOUND FIRST";dirty=1;return;}
            uint32_t j=w->selected_index+1u;lt_row next;int rc=-1;
            while(j<w->info.count){
                if(lt_read_row(&w->file,&w->info,j++,&next))break;
                if(lt_is_motion(&next)&&next.cmd[0].lane==take_auto_key()){
                    unsigned end=(uint8_t)next.cmd[0].bank[0];
                    if(next.at>w->selected.at&&end!=SG_AUTO_RELEASE){
                        if(value==SG_AUTO_RELEASE)value=cc_get(auto_target,&tracks[active_slot],&project_eq,&macros);
                        lt_row candidate;lt_motion_row(&candidate,w->selected.at,take_auto_key(),value);
                        rc=lt_motion_ramp(&candidate,end,next.at-w->selected.at);if(!rc)w->selected=candidate;
                    }break;
                }fm1_wdt_feed();
            }
            buffering=0;resume_performance(paused);
            if(rc){take_status="LINEAR NEEDS NEXT VALUE POINT";dirty=1;return;}
        }else lt_motion_row(&w->selected,w->selected.at,take_auto_key(),mode==2?SG_AUTO_RELEASE:value==SG_AUTO_RELEASE?cc_get(auto_target,&tracks[active_slot],&project_eq,&macros):value);
        w->change=LT_EDIT_ROW;take_dirty=1;
    }
    if(take_dirty)take_status="EDIT STAGED // SAVE IN TAKE FILE";
    dirty=1;
}
static void take_auto_buttons(unsigned b){
    if(!take_work)return;
    lt_edit *w=&take_work->edit;
    if(b&PREV){
        if(take_dirty){unsigned paused;if(sel_lock(&paused)){
            if(w->change==LT_EDIT_CLEAR||!take_select_row(w->selected_index)){take_dirty=0;w->change=0;}
            buffering=0;resume_performance(paused);
        }}
        take_status="EDIT CANCELLED";dirty=1;return;
    }
    if(!w->selected_valid||!lt_is_motion(&w->selected)||w->selected.cmd[0].lane!=take_auto_key())return;
    if(!take_dirty){w->change=LT_EDIT_DELETE;take_dirty=1;take_status="DELETE STAGED // SAVE / OCT- UNDO";}
    else take_status="EDIT STAGED // SAVE IN TAKE FILE";
    dirty=1;
}
static void take_clear_action(unsigned b){
    if(!take_work||!take_work->edit.info.type){auto_status="LOAD AUTO/BOTH TAKE FIRST";dirty=1;return;}
    lt_edit *w=&take_work->edit;
    if(b&PREV){
        if(auto_confirm){auto_confirm=0;auto_status="CLEAR CANCELLED";}
        else if(take_dirty&&w->change==LT_EDIT_CLEAR){take_dirty=0;w->change=0;auto_status="CLEAR UNDONE";}
        else auto_status="NOTHING TO UNDO";
        dirty=1;return;
    }
    if(take_dirty){auto_status="SAVE / CANCEL TAKE EDIT FIRST";dirty=1;return;}
    if(!auto_confirm){auto_confirm=1;auto_status="OCT+ AGAIN TO CLEAR // OCT- CANCEL";dirty=1;return;}
    auto_confirm=0;
    w->clear_first=auto_scope==3?0:active_slot*SQ_AUTO_TARGETS+(auto_scope<2?auto_target:0);
    w->clear_last=auto_scope==3?SG_AUTO_KEYS:auto_scope==2?(active_slot+1u)*SQ_AUTO_TARGETS:w->clear_first+1u;
    w->clear_at=auto_scope?UINT32_MAX:auto_step_pick;
    w->change=LT_EDIT_CLEAR;take_dirty=1;auto_status="CLEAR STAGED // SAVE / OCT- UNDO";dirty=1;
}
static void ui_take_auto(void){
    char s[48]={0};unsigned n=0;
    str_add(s,&n,"TAKE AUTO 3/4 // T");num_add(s,&n,active_slot+1u);textline(31,s,BLUE,1);
    lt_edit *w=take_work?&take_work->edit:0;
    unsigned valid=w&&w->selected_valid&&lt_is_motion(&w->selected)&&w->selected.cmd[0].lane==take_auto_key();
    pattern_cell(0,"K1 TARGET",cc_specs[auto_target].name);
    n=0;s[0]=0;if(valid)num_add(s,&n,w->selected_index+1u);else str_add(s,&n,"NONE");pattern_cell(1,"K2 EVENT",s);
    unsigned value=valid?(uint8_t)w->selected.cmd[0].bank[0]:0;
    n=0;s[0]=0;if(valid&&value!=SG_AUTO_RELEASE)num_add(s,&n,value);else str_add(s,&n,"--");pattern_cell(2,"K3 VALUE",s);
    n=0;s[0]=0;if(valid){num_add(s,&n,w->selected.at/SQ_PHASES);str_add(s,&n,"+");num_add(s,&n,w->selected.at%SQ_PHASES);}else str_add(s,&n,"--");pattern_cell(3,"K4 TIME",s);
    textline(144,valid?(value==SG_AUTO_RELEASE?"RELEASE":lt_motion_length(&w->selected)?"LINEAR":"HOLD"):"NO POINT SELECTED",GREEN,1);
    textline(160,take_dirty?"UNSAVED CHANGE":take_active_name[0]?take_active_name:"LOAD TAKE ON SEQ TAKE FILE",WHITE,1);
    textline(180,"PRESET: TRACK // ALGO: SHAPE",BLUE,1);
    textline(204,"PLAY: RUN // OCT+: DEL // OCT- UNDO",WHITE,1);
}
