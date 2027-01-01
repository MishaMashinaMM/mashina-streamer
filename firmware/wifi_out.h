/* SPDX-License-Identifier: GPL-3.0-only
 * 44.1 kHz stereo final-mix output. Single owner of radio DMA in OUT mode;
 * existing synchronous Wi-Fi REC is unchanged. CHOP is leased exclusively.
 * Keep all USB, RF initialization, frame encapsulation and radio IO foreground. */
#define WO_CTRL_RING 8u
_Static_assert(VB_TX_HALF==HALF_FRAMES,"OUT packet must match the audio DMA half");
_Static_assert(sizeof wifi_tx_dma>=FM1_WIFI_TX_HDR+SW_FRAME_MAX,"OUT TX DMA capacity");
_Static_assert(sizeof wifi_rx_dma>=FM1_WIFI_RX_MAX+8u,"OUT RX DMA capacity");
enum {WO_DMA_IDLE,WO_DMA_TX_AUDIO,WO_DMA_TX_CONTROL,WO_DMA_RX_LEN,WO_DMA_RX_BODY};
typedef struct {uint16_t len;uint8_t slot;uint8_t frame[SW_FRAME_MAX];} wo_control;
typedef struct {
    vb_tx audio;
    wo_control control[WO_CTRL_RING];
    unsigned cw,cr;
    uint32_t sent,start_late,start_underruns,stop_at,view_at;
    unsigned peer;
    uint8_t peer_mac[6];
} wo_work;
static wo_work *wifi_out_work;
static unsigned wifi_out_dma,wifi_out_rx_bytes,wifi_out_rx_turn,wifi_out_peer=255u;
static uint32_t wifi_out_dma_at,wifi_out_notice_at;
static unsigned wifi_out_notice;
static const char *wifi_out_end_status;
/* Defined later in the main translation unit. */
static void disconnect(const char *);
static unsigned wifi_out_underruns(void){
    unsigned n=0;for(unsigned t=0;t<PV_TRACKS;t++)n+=player.track[t].underruns;return n;
}
static int wifi_out_peer_slot(unsigned peer){
    if(peer>=WIFI_AP_DHCP_LEASES)return -1;
    const struct wifi_ap_dhcp_lease *l=&wifi_ap_state.dhcp.leases[peer];
    if(!l->used)return -1;
    for(unsigned i=0;i<WIFI_AP_CLIENTS;i++)
        if(wifi_ap_state.keyed[i]&&!memcmp(l->mac,wifi_ap_state.ap.clients[i].mac,6))return (int)i;
    return -1;
}
static unsigned wifi_out_peer_valid(void){
    wo_work *w=wifi_out_work;
    return w&&wifi_out_peer_slot(w->peer)>=0&&!memcmp(w->peer_mac,wifi_ap_state.dhcp.leases[w->peer].mac,6);
}
static void wifi_out_select(int32_t delta){
    if(wifi_out_mode!=WO_AP)return;
    int dir=delta>0?1:-1,base=wifi_out_peer<WIFI_AP_DHCP_LEASES?(int)wifi_out_peer:dir>0?-1:0;
    for(unsigned j=0;j<WIFI_AP_DHCP_LEASES;j++){
        base=(base+dir+(int)WIFI_AP_DHCP_LEASES)%(int)WIFI_AP_DHCP_LEASES;
        if(wifi_out_peer_slot((unsigned)base)>=0){
            if(wifi_out_peer!=(unsigned)base){wifi_out_peer=(unsigned)base;wifi_out_status="RECEIVER READY | PLAY START";dirty=1;}
            return;
        }
    }
    if(wifi_out_peer!=255u){wifi_out_peer=255u;wifi_out_status="CONNECT RECEIVER | PLAY START";dirty=1;}
}
/* Callback is invoked only by the foreground AP. Preserve control frames
   until the single async DMA owner can submit, never overwrite an in-flight
   buffer. Overflow stops OUT instead of blocking sample refill. */
static int wifi_out_control(const uint8_t *f,unsigned n,unsigned slot){
    wo_work *w=wifi_out_work;
    if(!w||wifi_out_mode==WO_ABORT||n>SW_FRAME_MAX||n<24||slot>8u)return -1;
    if(w->cw-w->cr>=WO_CTRL_RING){wifi_out_irq_fault=3;return -1;}
    wo_control *c=&w->control[w->cw&(WO_CTRL_RING-1u)];
    c->len=(uint16_t)n;c->slot=(uint8_t)slot;memcpy(c->frame,f,n);w->cw++;return 0;
}
static void wifi_out_irq(const int32_t *pcm,unsigned bad){
    unsigned gate=wifi_out_capture;if(!gate)return;
    if(bad){wifi_out_capture=0;wifi_out_irq_fault=1;return;}
    wo_work *w=wifi_out_work;
    if(!w){wifi_out_capture=0;wifi_out_irq_fault=1;return;}
    int rc=vb_tx_push_half(&w->audio,pcm);
    if(rc<0){wifi_out_capture=0;wifi_out_irq_fault=2;}
    else if(rc==1&&gate==2u)wifi_out_capture=0;
}
static void wifi_out_hard_stop(const char *why){
    if(!wifi_out_active())return;
    uint32_t ie=fm1_icfg();fm1_irq_off();wifi_out_capture=0;wifi_out_irq_fault=0;fm1_icfg_set(ie);fm1_irq_on();
    /* A DMA whose completion cannot be observed must never be reused.
       Disable the radio with the existing fault path, then prohibit restart. */
    if(wifi_out_dma!=WO_DMA_IDLE&&!wifi_fault)wifi_fail();
    wifi_out_dma=WO_DMA_IDLE;wifi_stop();
    wifi_out_mode=WO_OFF;wifi_out_work=0;wifi_out_peer=255u;
    wifi_out_status=why;wifi_out_notice=1;wifi_out_notice_at=fm1_ticks();dirty=1;
}
static void wifi_out_abort(const char *why){
    if(!wifi_out_active())return;
    uint32_t ie=fm1_icfg();fm1_irq_off();wifi_out_capture=0;wifi_out_irq_fault=0;fm1_icfg_set(ie);fm1_irq_on();
    wifi_out_mode=WO_ABORT;wifi_out_end_status=why;wifi_out_status=why;dirty=1;
}
static void wifi_out_stop(const char *why){
    if(wifi_out_mode==WO_RUN){
        uint32_t ie=fm1_icfg();fm1_irq_off();
        /* Finish a started 256-frame packet, or stop at its exact boundary. */
        wifi_out_capture=wifi_out_capture&&wifi_out_work->audio.half?2u:0u;
        fm1_icfg_set(ie);fm1_irq_on();
        wifi_out_work->stop_at=fm1_ticks();wifi_out_mode=WO_DRAIN;
        wifi_out_end_status=why;wifi_out_status="FINISHING WIFI OUT";dirty=1;
    }else if(wifi_out_mode==WO_AP)wifi_out_abort(why);
}
/* These split transfers preserve the exact register sequence of fm1_wifi_tx
   and fm1_wifi_rx. Never start a second radio DMA until the first reports DONE.
   The ordinary-RAM buffers are the already audited Wi-Fi REC allocations. */
static void wifi_out_tx_begin(const uint8_t *f,unsigned n,unsigned slot,unsigned audio){
    fm1_wifi_tx_prepare_rate(wifi_tx_dma,n,slot,!(f[4]&1u),audio?FM1_WIFI_RATE_OFDM6:FM1_WIFI_RATE_CCK1);
    memcpy((uint8_t *)wifi_tx_dma+FM1_WIFI_TX_HDR,f,n);
    volatile uint32_t *r=(volatile uint32_t *)(uintptr_t)FM1_WIFI_WDMA1;
    *r|=FM1_WIFI_TX_CLR;__asm__ volatile("csync;");
    *(volatile uint32_t *)(uintptr_t)FM1_WIFI_TX_ADDR=(uint32_t)(uintptr_t)wifi_tx_dma+4u;
    *(volatile uint32_t *)(uintptr_t)FM1_WIFI_TX_LEN=wifi_tx_dma[0]+4u;__asm__ volatile("csync;");
    wifi_out_dma_at=fm1_ticks();wifi_out_dma=audio?WO_DMA_TX_AUDIO:WO_DMA_TX_CONTROL;
}
static void wifi_out_rx_begin(void){
    volatile uint32_t *r=(volatile uint32_t *)(uintptr_t)FM1_WIFI_WDMA1;
    fm1_wifi_mac_wr(FM1_WIFI_RX_ACK,2u);*r|=FM1_WIFI_RX_CLR;__asm__ volatile("csync;");
    *(volatile uint32_t *)(uintptr_t)FM1_WIFI_RX_ADDR=(uint32_t)(uintptr_t)wifi_rx_dma;
    *(volatile uint32_t *)(uintptr_t)FM1_WIFI_RX_LEN=4u;__asm__ volatile("csync;");
    wifi_out_dma_at=fm1_ticks();wifi_out_dma=WO_DMA_RX_LEN;
}
static void wifi_out_receive(void){
    uint8_t *f;unsigned len,wcid,dec;
    if(sw_rx_decode((uint8_t *)wifi_rx_dma,wifi_out_rx_bytes,&f,&len,&wcid,&dec)||len<24)return;
    if(wifi_out_mode==WO_AP&&pv_active(&player))return;
    if(wifi_out_mode==WO_RUN||wifi_out_mode==WO_DRAIN){
        /* A new WPA handshake is unnecessary during capture. Existing receiver
           DHCP/ARP and teardown are serviced; no new client crypto on playback. */
        if(memcmp(f+10,wifi_out_work->peer_mac,6))return;
        unsigned sub=f[0]&0xfcu;
        if((f[0]&0x0cu)==0&&sub!=0xa0u&&sub!=0xc0u)return;
    }
    unsigned verified=dec&&(f[1]&0x40u)&&wcid>=1&&wcid<=WIFI_AP_CLIENTS&&wifi_ap_state.keyed[wcid-1]&&!memcmp(f+10,wifi_ap_state.ap.clients[wcid-1].mac,6);
    sw_rx(&wifi_ap_state,f,len,verified,wifi_now());
}
static void wifi_out_service(void){
    if(!wifi_out_active()||!wifi_out_work)return;
    wo_work *w=wifi_out_work;
    if(wifi_fault){wifi_out_hard_stop("WIFI RADIO ERROR");return;}
    if((wifi_out_mode==WO_RUN||wifi_out_mode==WO_DRAIN)&&(audio_late!=w->start_late||wifi_out_underruns()!=w->start_underruns))
        wifi_out_abort("WIFI OUT: AUDIO DEADLINE");
    if(wifi_out_irq_fault){unsigned f=wifi_out_irq_fault;wifi_out_abort(f==2?"WIFI OUT: BUFFER FULL":f==3?"WIFI OUT: CONTROL FULL":"WIFI OUT: PLAYBACK CHANGED");}
    uint32_t now=fm1_ticks();volatile uint32_t *r=(volatile uint32_t *)(uintptr_t)FM1_WIFI_WDMA1;
    if(wifi_out_dma!=WO_DMA_IDLE){
        unsigned d=wifi_out_dma,tx=d==WO_DMA_TX_AUDIO||d==WO_DMA_TX_CONTROL;
        if(!(*r&(tx?FM1_WIFI_TX_DONE:FM1_WIFI_RX_DONE))){
            if(now-wifi_out_dma_at>10u*TICKS_MS)wifi_out_hard_stop("WIFI DMA TIMEOUT");
            return;
        }
        *r|=tx?FM1_WIFI_TX_CLR:FM1_WIFI_RX_CLR;__asm__ volatile("csync;");
        wifi_out_dma=WO_DMA_IDLE;
        if(d==WO_DMA_TX_AUDIO){(void)vb_tx_consume(&w->audio);w->sent++;wifi_out_rx_turn=1;}
        else if(d==WO_DMA_TX_CONTROL){w->cr++;wifi_out_rx_turn=1;}
        else if(d==WO_DMA_RX_LEN){
            uint32_t x=*(volatile uint32_t *)wifi_rx_dma;
            unsigned n=x>>24|(x>>8&0xff00u)|(x<<8&0xff0000u)|x<<24;
            if(!x||n>FM1_WIFI_RX_MAX){wifi_fail();wifi_out_hard_stop("WIFI RX LENGTH");return;}
            /* Drain the announced body even if STOP was pressed meanwhile. */
            wifi_out_rx_bytes=n;
            *(volatile uint32_t *)(uintptr_t)FM1_WIFI_RX_ADDR=(uint32_t)(uintptr_t)wifi_rx_dma+4u;
            *(volatile uint32_t *)(uintptr_t)FM1_WIFI_RX_LEN=n+4u;__asm__ volatile("csync;");
            wifi_out_dma_at=fm1_ticks();wifi_out_dma=WO_DMA_RX_BODY;return;
        }else if(d==WO_DMA_RX_BODY){
            wifi_out_rx_turn=0;
            if(wifi_out_mode!=WO_ABORT)wifi_out_receive();
        }
    }
    if(wifi_out_mode==WO_ABORT){wifi_out_hard_stop(wifi_out_end_status);return;}
    if(wifi_out_mode==WO_DRAIN){
        if(now-w->stop_at>200u*TICKS_MS){wifi_out_abort("WIFI OUT: STOP TIMEOUT");return;}
        if(!wifi_out_capture&&!vb_tx_peek(&w->audio)){wifi_out_hard_stop(wifi_out_end_status);return;}
    }
    if((wifi_out_mode==WO_RUN||wifi_out_mode==WO_DRAIN)&&!wifi_out_peer_valid()){wifi_out_abort("WIFI RECEIVER LOST");return;}
    if(playing&&!pv_headroom_frames(&player,2u*HALF_FRAMES))return;
    /* While associating, run potentially expensive WPA operations only while
       quiet. The AP remains in WAIT until the receiver is authenticated. */
    if(wifi_out_mode==WO_AP&&pv_active(&player))return;
    sw_poll(&wifi_ap_state,wifi_now());
    if(wifi_out_mode==WO_AP&&wifi_out_peer_slot(wifi_out_peer)<0)wifi_out_select(1);
    if(now-w->view_at>=250u*TICKS_MS){w->view_at=now;if(screen==HOME&&home_page==3)dirty=1;}
    if(w->cr!=w->cw){
        wo_control *c=&w->control[w->cr&(WO_CTRL_RING-1u)];
        /* Never send a protected queued frame to a reallocated WCID. */
        if((c->frame[1]&0x40u)&&(!c->slot||c->slot>WIFI_AP_CLIENTS||!wifi_ap_state.keyed[c->slot-1u]||memcmp(c->frame+4,wifi_ap_state.ap.clients[c->slot-1u].mac,6))){
            w->cr++;return;
        }
        wifi_out_tx_begin(c->frame,c->len,c->slot,0);return;
    }
    const uint8_t *packet=wifi_out_mode==WO_RUN||wifi_out_mode==WO_DRAIN?vb_tx_peek(&w->audio):0;
    if(packet&&(!(*r&FM1_WIFI_RX_PEND)||!wifi_out_rx_turn||w->audio.wr-w->audio.rd>=VB_TX_RING/2u)){
        unsigned k=0,n=sw_vban_frame(&wifi_ap_state,(SW_IP&0xffffff00u)|(w->peer+2u),packet,VB_TX_PACKET,&k);
        if(!n){wifi_out_abort("WIFI RECEIVER LOST");return;}
        wifi_out_tx_begin(wifi_ap_state.tx,n,k,1);return;
    }
    if(*r&FM1_WIFI_RX_PEND)wifi_out_rx_begin();
}
static void wifi_out_action(void){
    if(wifi_out_mode==WO_RUN){wifi_out_stop("WIFI OUT STOPPED");return;}
    if(wifi_out_mode==WO_DRAIN||wifi_out_mode==WO_ABORT)return;
    if(wifi_out_mode==WO_AP){
        if(wifi_out_peer_slot(wifi_out_peer)<0){wifi_out_status="CONNECT RECEIVER FIRST";dirty=1;return;}
        if(render_gate!=1u||!playing||buffering||preview){wifi_out_status="WAIT MIDI READY";dirty=1;return;}
        wo_work *w=wifi_out_work;vb_tx_init(&w->audio,0);w->sent=0;w->peer=wifi_out_peer;
        memcpy(w->peer_mac,wifi_ap_state.dhcp.leases[w->peer].mac,6);
        uint32_t ie=fm1_icfg();fm1_irq_off();
        w->start_late=audio_late;w->start_underruns=wifi_out_underruns();wifi_out_irq_fault=0;
        wifi_out_mode=WO_RUN;wifi_out_capture=1;fm1_icfg_set(ie);fm1_irq_on();
        wifi_out_status="WIFI OUT: SENDING";dirty=1;return;
    }
    if(!mounted||wifi_fault||take_dirty||take_active()||sequence_record||pattern_loading||!sel_quiet()||
       (uintptr_t)_chop_end-(uintptr_t)_chop_start<sizeof(wo_work)){
        wifi_out_status=wifi_fault?"WIFI UNAVAILABLE":take_dirty?"SAVE / CLOSE TAKE FIRST":"STOP SOUND / CONNECT USB";dirty=1;return;
    }
    /* Index the saved transport references before the exclusive session;
       ordinary foreground pattern staging still works while performing. */
    if(project_name[0]){if(song.count&&!song_indexed)song_prepare();if(!scene_indexed)scene_prepare();}
    unsigned paused;if(!sel_lock(&paused)){wifi_out_status="STOP SOUND FIRST";dirty=1;return;}
    if(take_work)take_release();
    tools_release();sequence_step_keys=sequence_step_route=0;wifi_stop();
    wifi_out_work=(wo_work *)(void *)_chop_start;memset(wifi_out_work,0,sizeof *wifi_out_work);
    wifi_out_mode=WO_AP;wifi_out_dma=WO_DMA_IDLE;wifi_out_rx_turn=0;wifi_out_peer=255u;wifi_out_irq_fault=0;
    wifi_out_notice=0;wifi_out_status="STARTING WIFI";dirty=1;ui_draw();
    int rc=wifi_start();buffering=0;
    if(rc){wifi_out_hard_stop("WIFI START FAILED");if(vol.write_failed||sie_fault){disconnect("USB ERROR - CHECK STICK");return;}}
    else wifi_out_status="CONNECT RECEIVER | PLAY START";
    resume_performance(paused);dirty=1;
}
