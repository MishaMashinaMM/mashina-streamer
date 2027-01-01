/* Live capture/replay borrows CHOP only; USB is exclusively foreground-owned.
 * WAV is a final-mix stereo PCM16 stream, MPR2 is a stream of named commands. */
static const char *const take_actions[]={"ARM","DELETE","END","STOP","KEEP","REPLACE","CLOSE"};
static const char *const take_file_actions[]={"LOAD","SAVE","SAVE AS","DELETE","REFRESH"};
static const char *const take_formats[]={"ARR","AUDIO","BOTH"};
static unsigned take_files_ready,take_slot;
static int take_lease(void){
    if(take_work)return 1;
    if((uintptr_t)_chop_end-(uintptr_t)_chop_start<sizeof(lt_work))return 0;
    tools_release();take_work=(lt_work *)(void *)_chop_start;memset(take_work,0,sizeof *take_work);take_files_ready=0;return 1;
}
static void take_release(void){
    /* Media loss/project reset must never resume writes to an abandoned chain. */
    if(take_finalize||take_recording){if(vol.writing){vol.write_failed=1;vol.writing=0;}}
    take_work=0;take_recording=take_playing=take_finalize=take_dirty=take_pending_valid=take_fault=0;
    take_row=take_confirm=take_files_ready=0;take_active_name[0]=0;
}
static void take_cancel(const char *why){
    if(take_recording){
        take_end=pv_clock_time(&player)-take_origin;
        take_recording=take_pending_valid=0;take_finalize=1;
    }else if(!take_playing)return;
    take_playing=0;take_status=why;dirty=1;
}
static unsigned take_underruns(void){unsigned n=0;for(unsigned t=0;t<PV_TRACKS;t++)n+=player.track[t].underruns;return n;}
static void take_capture_irq(uint32_t before,const int32_t *pcm){
    if(!take_recording||!take_work||take_fault)return;
    lt_capture *c=&take_work->cap;
    /* Stop at the first detected discontinuity rather than insert silence. */
    unsigned event=take_format!=LT_AUDIO&&before!=sequence_transport.launch_serial&&take_pending_valid;
    if(take_format!=LT_ARR){
        if(audio_late!=c->late||take_underruns()!=c->underruns||player.sequence_misses!=c->misses){take_fault=2;return;}
        if(c->pcm_wr-c->pcm_rd>LT_AUDIO_BYTES-HALF_FRAMES*4u){take_fault=1;return;}
    }
    if(event){
        c->pending.at=sequence_transport.launch_time-take_origin;
        if(c->pending.at>=LT_MAX_TIME||c->event_wr-c->event_rd>=LT_EVENT_RING){take_fault=1;return;}
    }
    if(take_format!=LT_ARR&&lt_pcm_push(c,pcm,HALF_FRAMES)){take_fault=1;return;}
    if(event){take_pending_valid=0;if(lt_event_push(c,&c->pending)){take_fault=1;return;}dirty=1;}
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
static int take_drain_event(lt_capture *c){
    uint32_t rd=c->event_rd;if(rd==c->event_wr)return 0;
    __asm__ volatile("" ::: "memory");
    const lt_row *r=&c->event[rd&(LT_EVENT_RING-1u)];
    if(c->held_valid&&c->held.at!=r->at){if(c->held.at>r->at)return -1;int rc=take_write_event(c);if(rc)return rc;}
    if(!c->held_valid){c->held=*r;c->held_valid=1;}
    else for(unsigned t=0;t<6;t++)if(r->cmd[t].op)c->held.cmd[t]=r->cmd[t];
    __asm__ volatile("" ::: "memory");c->event_rd=rd+1u;return 0;
}
static int take_drain_pcm(lt_capture *c,unsigned final){
    uint32_t rd=c->pcm_rd,n=c->pcm_wr-rd;
    if(!n||(!final&&n<MF_RECORD_BATCH_BYTES))return 0;
    unsigned off=rd&(LT_AUDIO_BYTES-1u);if(n>MF_RECORD_BATCH_BYTES)n=MF_RECORD_BATCH_BYTES;if(n>LT_AUDIO_BYTES-off)n=LT_AUDIO_BYTES-off;
    if(n>MF_RECORD_MAX_PCM-(c->wav.size-44u))return -2;
    __asm__ volatile("" ::: "memory");int rc=mf_record_append(&c->wav,c->pcm+off,n);if(rc)return rc;
    c->pcm_bytes+=n;__asm__ volatile("" ::: "memory");c->pcm_rd=rd+n;return 0;
}
static void take_drain_live(void){
    if(!take_recording||take_fault||!take_work||!pv_headroom(&player))return;
    lt_capture *c=&take_work->cap;int rc=0;
    /* At most one audio batch plus one arrangement row; refill gets the next
       foreground opportunity. An append may grow a bounded FAT extent. */
    if(take_format!=LT_ARR)rc=take_drain_pcm(c,0);
    if(!rc&&take_format!=LT_AUDIO)rc=take_drain_event(c);
    if(rc)take_fault=rc==-2?3u:4u;
}
static void take_verify_progress(void *ctx,unsigned pct){
    (void)ctx;char s[40]={0};unsigned n=0;str_add(s,&n,"VERIFYING TAKE ");num_add(s,&n,pct);str_add(s,&n,"%");probe_status(s);fm1_wdt_feed();
}
static int take_open_stream(lt_capture *c,mf_record *r,unsigned wav,mf_record_run *runs,unsigned cap){
    char file[13];lt_filename(file,c->base,wav);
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
        if(c->wav.v&&!vol.write_failed)mf_record_abort(&c->wav);
    }
    if(vol.writing){if(sie_fault){vol.write_failed=1;vol.writing=0;}else mf_write_end(&vol);}
}
static int take_files_locked(void);
static int take_select_file(const mf_entry *e,uint32_t parent);
static void take_finalize_files(void){
    if(!take_finalize||!take_work)return;
    lt_capture *c=&take_work->cap;unsigned fault=take_fault,paused=suspend_performance();
    buffering=1;take_status="FINALIZING USB TAKE";probe_status(take_status);
    int rc=0,arr_saved=0,wav_saved=0;mf_entry mpr={0},wav={0};uint32_t parent=c->folder;
    char base[9];memcpy(base,c->base,9);
    if(!vol.write_failed&&!sie_fault){
        /* Capture is stopped. Drain only contiguous accepted data; clean
           no-space leaves the persisted prefix eligible for verification. */
        if(take_format!=LT_ARR)while(c->pcm_rd!=c->pcm_wr){rc=take_drain_pcm(c,1);if(rc)break;fm1_wdt_feed();}
        if(rc)fault=rc==-2?3u:4u;
        if(take_format!=LT_AUDIO&&!vol.write_failed&&!sie_fault){
            rc=0;while(c->event_rd!=c->event_wr){rc=take_drain_event(c);if(rc)break;fm1_wdt_feed();}
            if(!rc)rc=take_write_event(c);
            if(rc)fault=rc==-2?3u:4u;
            if(c->rows&&!vol.write_failed&&!sie_fault){
                c->info.count=c->rows;c->info.end=take_end;
                if(c->info.end<=c->last_at)c->info.end=c->last_at+1u;
                if(c->info.end>LT_MAX_TIME)c->info.end=LT_MAX_TIME;
                uint8_t h[LT_HEADER];if(!lt_header_encode(&c->info,h)&&!mf_record_finish_header(&c->mpr,&mpr,c->rows*LT_ROW,h))arr_saved=1;else fault=4;
            }
        }
        if(take_format!=LT_ARR&&c->pcm_bytes&&!sie_fault&&!vol.write_failed){
            if(!mf_record_finish_stereo(&c->wav,&wav))wav_saved=1;else fault=4;
        }
    }
    take_abort_files(c);if(vol.write_failed||sie_fault)fault=4;
    take_finalize=take_fault=take_pending_valid=0;take_dirty=take_files_ready=0;take_row=0;
    memset(&take_work->edit,0,sizeof take_work->edit);
    take_active_name[0]=0;
    if(arr_saved&&!fault){(void)take_select_file(&mpr,parent);}
    else if(arr_saved&&!vol.write_failed&&!sie_fault){(void)take_select_file(&mpr,parent);}
    if(wav_saved&&!arr_saved)memcpy(take_active_name,base,9);
    take_status=fault==4?"USB ERROR / CHECK STICK":fault?(arr_saved||wav_saved?"INTERRUPTED | PREFIX SAVED":"INTERRUPTED | NO TAKE"):
        arr_saved&&wav_saved?"WAV + MPR SAVED":wav_saved?"STEREO WAV SAVED":arr_saved?"ARRANGEMENT SAVED":"NO LAUNCHES / EMPTY TAKE";
    buffering=0;
    if(vol.write_failed||sie_fault){disconnect("USB ERROR - CHECK STICK");return;}
    if(auto_pending)request_prepare();else resume_performance(paused);
    seq_page=TAKE_ARR_PAGE;(void)enter_screen(SEQ);dirty=1;
}
static void take_finish(const char *why){
    uint32_t ie=fm1_icfg();fm1_irq_off();take_cancel(why);pv_seq_stop(&player);pattern_loading=0;song_interrupt();
    fm1_icfg_set(ie);fm1_irq_on();scene_interrupt();
    if(take_finalize){take_finalize_files();return;}
    seq_page=TAKE_ARR_PAGE;take_row=0;song_routes();dirty=1;
}
static void take_arm(void){
    if(take_dirty&&take_confirm!=1){take_confirm=1;take_status="DISCARD EDIT? OCT+ AGAIN";return;}
    if(!project_name[0]||!mounted||!sel_quiet()||sequence_record||song_run||scene_mode||pattern_loading){take_status="SAVE PROJECT / STOP SOUND FIRST";return;}
    if(take_source==PR_SONG){song_prepare();if(take_format!=LT_AUDIO&&(!song_indexed||!song.count)){take_status="PREPARE SONG FIRST";return;}}
    else if(take_source==PR_SCENE){scene_prepare();if(take_format!=LT_AUDIO&&!scene_indexed){take_status="PREPARE SCENE FIRST";return;}}
    if(take_format==LT_AUDIO){if(!song_indexed&&song.count)song_prepare();if(!scene_indexed)scene_prepare();}
    if(take_format!=LT_AUDIO&&take_source>PR_SCENE){take_status="CHOOSE SONG OR SCENE";return;}
    if(render_gate!=1u||!player.sequence||!take_lease()){take_status="WAIT MIDI / WORKSPACE";return;}
    unsigned paused;if(!sel_lock(&paused)){take_status="STOP SOUND FIRST";return;}
    lt_capture *c=&take_work->cap;memset(c,0,sizeof *c);
    c->info=(lt_info){.mode=(uint8_t)take_source,.beats=macros.meter_beats,.unit=macros.meter_unit,.bpm=macros.bpm};
    mf_entry project,root;int rc=song_project(&project);
    if(!rc)rc=mf_write_begin(&vol,write_sector,sync_usb);
    if(!rc)rc=mf_mkdir(&vol,project.cluster,"TAKES",&root);
    if(!rc){c->folder=root.cluster;rc=lt_next_name(&vol,c->folder,c->base);}
    unsigned arr_cap=take_format==LT_BOTH?256u:MF_RECORD_RUN_CAP;
    if(!rc&&take_format!=LT_AUDIO)rc=take_open_stream(c,&c->mpr,0,c->runs,arr_cap);
    if(!rc&&take_format!=LT_ARR)rc=take_open_stream(c,&c->wav,1,c->runs+(take_format==LT_BOTH?arr_cap:0),take_format==LT_BOTH?MF_RECORD_RUN_CAP-arr_cap:MF_RECORD_RUN_CAP);
    if(rc){
        take_abort_files(c);memset(&take_work->edit,0,sizeof take_work->edit);take_files_ready=0;take_dirty=0;take_active_name[0]=0;buffering=0;
        if(vol.write_failed||sie_fault){disconnect("USB ERROR - CHECK STICK");return;}
        resume_performance(paused);take_status="CANNOT RESERVE TAKE / CHECK USB";dirty=1;return;
    }
    take_active_name[0]=0;take_confirm=take_fault=take_dirty=take_pending_valid=take_finalize=take_files_ready=0;
    buffering=0;resume_performance(paused);
    uint32_t ie=fm1_icfg();fm1_irq_off();
    /* Snapshot the actual clock and error counters after the idle reservation. */
    uint32_t now=pv_clock_time(&player);take_origin=now-now%SQ_PHASES;
    c->late=audio_late;c->underruns=take_underruns();c->misses=player.sequence_misses;
    take_recording=1;fm1_icfg_set(ie);fm1_irq_on();
    take_row=0;scene_bank_mode=0;
    if(take_source<=PR_SCENE){seq_page=take_source==PR_SONG?6u:8u;song_routes();}
    else {seq_page=TAKE_ARR_PAGE;(void)enter_screen(HOME);}
    take_status=take_format==LT_ARR?"ARMED | LAUNCH A CLIP":"RECORDING | REC: FINISH";dirty=1;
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
    if(!take_clock_started){take_play_origin=now-now%SQ_PHASES+2u*SQ_PHASES;take_clock_started=1;}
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
    if(take_queued){
        if(sequence_transport.timed)return;
        if(take_final){take_finish("TAKE COMPLETE");return;}
        if(!(w->info.mode==PR_SONG&&w->play.cmd[0].op==PR_STOP)&&take_seen_launch==sequence_transport.launch_serial){take_load_failed();return;}
        take_play_row++;take_queued=take_ready_mask=w->play_valid=0;dirty=1;
    }
    if(take_play_row>=w->info.count){take_schedule(0);return;}
    if(w->play_valid&&take_clock_started&&(int32_t)(take_play_origin+w->play.at-pv_clock_time(&player))<=0){take_load_failed();return;}
    if(pattern_loading||!pv_headroom(&player))return;
    if(!w->play_valid){
        uint32_t prior=w->play.at;
        if(lt_read_row(&w->file,&w->info,take_play_row,&w->play)||(take_play_row&&w->play.at<=prior)){take_load_failed();return;}
        w->play_valid=1;
    }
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
    if(row){if(lt_read_row(&w->file,&w->info,row-1,&neighbor)||neighbor.at>=e.at)return -1;lo=neighbor.at+1;}
    if(row+1<w->info.count){if(lt_read_row(&w->file,&w->info,row+1,&neighbor)||neighbor.at<=e.at)return -1;hi=neighbor.at-1;}
    w->selected=e;w->selected_index=row;w->min_time=lo;w->max_time=hi;w->selected_valid=1;take_row=row;return 0;
}
static int take_select_file(const mf_entry *e,uint32_t parent){
    lt_edit *w=&take_work->edit;mf_file f;lt_info info;
    if(lt_open(&vol,&f,e,&info))return -1;
    lt_row first,next;uint32_t hi=info.end-1;
    if(lt_read_row(&f,&info,0,&first))return -1;
    if(info.count>1){if(lt_read_row(&f,&info,1,&next)||next.at<=first.at)return -1;hi=next.at-1;}
    w->file=f;w->info=info;w->entry=*e;w->parent=parent;w->change=0;w->selected_valid=1;
    w->selected=first;w->selected_index=take_row=0;w->min_time=0;w->max_time=hi;
    memset(take_active_name,0,9);memcpy(take_active_name,e->name,strlen(e->name)-4u);take_source=info.mode;take_dirty=0;return 0;
}
static void take_play_action(void){
    if(take_active()){take_finish("TAKE STOPPED");return;}
    if(!take_work||!take_work->edit.info.count||take_dirty){take_status="LOAD TAKE / SAVE EDIT FIRST";dirty=1;return;}
    lt_edit *w=&take_work->edit;
    if(w->info.beats!=macros.meter_beats||w->info.unit!=macros.meter_unit){take_status="SET RECORDED METER IN HOME";dirty=1;return;}
    unsigned paused;if(sequence_record||pattern_loading||song_run||scene_mode||!sel_lock(&paused)){take_status="STOP SOUND FIRST";dirty=1;return;}
    mf_entry project,root;int rc=song_project(&project)||mf_find_dir(&vol,project.cluster,"PATTERNS",&root)!=1;
    if(!rc){w->root=root.cluster;rc=mf_open(&vol,&w->file,&w->entry);}
    buffering=0;resume_performance(paused);
    if(rc||render_gate!=1u||!player.sequence){take_status=rc?"MISSING TAKE PATTERN":"WAIT MIDI READY";dirty=1;return;}
    memset(w->resident,0,sizeof w->resident);memset(w->stage,0,sizeof w->stage);memset(w->cache,0,sizeof w->cache);w->resolve_state=w->resolve_next=w->play_valid=0;
    take_play_row=take_clock_started=take_queued=take_final=take_ready_mask=0;
    take_playing=1;scene_mode=w->info.mode==PR_SCENE;seq_page=TAKE_ARR_PAGE;song_routes();take_status="REPLAY | PLAY: STOP";dirty=1;
}
static int take_files_locked(void){
    mf_entry p,e;if(song_project(&p))return -1;
    int rc=mf_find_dir(&vol,p.cluster,"TAKES",&e);if(rc<0)return -1;
    if(mp_list_scan(&vol,&take_work->edit.files,rc?e.cluster:0,take_file_wav?5u:4u,0))return -1;
    take_files_ready=1;return 0;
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
    if(take_file_wav&&op!=3){take_status="WAV: PLAY ON COMPUTER / DELETE";return;}
    if((op==0||op==3)&&!sel){take_status="SELECT TAKE FILE";return;}
    if((op==1||op==2)&&!w->info.count){take_status="NO ARRANGEMENT";return;}
    if(!take_confirm){
        if(op==2){unsigned paused;if(!sel_lock(&paused)){take_status="STOP SOUND FIRST";return;}int rc=lt_next_name(&vol,w->parent,take_name);buffering=0;resume_performance(paused);if(rc){take_status="TAKE NAME ERROR";return;}take_char=0;take_confirm=1;take_status="EDIT NAME | OCT+ SAVE";}
        else{take_confirm=2;take_status=(op==0&&take_dirty)?"DISCARD EDIT? OCT+ AGAIN":"OCT+ AGAIN TO CONFIRM";}return;
    }
    unsigned paused;if(!sel_lock(&paused)){take_status="STOP SOUND FIRST";return;}
    int rc=-1;mf_entry saved,e;if(sel)e=*sel;take_confirm=0;
    if(op==0)rc=take_select_file(&e,w->files.parent);
    else if(!mf_write_begin(&vol,write_sector,sync_usb)){
        if(op==3)rc=mf_mut_remove(&vol,w->files.parent,&e,0);
        else if(op==1||op==2){
            if(op==1)memcpy(take_name,take_active_name,9);
            rc=lt_edit_copy(&vol,w->parent,take_name,&w->file,&w->info,w->selected_index,w->change,&w->selected,w->max_time,op==1,&saved);
        }
        if(mf_write_end(&vol))rc=-1;
        if(!rc){
            if(op==3){if(!take_file_wav&&e.cluster==w->entry.cluster){w->info.count=0;take_dirty=0;take_active_name[0]=0;}}
            else rc=take_select_file(&saved,w->parent);
            if(!rc)rc=take_files_locked();
            if(!rc&&op!=3)rc=mp_list_focus(&vol,&w->files,saved.cluster);
        }
    }
    take_status=rc?"TAKE FILE ACTION FAILED":"TAKE READY";buffering=0;if(!vol.write_failed)resume_performance(paused);else request_prepare();
}
static void take_knobs(const int32_t *k){
    if(take_active())return;
    dirty=1;
    if(seq_page==TAKE_FILE_PAGE){
        if(k[6]&&!take_confirm){take_file_wav=k[6]>0;take_files_ready=0;take_file_refresh();}
        if(k[1]){take_file_op=clamped(take_file_op,k[1],4);take_confirm=0;}
        if(take_confirm==1){if(k[2])take_char=clamped(take_char,k[2],7);if(k[3]){memcpy(pattern_name,take_name,9);pattern_char=take_char;pattern_name_edit(k[3]);memcpy(take_name,pattern_name,9);}}
        else if(k[0]&&take_work){unsigned paused;if(sel_lock(&paused)){if(!take_files_ready)take_files_locked();if(pattern_move_locked(&take_work->edit.files,k[0]))take_status="TAKE LIST FAILED";buffering=0;resume_performance(paused);}else take_status="STOP SOUND FIRST";take_confirm=0;}
        return;
    }
    if(k[6]){take_format=clamped(take_format,k[6],2);if(take_format!=LT_AUDIO&&take_source>PR_SCENE){take_source=PR_SONG;}take_confirm=0;}
    if(k[0]){take_source=clamped(take_source,k[0],take_format==LT_AUDIO?2:1);take_confirm=0;}
    if(k[2]){take_action=clamped(take_action,k[2],6);take_confirm=0;}
    if(!take_work||!take_work->edit.info.count)return;
    lt_edit *w=&take_work->edit;
    if(k[1]){if(take_dirty){take_status="SAVE OR CANCEL EDIT FIRST";}else{unsigned paused;if(sel_lock(&paused)){if(take_select_row(clamped(take_row,k[1],w->info.count-1u)))take_status="ROW READ FAILED";buffering=0;resume_performance(paused);}else take_status="STOP SOUND FIRST";}}
    if(k[4])take_track=clamped(take_track,k[4],w->info.mode==PR_SONG?0:5);
    if(k[3]&&w->selected_valid){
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
    if(!take_work||!take_work->edit.selected_valid)return;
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
    take_dirty=1;take_status="EDIT STAGED | SAVE IN TAKE FILE";
}
static void ui_take(void){
    char s[48];unsigned n;
    text_region(0,25,240,seq_page==TAKE_ARR_PAGE?"TAKE ARR 11/12":"TAKE FILE 12/12",BLUE,0,2,1);
    if(take_recording||take_finalize){
        lt_capture *c=&take_work->cap;n=0;s[0]=0;
        if(take_format!=LT_AUDIO){str_add(s,&n,"ROWS ");num_add(s,&n,c->rows+c->event_wr-c->event_rd+c->held_valid);}
        if(take_format!=LT_ARR){str_add(s,&n," S ");num_add(s,&n,c->pcm_wr/(44100u*4u));}
        text_region(0,70,240,s,GREEN,0,2,1);textline(130,"REC: FINISH",WHITE,2);return;
    }
    lt_edit *w=take_work?&take_work->edit:0;
    if(seq_page==TAKE_FILE_PAGE){
        const mf_entry *e=w?pattern_selected(&w->files):0;
        n=0;s[0]=0;if(e)name_add(s,&n,e->name,strlen(e->name)-4u);else str_add(s,&n,"NONE");pattern_cell(0,"K1 FILE",s);pattern_cell(1,"K2 ACTION",take_file_actions[take_file_op]);
        n=0;s[0]=0;num_add(s,&n,take_char+1u);pattern_cell(2,"K3 CHAR",take_confirm==1?s:"--");pattern_cell(3,"K4 NAME",take_confirm==1?take_name:take_active_name);
        textline(174,take_dirty?"UNSAVED EDIT":take_file_wav?"STEREO WAV / PC PLAYBACK":"MPR ARRANGEMENTS",take_dirty?GREEN:WHITE,1);
        textline(198,"ALGO: MPR / WAV",BLUE,1);textline(215,"OCT+: APPLY | OCT-: CANCEL",BLUE,1);return;
    }
    if(take_playing){n=0;s[0]=0;str_add(s,&n,"REPLAY ROW ");num_add(s,&n,take_play_row+1u);str_add(s,&n," / ");num_add(s,&n,w->info.count);text_region(0,70,240,s,GREEN,0,2,1);textline(130,"PLAY: STOP",WHITE,2);return;}
    pattern_cell(0,"K1 ARM SOURCE",take_source==PR_SONG?"SONG":take_source==PR_SCENE?"SCENE":"MANUAL");
    n=0;s[0]=0;num_add(s,&n,w&&w->info.count?take_row+1u:0);str_add(s,&n," / ");num_add(s,&n,w?w->info.count:0);pattern_cell(1,"K2 ROW",s);
    pattern_cell(2,"K3 ACTION",take_actions[take_action]);
    n=0;s[0]=0;uint32_t at=w&&w->selected_valid?(take_action==2?(w->change==LT_EDIT_END?w->max_time:w->info.end):w->selected.at):0;num_add(s,&n,at/SQ_PHASES);str_add(s,&n,"+");num_add(s,&n,at%SQ_PHASES);pattern_cell(3,take_action==2?"K4 END":"K4 TIME",s);
    if(w&&w->selected_valid){
        unsigned t=w->info.mode==PR_SONG?0:take_track;lt_cmd *cmd=&w->selected.cmd[t];
        n=0;s[0]=0;str_add(s,&n,w->info.mode==PR_SONG?"SONG ":"T");if(w->info.mode==PR_SCENE){num_add(s,&n,t+1);str_add(s,&n," ");}
        if((cmd->op&~LT_ONCE)==PR_PLAY){str_add(s,&n,cmd->bank);str_add(s,&n,"/");str_add(s,&n,cmd->name);if(cmd->op&LT_ONCE)str_add(s,&n," 1X");}else str_add(s,&n,cmd->op==PR_STOP?"STOP":"KEEP");
        textline(139,s,GREEN,1);
        n=0;s[0]=0;str_add(s,&n,"END ");num_add(s,&n,w->info.end/SQ_PHASES);str_add(s,&n," | BPM ");num_add(s,&n,w->info.bpm);textline(153,s,WHITE,1);
    }
    n=0;s[0]=0;str_add(s,&n,"ALGO: ");str_add(s,&n,take_formats[take_format]);str_add(s,&n," | ");str_add(s,&n,take_dirty?"SAVE EDIT":"AUTO SAVE");textline(178,s,GREEN,1);
    textline(201,"PRESET: TRACK | OCT+: ACTION",BLUE,1);textline(215,"PLAY: REPLAY | SELECT: PAGE",BLUE,1);
}
