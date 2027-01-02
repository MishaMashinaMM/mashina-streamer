static const char *const song_file_actions[]={"LOAD","NEW","SAVE","SAVE AS","DELETE","REFRESH","DUP SONG","DUP+PATS"};
static const char *const song_quant_names[]={"NOW","BEAT","1 BAR","2 BARS","4 BARS"};
static const char *const live_actions[]={"LAUNCH","STOP","TOGGLE","STOP TRACK","STOP ALL"};
static unsigned live_rows(void){return matrix.rows<SM_LIVE_ROWS?matrix.rows:SM_LIVE_ROWS;}
static uint8_t *matrix_index(void){return matrix_data+sizeof matrix_data-matrix.refs*SM_INDEX_REF_SIZE;}
static int matrix_lookup(unsigned row,unsigned t,sm_ref *name,sg_ref *ref,unsigned *lane){
    unsigned id;
    if(sm_db_cell_id(&matrix,row,t,&id,lane)!=1||sm_db_ref(&matrix,id,name)||
       sm_db_index_ref(&matrix,matrix_index(),matrix.refs*SM_INDEX_REF_SIZE,id,ref)!=1)return -1;
    return 0;
}
/* Missing dependencies beyond LIVE's 16 rows must not disable an otherwise
 * usable LIVE setup. Check just the rows the requested transport will use. */
static int matrix_check_rows(unsigned first,unsigned end){
    for(unsigned row=first;row<end;row++){
        sm_row r;if(sm_db_row(&matrix,row,&r))return -1;
        for(unsigned t=0;t<6;t++){
            unsigned lane;if(!sm_source(&r,t,&lane))continue;
            sm_ref name;sg_ref ref;if(matrix_lookup(row,t,&name,&ref,&lane))return -1;
        }
        fm1_wdt_feed();
    }return 0;
}
static void song_routes(void){
    unsigned local=screen==SEQ&&seq_page==8&&(scene_mode||(scene_assign&&scene_assign!=4));
    sequence_step_route=0;tools_flush_step();step_history_session=0;
    if(local!=song_local_route)song_trigger_rd=song_trigger_wr;
    scene_trigger_route=local;song_local_route=local;live_note_mode=local;song_midi_route=0;
    if(screen!=SEQ||seq_page!=8)scene_assign=0;
}
static void song_interrupt(void){
    song_motion_reset();if(song_run==1&&song_auto_mode==1)song_auto_mode=0;
    song_run=song_queued=0;song_current=song_pending=SG_ROWS;song_cancel_requested=0;linear_stage.valid=0;
    song_trigger_rd=song_trigger_wr;song_led_bright=song_led_pending=live_note_dim=0;
}
static void scene_interrupt(void){
    if(pattern_load_kind==3||pattern_load_kind==6)pattern_loading=0;
    for(unsigned p=0;p<2;p++)if(sequence_bank.used[SQ_SCENE_FIRST+p])for(unsigned t=0;t<6;t++)mp_lane_clear(&sequence_bank,SQ_SCENE_FIRST+p,t);
    scene_mode=scene_want_mask=scene_ready_mask=scene_queued=scene_assign=scene_once_mask=0;
    memset(scene_resident,255,sizeof scene_resident);linear_stage.valid=0;
    song_local_route=scene_trigger_route=live_note_mode=0;song_trigger_rd=song_trigger_wr;song_led_bright=song_led_pending=live_note_dim=0;
}
static void scene_reset(void){scene_interrupt();scene_indexed=0;live_target=live_action=live_row=live_bank=0;scene_status="LIVE READY";}
static void song_reset(void){
    memset(&song_motion,0,sizeof song_motion);memset(&song_motion_undo,0,sizeof song_motion_undo);song_auto_mode=0;
    sm_db_init(&matrix,matrix_data,sizeof matrix_data);matrix.index_reserve=SM_INDEX_REF_SIZE;
    memset(&song_files,0,sizeof song_files);song_row=song_col=song_file_op=song_confirm=song_char=song_dirty=song_indexed=song_files_ready=0;
    candidate_valid=editor_return=0;song_active_name[0]=song_name[0]=0;song_interrupt();song_routes();song_status="OCT+ ADD ROW";
}
static void song_stop(void){
    uint32_t ie=fm1_icfg();fm1_irq_off();pv_seq_stop(&player);song_interrupt();pattern_loading=0;
    fm1_icfg_set(ie);fm1_irq_on();scene_interrupt();song_routes();song_status="SONG STOPPED";scene_status="LIVE DISARMED";dirty=1;
}
static void scene_stop(void){song_stop();}
static int song_project(mf_entry *project){
    return mounted&&project_name[0]&&mf_find_dir(&vol,catalog.category[ST_PROJECTS],project_name,project)==1?0:-1;
}
static void song_prepare(void){
    if(song_indexed)return;
    if(!mounted||!project_name[0]){song_status=scene_status="SAVE PROJECT FIRST";dirty=1;return;}
    unsigned paused;if(!sel_lock(&paused)){song_status=scene_status="STOP SOUND TO INDEX SONG";dirty=1;return;}
    mf_entry p,root;int rc=song_project(&p)?-1:mf_find_dir(&vol,p.cluster,"PATTERNS",&root);
    if(rc>=0)rc=sm_db_resolve(&vol,rc?root.cluster:0,&matrix,matrix_index(),matrix.refs*SM_INDEX_REF_SIZE);
    song_indexed=scene_indexed=rc>=0;
    song_status=scene_status=rc<0?"SONG INDEX FAILED":rc?"MISSING PATTERN // FIX SONG":"SONG READY";
    buffering=0;resume_performance(paused);dirty=1;
}
static void scene_prepare(void){song_prepare();scene_indexed=song_indexed;}
static void song_changed(const char *message){song_indexed=scene_indexed=0;song_dirty=1;song_status=message;dirty=1;}
static int matrix_workspace(void){
    if(take_work&&take_dirty){song_status="SAVE TAKE FIRST";return 0;}
    if(take_work)take_release();
    tools_release();
    return 1;
}
static int matrix_edit(unsigned op,unsigned row,unsigned to,const sm_row *r){
    if(!matrix_workspace())return -1;
    int rc=sm_db_edit(&matrix,(uint8_t *)(void *)_chop_start,(unsigned)((uintptr_t)_chop_end-(uintptr_t)_chop_start),op,row,to,r);
    if(rc){song_status=rc==SM_FULL?"SONG MEMORY FULL":"SONG EDIT FAILED";dirty=1;return rc;}
    if(live_row>=live_rows())live_row=live_rows()?live_rows()-1u:0;
    song_changed("SONG UPDATED");return 0;
}
static void matrix_focus(void){
    candidate_valid=candidate_steps=0;sm_row r;unsigned t=song_col;
    if(!sm_db_row(&matrix,song_row,&r)){
        const sm_ref *p=sm_is_multi(&r)?&r.cell[0]:&r.cell[t];
        if(p->mask){candidate=*p;candidate_valid=1;}
    }
}
static void song_arr_browse(int bank_delta,int file_delta){
    unsigned paused;if(!sel_lock(&paused)){song_status="STOP SOUND FIRST";dirty=1;return;}
    int rc=pattern_browse_locked(0,0);
    if(!rc&&candidate_valid==1)(void)pattern_focus_ref_locked(candidate.bank,candidate.name);
    if(!rc&&file_delta<0&&!bank_delta&&pattern_files.first+pattern_files.selected==0){
        candidate_valid=2;song_status="EMPTY // SEQ ASSIGN";
    }else{
        if(!rc&&(bank_delta||!(candidate_valid!=1&&file_delta>0)))rc=pattern_browse_locked(bank_delta,file_delta);
        const mf_entry *b=pattern_selected(&pattern_banks),*e=pattern_selected(&pattern_files);
        char base[9]={0};mp_view view;if(!rc&&b&&e&&pattern_view_locked(e,&view)>=0){
            memcpy(base,e->name,strlen(e->name)-4);
            char check[13];if(view.mask&&!mp_name(b->name,check)&&!mp_name(base,check)){
                memset(&candidate,0,sizeof candidate);memcpy(candidate.bank,b->name,strlen(b->name));memcpy(candidate.name,base,strlen(base));candidate.mask=view.mask;
                candidate_valid=1;candidate_steps=1;for(unsigned t=0;t<6;t++)if((candidate.mask&(1u<<t))&&pattern_wire[4+t]>candidate_steps)candidate_steps=pattern_wire[4+t];song_status="PLAY AUDITION // SEQ ASSIGN";
                sm_row r;if((candidate.mask&(candidate.mask-1u))&&!sm_db_row(&matrix,song_row,&r)&&!sm_is_multi(&r)){for(unsigned t=0;t<6;t++)if(r.cell[t].mask){song_status="SEQ REPLACES ENTIRE ROW";break;}}
            }else{candidate_valid=0;song_status="NO ACTIVE PATTERN LANES";}
        }else{candidate_valid=0;song_status="NO VALID PATTERN IN BANK";}
    }
    buffering=0;resume_performance(paused);dirty=1;
}
static void matrix_assign(void){
    if(song_run||scene_mode||sequence_busy()||pattern_loading||!candidate_valid)return;
    if(!matrix.rows){if(matrix_edit(SM_DB_INSERT,0,0,0))return;song_row=0;}
    sm_row r;if(sm_db_row(&matrix,song_row,&r))return;
    unsigned occupied=0;for(unsigned t=0;t<6;t++)occupied|=r.cell[t].mask;
    if(!occupied&&candidate_valid==1&&candidate_steps&&r.steps==16)r.steps=(uint8_t)candidate_steps;
    if(sm_assign(&r,song_col+1,candidate_valid==1?&candidate:0,1))return;
    if(!matrix_edit(SM_DB_SET,song_row,0,&r))song_status="PATTERN ASSIGNED";
}
static int matrix_read_ref(const sm_ref *r,mf_entry *e,uint32_t *parent){
    mf_entry b;
    if(pattern_focus_ref_locked(r->bank,r->name)||!(pattern_selected(&pattern_banks))||!pattern_selected(&pattern_files))return -1;
    b=*pattern_selected(&pattern_banks);*e=*pattern_selected(&pattern_files);*parent=b.cluster;return 0;
}
static int matrix_cached_wire(uint32_t parent,const mf_entry *e){
    for(unsigned p=0;p<SQ_PATTERNS;p++)if(pattern_equal(&pattern_cache[p],parent,e))return mp_encode(&sequence_bank,p,pattern_wire,MP_WIRE_MAX);
    return 0;
}
static void matrix_open_editor(void){
    if(!candidate_valid||candidate_valid==2||song_run||scene_mode||sequence_busy())return;
    unsigned paused;if(!sel_lock(&paused))return;
    mf_entry e;uint32_t parent;int rc=matrix_read_ref(&candidate,&e,&parent);
    buffering=0;resume_performance(paused);
    if(rc){song_status="PATTERN MISSING";return;}
    int p=pattern_fetch(parent,&e,0);
    if(p==-2){song_status=sequence_status;dirty=1;return;}
    editor_return=1;seq_page=2;
    if(p>=0)pattern_select_slot((unsigned)p);
    if(!(candidate.mask&(candidate.mask-1u))){
        unsigned lane=0;while(!(candidate.mask&(1u<<lane)))lane++;active_slot=lane;
    }
    sequence_focus();song_routes();dirty=1;
}
static int matrix_evict(unsigned n);
static void matrix_audition(void){
    if(candidate_valid!=1||song_run||scene_mode||sequence_busy()||pattern_loading||render_gate!=1u||!player.sequence)return;
    unsigned paused;if(!sel_lock(&paused))return;
    mf_entry e;uint32_t parent;mf_file f;int rc=matrix_read_ref(&candidate,&e,&parent);
    int n=rc?0:matrix_cached_wire(parent,&e);
    if(!rc&&!n){if(e.size>MP_WIRE_MAX||mf_open(&vol,&f,&e)||mf_read_at(&f,0,pattern_wire,e.size))rc=-1;else n=(int)e.size;}
    if(!rc&&n>0){
        unsigned steps=1;for(unsigned t=0;t<6;t++)if((candidate.mask&(1u<<t))&&pattern_wire[4+t]>steps)steps=pattern_wire[4+t];
        sm_row r;sm_row_init(&r,steps);sm_assign(&r,song_col+1,&candidate,1);
        unsigned t=sm_is_multi(&r)?0:song_col;
        if(sm_is_multi(&r))while(!(candidate.mask&(1u<<t)))t++;
        rc=sm_stage_begin(&linear_stage,&sequence_bank,&sequence_transport,&r,0);
        if(!rc){mp_view v;int events=mp_inspect(pattern_wire,(unsigned)n,&v);if(events<0||matrix_evict((unsigned)events))rc=-1;else rc=sm_stage_feed_view(&linear_stage,&sequence_bank,&sequence_transport,&r,t,&v);}
        if(rc)sm_stage_discard(&linear_stage,&sequence_bank,&sequence_transport);
        buffering=0;resume_performance(paused);
        if(!rc){
            uint32_t ie=fm1_icfg();fm1_irq_off();
            rc=sm_stage_queue(&linear_stage,&sequence_transport,&r,0,0);
            if(!rc)song_run=3;
            fm1_icfg_set(ie);fm1_irq_on();if(rc)sm_stage_discard(&linear_stage,&sequence_bank,&sequence_transport);
        }
    }else{buffering=0;resume_performance(paused);rc=-1;}
    song_status=rc?"AUDITION FAILED":"AUDITION // PLAY STOP";dirty=1;
}
static void song_load_failed(void){
    if(pattern_load_kind==TAKE_LOAD_SONG||pattern_load_kind==TAKE_LOAD_SCENE){take_load_failed();return;}
    if(pattern_load_kind==3){scene_load_failed();return;}
    if(pattern_load_kind==6){
        sm_stage_discard(&linear_stage,&sequence_bank,&sequence_transport);song_pending=SG_ROWS;song_queued=0;song_status="ROW NOT READY // CHAIN STOPS";dirty=1;
    }
}
static int matrix_evict(unsigned n){
    while(n>SQ_POOL_EVENTS-sequence_bank.count){
        int victim=-1;for(unsigned i=0;i<SQ_PATTERNS;i++)if(!pattern_protected(i)&&sequence_bank.used[i]&&(victim<0||pattern_cache[i].age<pattern_cache[victim].age))victim=(int)i;
        if(victim<0){
            unsigned evicted=0;
            if(scene_mode)for(unsigned a=0;a<2&&!evicted;a++)for(unsigned t=0;t<6;t++)
                if(scene_resident[a][t]!=255&&(!(sequence_transport.scene_active&(1u<<t))||sequence_transport.scene_slot[t]!=a)&&(!(scene_ready_mask&(1u<<t))||scene_stage[t]!=a)){
                    mp_lane_clear(&sequence_bank,SQ_SCENE_FIRST+a,t);scene_resident[a][t]=255;evicted=1;break;
                }
            if(!evicted)return -1;
            continue;
        }
        mp_clear(&sequence_bank,(unsigned)victim);memset(&pattern_cache[victim],0,sizeof pattern_cache[0]);
    }return 0;
}
static void song_loaded(unsigned slot,unsigned kind){(void)slot;(void)kind;}
static void matrix_linear_loaded(unsigned len){
    sm_row r;unsigned lane;
    if(sm_db_row(&matrix,song_pending,&r)||!sm_source(&r,linear_track,&lane)){song_load_failed();return;}
    mp_view v;int n=mp_inspect(pattern_wire,len,&v);
    if(n<0){song_load_failed();return;}
    unsigned targets=sm_stage_source_targets(&linear_stage,&r,linear_track),needed=0;
    for(unsigned t=0;t<6;t++)if(targets&(1u<<t)){
        sm_source(&r,t,&lane);needed+=v.count[lane];
    }
    if(matrix_evict(needed)||sm_stage_feed_view(&linear_stage,&sequence_bank,&sequence_transport,&r,linear_track,&v))song_load_failed();
}
static void matrix_linear_request(unsigned row){
    sm_row r;if(sm_db_row(&matrix,row,&r))return;
    unsigned slot=sequence_transport.running?1u-(sequence_transport.pattern-SQ_SCENE_FIRST):0;
    if(sm_stage_begin(&linear_stage,&sequence_bank,&sequence_transport,&r,slot)){song_status="ROW CACHE BUSY";song_pending=SG_ROWS;return;}
    song_pending=row;song_queued=0;song_status="PREPARING ROW";dirty=1;
}
static void matrix_linear_service(void){
    if(song_run!=1||song_pending>=matrix.rows||song_queued||pattern_loading||render_gate!=1u)return;
    sm_row r;if(sm_db_row(&matrix,song_pending,&r))return;
    if(linear_stage.ready!=linear_stage.wanted){
        for(unsigned t=0;t<6;t++)if((linear_stage.wanted&~linear_stage.ready)&(1u<<t)){
            sm_ref name;sg_ref ref;unsigned lane;mf_entry e;
            pattern_load_kind=6;linear_track=t;
            if(matrix_lookup(song_pending,t,&name,&ref,&lane)){song_load_failed();return;}
            e=(mf_entry){.cluster=ref.cluster,.size=ref.size};mp_name(name.name,e.name);
            int n=matrix_cached_wire(ref.parent,&e);if(n){if(n<0)song_load_failed();else matrix_linear_loaded((unsigned)n);return;}
            if(mf_open(&vol,&pattern_reader,&e)){song_load_failed();return;}
            pattern_offset=0;pattern_loading=1;return;
        }
    }
    unsigned chain=song_current<matrix.rows;
    uint32_t ie=fm1_icfg();fm1_irq_off();
    int rc=sm_stage_queue(&linear_stage,&sequence_transport,&r,chain?0:musical_bar(),chain);
    if(!rc){song_queued=1;song_seen_launch=sequence_transport.launch_serial;}
    fm1_icfg_set(ie);fm1_irq_on();
    if(rc){pattern_load_kind=6;song_load_failed();}else song_status="ROW QUEUED";
}
static void song_begin(unsigned mode,unsigned row){
    if(mode!=1||row>=matrix.rows||take_active()||sequence_record||auto_mode==1){song_status="NO SONG / STOP REC FIRST";return;}
    if(!song_indexed){song_prepare();if(!song_indexed)return;}
    if(matrix_check_rows(row,matrix.rows)){song_status="MISSING PATTERN // FIX SONG";dirty=1;return;}
    if(render_gate!=1u||!player.sequence){song_status="WAIT MIDI READY";return;}
    if(scene_mode||sequence_busy())song_stop();
    if(song_auto_mode==1)sg_motion_clear(&song_motion_undo,&sequence_bank,0,SG_AUTO_KEYS,UINT32_MAX);
    song_motion_reset();song_run=1;song_current=SG_ROWS;song_pending=SG_ROWS;song_queued=0;song_seen_launch=sequence_transport.launch_serial;
    matrix_linear_request(row);song_routes();dirty=1;
}
static void scene_sync(void){if(scene_queued&&!sequence_transport.armed){scene_want_mask=scene_ready_mask=scene_queued=0;scene_status="LIVE PLAYING";dirty=1;}}
static void scene_load_failed(void){scene_want_mask=scene_ready_mask=scene_queued=0;pattern_loading=0;scene_status="CLIP LOAD FAILED / CACHE FULL";dirty=1;}
static void matrix_live_plan(const sm_binding *b){
    if(!scene_mode||take_playing||!song_indexed)return;
    uint32_t ie=fm1_icfg();fm1_irq_off();scene_sync();
    sm_active active;sm_active_from_transport(&active,&sequence_transport);
    sm_plan p;
    if(sm_db_plan(&matrix,&active,b->row,b->target,b->action,&p)){fm1_icfg_set(ie);fm1_irq_on();return;}
    /* A stop for a queued, not-yet-playing source cancels its pending launch
       without silencing an unrelated active source. */
    unsigned cancel=0;
    if(b->action==SM_STOP||b->action==SM_TOGGLE){
        unsigned scope=b->target?1u<<(b->target-1u):SM_ALL_TRACKS;
        sm_row target_row;if(!sm_db_row(&matrix,b->row,&target_row)&&sm_is_multi(&target_row))scope=SM_ALL_TRACKS;
        for(unsigned t=0;t<6;t++)if((scope&(1u<<t))&&(scene_want_mask&(1u<<t))&&scene_wanted[t]==b->row+SL_PLAY){
            cancel|=1u<<t;if(!(p.stop&(1u<<t)))p.launch&=(uint8_t)~(1u<<t);
        }
        if(cancel&&b->action==SM_TOGGLE){
            unsigned owned=0;for(unsigned t=0;t<6;t++)if((scope&(1u<<t))&&active.origin[t]==b->row)owned|=1u<<t;
            p.launch=0;p.stop=(uint8_t)owned;
        }
    }else if(b->action==SM_STOP_ALL)cancel=SM_ALL_TRACKS;
    else if(b->action==SM_STOP_TRACK)cancel=1u<<(b->target-1u);
    unsigned mask=p.launch|p.stop;
    if(!mask&&!cancel){fm1_icfg_set(ie);fm1_irq_on();return;}
    if(scene_queued){sq_cancel_queue(&sequence_transport);take_pending_valid=0;scene_queued=0;}
    scene_want_mask&=~cancel;scene_ready_mask&=~cancel;
    for(unsigned t=0;t<6;t++)if(mask&(1u<<t)){
        unsigned bit=1u<<t;scene_wanted[t]=(uint8_t)((p.launch&bit)?p.row+SL_PLAY:SL_STOP);
        scene_ready_mask&=~bit;if(p.stop&bit)scene_ready_mask|=bit;
    }
    scene_want_mask|=mask;scene_once_mask=(scene_once_mask&~mask)|(p.once&p.launch);
    fm1_icfg_set(ie);fm1_irq_on();
    if(pattern_loading&&pattern_load_kind==3)pattern_loading=0;
    scene_status="PREPARING LIVE";dirty=1;
}
static void matrix_learn(const sm_binding *key){
    sm_binding b=*key;b.target=(uint8_t)live_target;b.row=(uint8_t)live_row;b.action=(uint8_t)live_action;
    if(b.action>=SM_STOP_TRACK){b.row=0;if(b.action==SM_STOP_ALL)b.target=0;}
    int rc=sm_db_learn(&matrix,&b,0);
    if(rc==SM_CONFLICT){learn_pending=b;scene_assign=2;scene_status="TRIGGER USED // SEQ REPLACE";}
    else if(rc){scene_assign=0;scene_status="INVALID TARGET / MEMORY FULL";}
    else{scene_assign=0;song_dirty=1;scene_status="TRIGGER ASSIGNED";}
    song_routes();dirty=1;
}
static unsigned matrix_cc(unsigned ch,unsigned cc,unsigned v){
    if((scene_assign==1||scene_assign==3)&&screen==SEQ&&seq_page==8&&!scene_mode){
        if(!v&&scene_assign!=3)return 1;
        sm_binding b={.kind=SM_CC,.a=(uint8_t)ch,.b=(uint8_t)cc,.c=(uint8_t)v};matrix_learn(&b);return 1;
    }
    if(scene_mode&&!take_playing){sm_binding b;if(sm_db_lookup(&matrix,SM_CC,ch,cc,v,&b)==1){matrix_live_plan(&b);return 1;}}
    return 0;
}
static void scene_handle_key(unsigned physical){
    unsigned black,k;if(sg_key(physical,&black,&k))return;
    if(black){live_bank=k;dirty=1;return;}
    if((scene_assign==1||scene_assign==3)&&!scene_mode){sm_binding b={.kind=SM_LOCAL,.a=(uint8_t)live_bank,.b=(uint8_t)k};matrix_learn(&b);}
    else if(scene_mode){sm_binding b;if(sm_db_lookup(&matrix,SM_LOCAL,live_bank,k,0,&b)==1)matrix_live_plan(&b);}
}
static void scene_led_update(void){
    static unsigned bank=UINT32_MAX,was_assign,was_active,was_want,was_serial,was_bindings;
    static uint8_t wanted[6];
    if(!song_local_route){bank=UINT32_MAX;return;}
    unsigned active=sequence_transport.scene_active,serial=sequence_transport.launch_serial;
    if(bank==live_bank&&was_assign==scene_assign&&was_active==active&&was_want==scene_want_mask&&
       was_serial==serial&&was_bindings==matrix.bindings&&!memcmp(wanted,scene_wanted,6))return;
    bank=live_bank;was_assign=scene_assign;was_active=active;was_want=scene_want_mask;
    was_serial=serial;was_bindings=matrix.bindings;memcpy(wanted,scene_wanted,6);
    uint32_t bright=1u<<sg_physical(1,live_bank),dim=0,pending=0;
    for(unsigned i=0;i<matrix.bindings;i++){
        sm_binding b;if(sm_db_binding(&matrix,i,&b)||b.kind!=SM_LOCAL||b.a!=live_bank||
           (b.action<=SM_TOGGLE&&(b.row>=live_rows())))continue;
        unsigned bit=1u<<sg_physical(0,b.b);dim|=bit;
        if(b.action<=SM_TOGGLE)for(unsigned t=0;t<6;t++)if(!b.target||b.target==t+1){
            if((active&(1u<<t))&&sequence_transport.scene_key[t]==b.row)bright|=bit;
            if((scene_want_mask&(1u<<t))&&scene_wanted[t]==b.row+SL_PLAY)pending|=bit;
        }
    }
    for(unsigned k=0;k<SG_BANKS;k++)dim|=1u<<sg_physical(1,k);
    song_led_bright=bright;song_led_pending=pending;live_note_dim=dim;
}
static void scene_loaded(void){
    unsigned first=scene_load_track,row=scene_wanted[first]-SL_PLAY,lane;
    sm_ref source;sg_ref key;mp_view v;
    if(matrix_lookup(row,first,&source,&key,&lane)||
       mp_inspect(pattern_wire,pattern_reader.entry.size,&v)<0||v.mask!=source.mask){scene_load_failed();return;}
    /* One immutable file view can stage every pending lane using this
       source, including a multitrack launch. Nothing is queued until all
       requested destinations are ready. Other source files remain pending. */
    for(unsigned t=0;t<6;t++)if((scene_want_mask&~scene_ready_mask)&(1u<<t)){
        unsigned r=scene_wanted[t]-SL_PLAY;sm_ref name;sg_ref ref;
        if(matrix_lookup(r,t,&name,&ref,&lane)){scene_load_failed();return;}
        if(ref.parent!=key.parent||ref.cluster!=key.cluster||ref.size!=key.size||
           strcmp(name.bank,source.bank)||strcmp(name.name,source.name))continue;
        if(v.mask!=name.mask){scene_load_failed();return;}
        unsigned playing_lane=sequence_transport.scene_active&(1u<<t);
        unsigned slot=playing_lane?1u-sequence_transport.scene_slot[t]:0,p=SQ_SCENE_FIRST+slot;
        scene_stage[t]=(uint8_t)slot;
        if(scene_resident[slot][t]!=r){
            mp_lane_clear(&sequence_bank,p,t);scene_resident[slot][t]=255;
            if(matrix_evict(v.count[lane])||mp_lane_decode_view(&sequence_bank,p,t,&v,lane)){scene_load_failed();return;}
            scene_resident[slot][t]=(uint8_t)r;
        }
        scene_ready_mask|=1u<<t;
    }
    dirty=1;
}
static void scene_service(void){
    if(!scene_mode||take_playing)return;
    static unsigned last_active;unsigned active=sequence_transport.scene_active;if(active!=last_active){last_active=active;dirty=1;}
    scene_sync();if(scene_queued||!scene_want_mask||pattern_loading||render_gate!=1u)return;
    for(unsigned t=0;t<6;t++)if((scene_want_mask&~scene_ready_mask)&(1u<<t)){
        unsigned row=scene_wanted[t]-SL_PLAY,playing_lane=sequence_transport.scene_active&(1u<<t),slot=playing_lane?1u-sequence_transport.scene_slot[t]:0;
        scene_stage[t]=(uint8_t)slot;
        if(scene_resident[slot][t]==row){scene_ready_mask|=1u<<t;continue;}
        sm_ref name;sg_ref ref;unsigned lane;mf_entry e;
        if(matrix_lookup(row,t,&name,&ref,&lane)){scene_load_failed();return;}
        e=(mf_entry){.cluster=ref.cluster,.size=ref.size};mp_name(name.name,e.name);
        int n=matrix_cached_wire(ref.parent,&e);
        if(n){
            if(n<0){scene_load_failed();return;}
            pattern_reader.entry=e;pattern_reader.entry.size=(unsigned)n;scene_load_track=t;scene_loaded();return;
        }
        if(mf_open(&vol,&pattern_reader,&e)){scene_load_failed();return;}
        pattern_offset=0;pattern_loading=1;pattern_load_kind=3;scene_load_track=t;return;
    }
    uint8_t keys[6];for(unsigned t=0;t<6;t++)keys[t]=scene_wanted[t]>=SL_PLAY?scene_wanted[t]-SL_PLAY:SQ_SCENE_STOP;
    if(take_arranging()&&take_scene_pending()){scene_load_failed();scene_status="TAKE CAPACITY / SAVE PATTERNS";return;}
    uint32_t ie=fm1_icfg();fm1_irq_off();
    int rc=sq_scene_request(&sequence_transport,scene_want_mask,scene_stage,keys,scene_once_mask,sg_division_meter(matrix.quant,macros.meter_beats,macros.meter_unit));
    if(!rc){scene_queued=1;if(take_arranging())take_pending_valid=1;}
    fm1_icfg_set(ie);fm1_irq_on();if(rc)scene_load_failed();else{scene_status="LIVE QUEUED";dirty=1;}
}
static void song_service(void){
    if(take_playing){if(song_cancel_requested){song_cancel_requested=0;take_load_failed();}song_trigger_rd=song_trigger_wr;return;}
    if(song_cancel_requested){song_cancel_requested=0;if(take_recording)take_cancel("TAKE INTERRUPTED");song_stop();return;}
    if(song_run==1&&song_queued&&song_seen_launch!=sequence_transport.launch_serial){
        song_seen_launch=sequence_transport.launch_serial;song_current=song_pending;song_pending=SG_ROWS;song_queued=0;
        song_status="SONG PLAYING";dirty=1;
        if(song_current+1u<matrix.rows)matrix_linear_request(song_current+1u);
    }
    if(song_run&&!sequence_busy()&&!pattern_loading&&!linear_stage.valid&&song_pending==SG_ROWS){
        unsigned ended=song_current,mode=song_run;song_stop();song_status=mode==3?"AUDITION COMPLETE":ended+1u<matrix.rows?"CHAIN STOPPED // ROW NOT READY":"SONG COMPLETE";
    }
    if(song_run==1&&song_current<matrix.rows&&!sequence_busy()&&!song_queued){
        song_stop();song_status="CHAIN STOPPED // ROW NOT READY";
    }
    matrix_linear_service();
    uint32_t w=song_trigger_wr,r=song_trigger_rd;
    while(r!=w){unsigned key=song_trigger_queue[r&15u];r++;song_trigger_rd=r;if(song_local_route)scene_handle_key(key);if(song_trigger_rd!=r)break;}
    scene_led_update();
}
static int song_files_locked(void){
    mf_entry p,e;if(song_project(&p))return -1;
    int rc=mf_find_dir(&vol,p.cluster,"SONGS",&e);if(rc<0)return -1;
    if(mp_list_scan(&vol,&song_files,rc?e.cluster:0,2,0))return -1;
    song_files_ready=1;return 0;
}
static void song_file_refresh(void){
    unsigned paused;if(!project_name[0]){song_status="SAVE PROJECT FIRST";dirty=1;return;}
    if(!sel_lock(&paused)){song_status="STOP SOUND FIRST";dirty=1;return;}
    song_status=song_files_locked()?"SONG LIST FAILED":"SONG FILES READY";buffering=0;resume_performance(paused);dirty=1;
}
static void song_name_edit(int delta){memcpy(pattern_name,song_name,9);pattern_char=song_char;pattern_name_edit(delta);memcpy(song_name,pattern_name,9);}
static void song_dup_yield(void *ctx){(void)ctx;fm1_wdt_feed();}
static void song_file_action(unsigned b){
    dirty=1;if(b&PREV){song_confirm=0;song_status="CANCELLED";return;}
    if(!mounted||!project_name[0]){song_status="SAVE PROJECT FIRST";return;}
    if(!song_files_ready||song_file_op==SG_FILE_REFRESH){song_file_refresh();return;}
    if(!sel_quiet()||song_run||scene_mode){song_status="STOP SOUND FIRST";return;}
    const mf_entry *e=pattern_selected(&song_files);unsigned op=song_file_op,dup=op==SG_FILE_DUP||op==SG_FILE_DUP_PATTERNS;
    if((op==SG_FILE_LOAD||op==SG_FILE_DELETE)&&!e){song_status="SELECT SONG FILE";return;}
    if(!song_confirm){
        song_char=0;memset(song_name,0,9);
        if(dup||op==SG_FILE_SAVE_AS||(op==SG_FILE_SAVE&&!song_active_name[0])){
            if(mp_generic(song_files.highest,song_name))memcpy(song_name,"SONG",5);else memcpy(song_name,"SON",3);
            song_confirm=1;song_status="EDIT NAME // OCT+ SAVE";
        }else{song_confirm=2;song_status=song_dirty&&(op==SG_FILE_LOAD||op==SG_FILE_NEW)?"DISCARD EDITS? OCT+ AGAIN":"OCT+ AGAIN TO CONFIRM";}
        return;
    }
    if(!matrix_workspace())return;
    unsigned paused;if(!sel_lock(&paused)){song_status="STOP SOUND FIRST";return;}
    sg_motion_clear(&song_motion_undo,&sequence_bank,0,SG_AUTO_KEYS,UINT32_MAX);
    uint8_t *scratch=(uint8_t *)(void *)_chop_start;unsigned cap=(unsigned)((uintptr_t)_chop_end-(uintptr_t)_chop_start);
    int rc=-1;mf_entry p,root,saved;sm_db stage={0};song_confirm=0;
    if(op==SG_FILE_NEW){sg_motion_clear(&song_motion,&sequence_bank,0,SG_AUTO_KEYS,UINT32_MAX);sm_db_init(&matrix,matrix_data,sizeof matrix_data);matrix.index_reserve=SM_INDEX_REF_SIZE;song_active_name[0]=0;rc=0;}
    else if(op==SG_FILE_LOAD){mf_file f;if(e->size<=cap&&!mf_open(&vol,&f,e)&&!mf_read_at(&f,0,scratch,e->size)&&!sm_doc_decode(&matrix,&song_motion,&sequence_bank,scratch,e->size)){
        memset(song_active_name,0,9);memcpy(song_active_name,e->name,strlen(e->name)-4);rc=0;
    }}
    else if(!song_project(&p)&&!mf_write_begin(&vol,write_sector,sync_usb)){
        if(op==SG_FILE_DELETE)rc=mf_mut_remove(&vol,song_files.parent,e,0);
        else if(!mf_mkdir(&vol,p.cluster,"SONGS",&root)){
            if(dup){
                unsigned split=sizeof matrix_data;mf_entry pat;int deep=op==SG_FILE_DUP_PATTERNS;
                if(cap>=SM_DOC_HEADER+split&&(!deep||mf_find_dir(&vol,p.cluster,"PATTERNS",&pat)==1)){
                    /* Stage the matrix inside its final wire buffer: no second matrix copy. */
                    sm_db_init(&stage,scratch+SM_DOC_HEADER,split);stage.index_reserve=SM_INDEX_REF_SIZE;
                    /* Dirty source patterns must be saved before copying. */
                    if(!deep||!pattern_dirty){
                        rc=sm_doc_duplicate(&vol,root.cluster,deep?pat.cluster:0,song_name,&matrix,&song_motion,&sequence_bank,deep,&stage,scratch,cap,pattern_wire,&saved,song_dup_yield,0);

                    }
                }
            }else{unsigned replace=op==SG_FILE_SAVE&&song_active_name[0];if(replace)memcpy(song_name,song_active_name,9);
                rc=sm_doc_save(&vol,root.cluster,song_name,&matrix,&song_motion,&sequence_bank,scratch,cap,replace,&saved);}
        }
        if(mf_write_end(&vol))rc=-1;
        if(!rc){if(dup){memcpy(matrix.data,stage.data,sm_db_size(&stage));matrix.rows=stage.rows;matrix.row_bytes=stage.row_bytes;matrix.refs=stage.refs;matrix.bindings=stage.bindings;matrix.quant=stage.quant;}if(op==SG_FILE_DELETE){char base[9]={0};memcpy(base,e->name,strlen(e->name)-4);if(!strcmp(base,song_active_name)){song_active_name[0]=0;song_dirty=1;}}
            else{memcpy(song_active_name,song_name,9);song_dirty=0;}
            if(song_files_locked()|| (op!=SG_FILE_DELETE&&mp_list_focus(&vol,&song_files,saved.cluster)))song_files_ready=0;
        }
    }
    if(!rc&&(op==SG_FILE_LOAD||op==SG_FILE_NEW||dup)){song_dirty=0;song_row=live_row=0;matrix_focus();pattern_initialized=0;}
    song_indexed=scene_indexed=0;song_status=rc?(vol.write_failed?"USB ERROR - CHECK STICK":"SONG ACTION FAILED / SAVE DIRTY PATTERNS"):"SONG / LIVE READY";
    buffering=0;if(!vol.write_failed)resume_performance(paused);else request_prepare();song_routes();
}
static void song_knobs(const int32_t k[7]){
    if(song_run||scene_mode||sequence_busy()||pattern_loading)return;
    if(seq_page==5){
        if(k[4]&&(stable&KEY_SEQ)&&matrix.rows){unsigned to=clamped(song_row,k[4],matrix.rows-1u);matrix_key_used=1;if(to!=song_row&&!matrix_edit(SM_DB_MOVE,song_row,to,0))song_row=to;}
        else if(k[4]){song_row=clamped(song_row,k[4],matrix.rows?matrix.rows-1:0);matrix_focus();}
        if(k[6]){song_col=clamped(song_col,k[6],5);matrix_focus();}
        if(k[0]||k[1])song_arr_browse(k[0],k[0]?0:k[1]);
        if(matrix.rows&&(k[2]||k[3])){
            sm_row r;if(!sm_db_row(&matrix,song_row,&r)){if(k[2])r.repeat=(uint8_t)(1u+clamped(r.repeat-1u,k[2],98));if(k[3])r.steps=(uint8_t)(1u+clamped(r.steps-1u,k[3],254));if(!sm_db_settings(&matrix,song_row,r.repeat,r.steps,r.layer,r.once))song_dirty=1;}
        }
    }else{
        if(k[1]){song_file_op=clamped(song_file_op,k[1],SG_FILE_DUP_PATTERNS);song_confirm=0;}
        if(song_confirm==1){if(k[2])song_char=clamped(song_char,k[2],7);if(k[3])song_name_edit(k[3]);}
        else if(k[0]){unsigned paused;if(sel_lock(&paused)){if(!song_files_ready)song_files_locked();if(pattern_move_locked(&song_files,k[0]))song_status="SONG LIST FAILED";buffering=0;resume_performance(paused);}song_confirm=0;}
    }dirty=1;
}
static void scene_knobs(const int32_t k[7]){
    if(scene_mode||sequence_busy())return;
    if((k[4]||k[6]||k[0])&&scene_assign){scene_assign=0;scene_status="LEARN CANCELLED";song_routes();}
    if(k[4])live_row=clamped(live_row,k[4],live_rows()?live_rows()-1:0);
    if(k[6])live_target=clamped(live_target,k[6],6);
    if(k[0])live_action=clamped(live_action,k[0],SM_STOP_ALL);
    if(k[2]){matrix.quant=(uint8_t)clamped(matrix.quant,k[2],4);song_dirty=1;}
    if(live_row<live_rows()&&(k[1]||k[3])){
        sm_row row;if(!sm_db_row(&matrix,live_row,&row)){
            unsigned target=sm_is_multi(&row)?0:live_target;
            if(k[1]){if(k[1]>0)row.once|=(uint8_t)(1u<<target);else row.once&=(uint8_t)~(1u<<target);}
            if(k[3])row.layer=k[3]>0?SM_LAYER:SM_REPLACE;
            if(!sm_db_settings(&matrix,live_row,row.repeat,row.steps,row.layer,row.once))song_dirty=1;
        }
    }dirty=1;
}
static void song_buttons(unsigned b){
    if(take_active()||song_run||scene_mode||sequence_busy())return;
    if(seq_page==7){song_file_action(b);return;}
    if(b&(NEXT|KEY_NEXT_LONG)){
        unsigned at=matrix.rows?song_row+1u:0;
        if(!matrix_edit(matrix.rows&&(b&NEXT)?SM_DB_DUP:SM_DB_INSERT,at,0,0)){song_row=at;matrix_focus();}
    }else if(b&KEY_PREV_LONG){sm_row r;if(!sm_db_row(&matrix,song_row,&r)){memset(r.cell,0,sizeof r.cell);matrix_edit(SM_DB_SET,song_row,0,&r);matrix_focus();}}
    else if(b&PREV){if(matrix.rows&&!matrix_edit(SM_DB_DELETE,song_row,0,0)){if(song_row>=matrix.rows&&song_row)song_row--;matrix_focus();}}
}
static void scene_buttons(unsigned b){
    if(scene_mode)return;
    if(b&PREV){
        if(scene_assign==4){sm_row r;unsigned target=live_target;if(!sm_db_row(&matrix,live_row,&r)&&sm_is_multi(&r)&&live_action<=SM_TOGGLE)target=0;
            for(unsigned i=matrix.bindings;i;){sm_binding m;--i;if(!sm_db_binding(&matrix,i,&m)&&m.action==live_action&&m.target==(live_action==SM_STOP_ALL?0:target)&&(m.action>=SM_STOP_TRACK||m.row==live_row)){sm_db_forget(&matrix,i);song_dirty=1;}}
            scene_assign=0;scene_status="TRIGGERS REMOVED";
        }else if(scene_assign){scene_assign=0;scene_status="LEARN CANCELLED";}
        else{scene_assign=4;scene_status="OCT- AGAIN TO REMOVE TRIGGERS";}
        song_routes();dirty=1;
    }
    else if(b&NEXT){song_file_op=SG_FILE_SAVE;seq_page=7;scene_assign=0;song_routes();song_file_refresh();}
}
static void scene_play(void){
    if(scene_mode){scene_stop();return;}
    if(!live_rows()){scene_status="ARRANGE SONG FIRST";dirty=1;return;}
    if(!song_indexed){scene_prepare();if(!scene_indexed)return;}
    if(matrix_check_rows(0,live_rows())){scene_status="MISSING LIVE PATTERN";dirty=1;return;}
    if(sequence_busy()||sequence_record||auto_mode==1||render_gate!=1u){scene_status="STOP SEQ / WAIT MIDI READY";return;}
    scene_assign=0;scene_mode=1;scene_status="ARMED // PLAY DISARM";song_routes();dirty=1;
}
static void song_play(void){if(song_run||scene_mode||sequence_busy()){song_stop();return;}if(seq_page==5)matrix_audition();}
static void matrix_seq_press(unsigned longpress){
    if(screen==SEQ&&seq_page==5){if(longpress)matrix_open_editor();else matrix_assign();}
    else if(screen==SEQ&&seq_page==8&&!scene_mode){
        if(scene_assign==2){int rc=sm_db_learn(&matrix,&learn_pending,1);if(!rc)song_dirty=1;scene_assign=0;scene_status=rc?"LEARN FAILED":"TRIGGER REPLACED";}
        else if(scene_assign==1){scene_assign=3;scene_status="LEARN CC ZERO ENABLED";}
        else{scene_assign=1;scene_status="SEND KEY OR CC // SEQ: ZERO";}song_routes();dirty=1;
    }else if(screen==SEQ&&seq_page==2&&editor_return&&longpress){if(!sequence_busy()&&!pattern_loading){seq_page=5;editor_return=0;song_routes();dirty=1;}}
    else if(enter_screen(SEQ))disconnect("DIRECTORY ERROR");
}
