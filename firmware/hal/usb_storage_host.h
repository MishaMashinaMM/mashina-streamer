/* SPDX-License-Identifier: GPL-3.0-only
 * USB host / MSC BOT transport adapted from PHREAK by dag, source
 * https://github.com/dagnazty/phreak-fm1/blob/a5b32b3c1ed9b4618fc6dfc0089ddec3646a615d/firmware/src/usbstick.c
 * Retains upstream license; no WAV conversion or playback code.
 */
#include "usb_host.h"
#include "record_capture.h"
enum { US_DEVCTL = 15, US_TXTYPE = 24, US_RXTYPE = 26, US_RXCOUNT2 = 23, US_EOUT = 1, US_EIN = 2 };
static uint8_t us_ep0[64 + 4] __attribute__((aligned(4)));
static uint8_t us_txb[64] __attribute__((aligned(4)));
static uint8_t us_rxb[64 + 4] __attribute__((aligned(4)));
static uint8_t us_sec[512] __attribute__((aligned(4)));
static uint8_t us_buf[64], us_cbw[32];
static uint32_t us_mps, us_bin, us_bout, us_lba = ~0u, us_tag, us_blocks;
static const char *us_err;
static unsigned us_poll_bits;
static uh_devices us_devices;
/* Caller owns this state in the idle audio arena. EP4 has a full-size FS
   DMA backing buffer even though accepted descriptor packets are <=384 B.
   The normal playback path allocates no recorder buffer. */
static us_record_link *us_rec;
enum {US_FRAME_LO=12,US_FRAME_HI=13,US_RXCSR2=21,US_RXINTERVAL=27};
static unsigned us_frame(void){
    unsigned hi=sie_rd(US_FRAME_HI),lo=sie_rd(US_FRAME_LO),end=sie_rd(US_FRAME_HI);
    if(hi!=end)lo=sie_rd(US_FRAME_LO);
    return ((end&7u)<<8)|lo;
}
static uint32_t us_capture_clock(void){
    uint32_t now=fm1_ticks(),delta=now-us_rec->tick;
    us_rec->tick=now;
    us_rec->us+=delta/FM1_TICKS_PER_US;
    us_rec->subticks+=delta%FM1_TICKS_PER_US;
    if(us_rec->subticks>=FM1_TICKS_PER_US){us_rec->subticks-=FM1_TICKS_PER_US;us_rec->us++;}
    return us_rec->us;
}
/* Snapshot the first failure, rather than the following BOT cleanup. */
static void us_capture_latch(unsigned owner){
    if(us_rec&&!us_rec->fail_latched){
        us_rec->fail_latched=1;us_rec->fail_stage=us_rec->stage;
        us_rec->fail_opcode=us_rec->opcode;us_rec->fail_owner=(uint8_t)owner;
    }
}
static unsigned us_capture_schedule(unsigned bulk){
    unsigned frame=us_frame();uint32_t now=us_capture_clock();
    if(bulk&&!us_rec->schedule.owner)
        us_rec->schedule.bulk_window_us=(uint16_t)uh_record_bulk_window(us_rec->pcm.used,us_rec->bulk_last_us);
    unsigned action=uh_schedule_next(&us_rec->schedule,frame,now,bulk);
    if(action==UH_BULK){us_rec->bulk_started=fm1_ticks();us_rec->bulk_pending_csr=0;}
    if(us_rec->schedule.failed)us_capture_latch(us_rec->schedule.owner);
    return action;
}
static unsigned us_capture_schedule_failure(unsigned owner){
    switch(us_rec->schedule.failed){
    case UH_FAULT_GAP:return SR_FAIL_SOF_GAP;
    case UH_FAULT_DEADLINE:return SR_FAIL_DEADLINE;
    case UH_FAULT_FROZEN:return SR_FAIL_SOF_FROZEN;
    default:return owner==UH_BULK?SR_FAIL_MSC:SR_FAIL_AUDIO_CSR;
    }
}
static void us_capture_complete(unsigned owner,int ok){
    unsigned frame=us_frame();uint32_t now=us_capture_clock();
    if(uh_schedule_complete(&us_rec->schedule,owner,frame,now,ok)){
        us_capture_latch(owner);sr_capture_fail(&us_rec->pcm,us_capture_schedule_failure(owner));
    }
    if(us_rec->pcm.failed)us_capture_latch(owner);
}
#define US_DIM 0u

static void us_wait_ms(uint32_t ms)
{
    while (ms--) {
        fm1_wdt_feed();
        fm1_delay_us(1000u);
    }
}

/* MASHINA LOADER probe: no synthesizer UI or BLE dependencies. */
static void us_line(uint32_t row,const char *s,uint16_t c){(void)row;(void)c;probe_status(s);}

static uint32_t us_le(const uint8_t *p, uint32_t n)   /* little-endian, n bytes */
{
    uint32_t v = 0;
    while (n--)
        v = v << 8 | p[n];
    return v;
}

static int us_fail(const char *e)
{
    us_err = e;
    return -1;
}

/* wait for a set bit (or a cleared one, clr) of an SIE register; stall / error bits fail */
static int us_poll(uint32_t reg, uint32_t set, uint32_t clr, uint32_t bad)
{
    uint32_t t = fm1_ticks(), r;
    us_poll_bits=0;
    for (;;) {
        fm1_wdt_feed();
        if (usb_cancel_requested()){sie_fault=1;return us_fail("STOPPED");}
        r = sie_rd(reg);
        if (sie_fault) return us_fail("USB CONTROLLER ERROR");
        if (r & bad) {
            us_poll_bits=r&bad;
            sie_wr(reg, 0);
            return us_fail("NO ANSWER");
        }
        if ((r & set) || (clr && !(r & clr)))
            return 0;
        /* Observe SOF while still pending; the terminal completion path
           independently observes it. Avoid redundant SIE reads on ACK. */
        wifi_record_yield();
        if(us_rec&&us_rec->schedule.owner==UH_BULK){us_rec->bulk_pending_csr=(uint8_t)r;(void)us_capture_schedule(0);}
        if (fm1_ticks() - t > 1000u * 1000u * FM1_TICKS_PER_US){
            /* A NAK-loop may still own the SIE. Do not issue another
               request or clear ReqPkt; outer disconnect resets the host. */
            sie_fault=1;return us_fail("TIMEOUT");
        }
    }
}

static int us_csr0(uint32_t go, uint32_t set, uint32_t clr)
{
    sie_wr(S_INDEX, 0);
    sie_wr(S_CSR0, go);
    return us_poll(S_CSR0, set, clr, 0x14u);              /* RxStall, Error */
}

/* EP0 has one shared DMA buffer; all transactions run in foreground.
   Configuration descriptors can exceed 64 bytes; copy each packet to the
   caller's bounded scratch area. Explicit device MPS and address per request. */
static int us_control(void *ctx,unsigned addr,unsigned mps,unsigned rt,unsigned req,unsigned val,unsigned idx,uint8_t *buf,unsigned len)
{
    (void)ctx;
    if(len>65535u||(!buf&&len)||(mps!=8&&mps!=16&&mps!=32&&mps!=64))return us_fail("BAD CONTROL REQUEST");
    unsigned got=0,n;uint8_t *s=us_ep0;
    sie_wr(S_FADDR,addr);sie_wr(S_INDEX,0);
    s[0]=rt;s[1]=req;s[2]=val;s[3]=val>>8;s[4]=idx;s[5]=idx>>8;s[6]=len;s[7]=len>>8;
    fm1_usb_ep0_send(us_ep0,8);
    if(us_csr0(0x0au,0,2))return -1;
    if(len&&(rt&0x80u)){
        while(got<len){
            if(us_csr0(0x20u,1,0))return -1;
            n=sie_rd(S_COUNT0);fm1_usb_rx_sync();
            if(n>mps||n>len-got)return us_fail("BAD USB PACKET");
            memcpy(buf+got,us_ep0,n);sie_wr(S_CSR0,0);got+=n;
            if(n<mps)break;
        }
        fm1_usb_ep0_send(us_ep0,0);
        return us_csr0(0x42u,0,2)?-1:(int)got;
    }
    while(got<len){
        n=len-got;if(n>mps)n=mps;memcpy(us_ep0,buf+got,n);
        fm1_usb_ep0_send(us_ep0,n);if(us_csr0(2,0,2))return -1;got+=n;
    }
    if(us_csr0(0x60u,1,0))return -1;
    sie_wr(S_CSR0,0);return (int)got;
}
static int us_ctl(uint32_t addr,uint32_t rt,uint32_t req,uint32_t val,uint32_t idx,uint32_t len){
    if(len>sizeof us_buf)return -1;
    return us_control(0,addr,us_mps,rt,req,val,idx,us_buf,len);
}
static void us_wait_callback(void *ctx,unsigned ms){(void)ctx;us_wait_ms(ms);}

/* UAC1 control and EP4 setup. Reference: Felucca BSP chip/usb.c
   9baba54e89e86ef624b4cba929ec4734655ba003, SUM-1 host design.
   Use its FS bulk-emulated ISO IN token style, one packet per SOF. An
   unresolved request is NEVER cancelled to switch FADDR: reset host on
   timeout; a terminal failure invalidates the recording, not its source WAVs. */
static int us_capture_control(void *ctx,unsigned addr,unsigned mps,unsigned rt,unsigned req,unsigned val,unsigned idx,uint8_t *buf,unsigned len){
    us_record_link *r=ctx;
    int n=us_control(0,addr,mps,rt,req,val,idx,buf,len);
    r->last_csr=(uint8_t)us_poll_bits;r->last_rx=n>0?(uint16_t)n:0;
    return n<0&&!sie_fault&&us_poll_bits==4u?UH_CTL_STALL:n;
}
/* Keep EP4 hardware DMA inside the original ordinary RAM window. */
static uint8_t us_audio_dma[1028] __attribute__((aligned(4)));
static int us_capture_start(us_record_link *r){
    uh_audio *a=&us_devices.audio;
    if(!r)return -1;
    if(us_rec||sie_fault||!a->ep){sr_capture_fail(&r->pcm,SR_FAIL_EP4);return -1;}
    unsigned activation=uh_audio_activate(a,us_capture_control,r);
    if(activation!=UH_ACT_OK){
        static const uint8_t errors[]={SR_FAIL_NONE,SR_FAIL_ALT,SR_FAIL_SET_RATE,SR_FAIL_GET_RATE,SR_FAIL_RATE_MISMATCH};
        sr_capture_fail(&r->pcm,errors[activation]);
        /* Retain diagnostic from the failing control request before cleanup. */
        if(!sie_fault&&activation!=UH_ACT_ALT&&us_control(0,a->address,a->mps,1,11,0,a->iface,0,0)<0)sie_fault=1;
        return -1;
    }
    FM1_USB_EP4_RADR=(uint32_t)(uintptr_t)us_audio_dma;fm1_usb_rx_sync();
    FM1_USB_CON0&=~(1u<<23); /* enable EP4; Felucca BSP endpoint enable mask */
    sie_wr(S_INDEX,4);sie_wr(S_RXMAXP,0xff);sie_wr(S_RXCSR1,0x90);sie_wr(US_RXCSR2,0);
    if(sie_fault){sr_capture_fail(&r->pcm,SR_FAIL_EP4);return -1;}
    r->last_rx=r->last_csr=0;us_poll_bits=0;us_lba=~0u;
    uh_schedule_reset(&r->schedule);r->tick=fm1_ticks();r->us=r->subticks=0;r->empty_start=8;us_rec=r;
    return 0;
}
static int us_capture_stop(void){
    if(!us_rec)return 0;
    uh_audio *a=&us_devices.audio;
    if(us_rec->schedule.owner){sr_capture_fail(&us_rec->pcm,SR_FAIL_STOP);sie_fault=1;us_rec=0;return -1;}
    us_rec=0;
    if(sie_fault)return -1;
    sie_wr(S_INDEX,4);sie_wr(S_RXCSR1,0x10);
    if(us_control(0,a->address,a->mps,1,11,0,a->iface,0,0)<0){sie_fault=1;return -1;}
    /* Only EP4 is reset, after a terminal stop. Keep MSC data toggles and
       BOT tag for the mounted stick untouched. */
    sie_wr(S_INDEX,4);sie_wr(S_RXCSR1,0x90);sie_wr(US_RXCSR2,0);sie_wr(US_RXINTERVAL,0);
    FM1_USB_CON0|=1u<<23; /* no active endpoint DMA into reused arena */
    FM1_USB_EP4_RADR=0;
    sie_wr(S_INDEX,0);us_lba=~0u;us_poll_bits=0;
    return sie_fault?-1:0;
}
static int us_audio_packet(void){
    uh_audio *a=&us_devices.audio;uint32_t started=fm1_ticks();unsigned csr;
    sie_wr(S_FADDR,a->address);sie_wr(S_INDEX,4);
    sie_wr(US_RXTYPE,0x20u|a->ep);sie_wr(US_RXINTERVAL,0);
    sie_wr(S_RXCSR1,0xa0); /* DATA0 + request; reference SUM-1 bulk-emulated ISO */
    for(;;){
        fm1_wdt_feed();(void)usb_cancel_requested();(void)us_capture_schedule(0);
        csr=sie_rd(S_RXCSR1);us_rec->last_csr=(uint8_t)csr;
        if(sie_fault||fm1_ticks()-started>2500u*FM1_TICKS_PER_US){
            /* No terminal event: pending owner may still be active. Do not
               flush EP4 or issue storage/EP0 requests until host reset. */
            sr_capture_fail(&us_rec->pcm,SR_FAIL_AUDIO_TIMEOUT);sie_fault=1;return us_fail("MIC USB TIMEOUT");
        }
        if(csr&0x4cu){
            sie_wr(S_RXCSR1,0x10);sie_wr(S_RXCSR1,0);
            sr_capture_fail(&us_rec->pcm,SR_FAIL_AUDIO_CSR);us_capture_complete(UH_AUDIO,0);return 0;
        }
        if(csr&1u)break;
    }
    unsigned n=sie_rd(S_RXCOUNT1)|(sie_rd(US_RXCOUNT2)<<8);fm1_usb_rx_sync();
    us_rec->last_rx=(uint16_t)n;
    sie_wr(S_RXCSR1,0x10);sie_wr(S_RXCSR1,0);
    if(n>a->packet||n>384u)sr_capture_fail(&us_rec->pcm,SR_FAIL_PACKET);
    us_capture_complete(UH_AUDIO,n<=a->packet&&n<=384u&&!sie_fault);
    if(!us_rec->pcm.failed){
        /* Only tolerate empty startup packets, never omit valid sound or
           accept a zero-sized packet after recording has begun. */
        if(!n&&!us_rec->pcm.packets&&us_rec->empty_start)us_rec->empty_start--;
        else (void)sr_capture_packet(&us_rec->pcm,us_audio_dma,n);
    }
    return sie_fault?-1:0;
}
/* Normal foreground pump or pre-bulk scheduling. Finish the current BOT
   command after terminal capture failure, with capture disabled; never
   recurse into FAT from here. Nonterminal failures latch the SIE fault. */
static int us_capture_pump(unsigned bulk){
    if(sie_fault)return -1;
    while(us_rec&&!us_rec->pcm.failed&&!us_rec->pcm.full){
        unsigned action=us_capture_schedule(bulk);
        if(action==UH_ERROR){sr_capture_fail(&us_rec->pcm,us_capture_schedule_failure(UH_AUDIO));break;}
        if(action==UH_AUDIO){if(us_audio_packet())return -1;}
        else if(action==UH_BULK)return sie_fault?-1:0;
        else if(!bulk)break;
        fm1_wdt_feed();(void)usb_cancel_requested();
        if(sie_fault)return -1;
    }
    return sie_fault?-1:0;
}
/* No request is pending between BOT phases. Give the device time to
   prepare data/status while preserving the microphone's SOF service.
   This is pacing, not a guarantee about media readiness. */
static int us_capture_idle(unsigned delay){
    uint32_t t=fm1_ticks();
    while(us_rec&&!us_rec->pcm.failed&&!us_rec->pcm.full&&fm1_ticks()-t<delay*FM1_TICKS_PER_US){
        if(us_capture_pump(0))return -1;
        fm1_wdt_feed();(void)usb_cancel_requested();
    }
    return sie_fault?-1:0;
}
static void us_phase(unsigned opcode,unsigned stage){
    if(us_rec){us_rec->opcode=(uint8_t)opcode;us_rec->stage=(uint8_t)stage;}
}
static void us_bulk_finished(int ok){
    if(us_rec&&us_rec->schedule.owner==UH_BULK){
        uint32_t elapsed=(fm1_ticks()-us_rec->bulk_started)/FM1_TICKS_PER_US;
        us_rec->bulk_last_us=elapsed;
        if(elapsed>us_rec->bulk_max_us)us_rec->bulk_max_us=elapsed;
        if(!ok&&!us_rec->pcm.failed)us_rec->last_csr=(uint8_t)us_poll_bits;
        if(sie_fault){sr_capture_fail(&us_rec->pcm,SR_FAIL_MSC);us_capture_latch(UH_BULK);} /* retain owner until reset */
        else us_capture_complete(UH_BULK,ok);
        /* First fault's actual in-flight packet, not just session-wide peak. */
        if(us_rec->fail_latched&&us_rec->fail_owner==UH_BULK&&!us_rec->fail_bulk_us){
            us_rec->fail_bulk_us=elapsed?elapsed:1u;
            us_rec->fail_bulk_offset=us_rec->bulk_offset;
            us_rec->fail_bulk_csr=us_rec->bulk_pending_csr;
        }
    }
}

static int us_bulk_out(const uint8_t *p, uint32_t n)
{
    uint32_t k, sent=0;
    for (; n; p += k, n -= k, sent += k) {
        /* Pace WRITE payload only, before the first and each following
           sector. Previous packet/CBW has completed, so EP4 can own SIE.
           Never skip, replay or cancel a possibly acknowledged packet. */
        if(us_rec&&us_rec->opcode==0x2a&&us_rec->stage==2&&!(sent%512u)){
            if(us_capture_idle(uh_record_write_pause(us_rec->pcm.used,us_rec->bulk_last_us)))return -1;
        }
        if(us_rec)us_rec->bulk_offset=(uint16_t)sent;
        wifi_record_yield();
        if(us_capture_pump(1))return -1;
        k = n < 64u ? n : 64u;
        memcpy(us_txb, p, k);
        sie_wr(S_FADDR,us_devices.msc.address);
        sie_wr(S_INDEX, US_EOUT);
        sie_wr(US_TXTYPE, 0x20u | us_bout);                /* bulk, the stick's endpoint */
        fm1_usb_ep_send(US_EOUT, us_txb, k);
        sie_wr(S_TXCSR1, 1);
        if (us_poll(S_TXCSR1, 0, 1, 0x24u)){us_bulk_finished(0);return -1;}
        us_bulk_finished(1); /* terminal packet, safe to schedule next owner */
    }
    return 0;
}

/* up to n bytes in: the count read, or -1 (a stall: the endpoint cleared, -2) */
static int us_bulk_in(uint8_t *d, uint32_t n,unsigned *mismatch)
{
    uint32_t got = 0, k;
    while (got < n) {
        if(us_rec)us_rec->bulk_offset=(uint16_t)got;
        wifi_record_yield();
        if(us_capture_pump(1))return -1;
        sie_wr(S_FADDR,us_devices.msc.address);
        sie_wr(S_INDEX, US_EIN);
        sie_wr(US_RXTYPE, 0x20u | us_bin);
        sie_wr(S_RXCSR1, 0x20);                            /* ReqPkt */
        if (us_poll(S_RXCSR1, 1, 0, 0x44u)) {              /* RxStall, Error */
            us_bulk_finished(0);
            if (sie_fault || usb_cancel_requested() || us_poll_bits!=0x40u){sie_fault=1;return -1;}
            if(us_ctl(us_devices.msc.address, 0x02u, 1, 0, us_bin | 0x80u, 0)<0){sie_fault=1;return -1;}     /* CLEAR_FEATURE ENDPOINT_HALT */
            sie_wr(S_INDEX, US_EIN);
            sie_wr(S_RXCSR1, 0x80);                        /* the toggle back to DATA0 */
            return -2;
        }
        k = sie_rd(S_RXCOUNT1) | sie_rd(US_RXCOUNT2) << 8;
        fm1_usb_rx_sync();
        if (k > 64u || k > n - got){sie_fault=1;us_bulk_finished(0);return us_fail("BAD USB PACKET");}
        if(mismatch){if(memcmp(d+got,us_rxb,k))*mismatch=1;}
        else memcpy(d + got, us_rxb, k);
        sie_wr(S_RXCSR1, 0x10);                            /* the packet taken */
        us_bulk_finished(1);
        got += k;
        if (k < 64u)
            break;
    }
    return (int)got;
}

/* a SCSI command, its data (if any) in: bulk-only transport (CBW, data, CSW). 0, 1 the stick refused it, -1 */
static int us_scsi_ex(const uint8_t *cdb, uint32_t clen, uint8_t *d, uint32_t n,unsigned verify)
{
    if(sie_fault)return -1;
    uint8_t *c = us_cbw;
    memset(c, 0, 31);
    memcpy(c, "USBC", 4);
    us_tag++;
    memcpy(c + 4, &us_tag, 4);
    memcpy(c + 8, &n, 4);
    unsigned out=cdb[0]==0x2a;
    c[12] = n&&!out ? 0x80u : 0;
    c[14] = (uint8_t)clen;
    memcpy(c + 15, cdb, clen);
    /* USB mass-storage only: WRITE(10), SYNCHRONIZE CACHE(10) plus existing reads. */
    if (cdb[0]!=0x12 && cdb[0]!=0x00 && cdb[0]!=0x03 && cdb[0]!=0x25 && cdb[0]!=0x28 && cdb[0]!=0x2a && cdb[0]!=0x35) return us_fail("BAD SCSI COMMAND");
    unsigned mismatch=0;
    us_phase(cdb[0],1);
    if (us_bulk_out(c, 31))
        return -1;
    if(us_rec&&cdb[0]==0x28){us_phase(cdb[0],5);if(us_capture_idle(2000u))return -1;}
    us_phase(cdb[0],2);
    int got=n?(out?(us_bulk_out(d,n)?-1:(int)n):us_bulk_in(d,n,verify?&mismatch:0)):0;
    if(got==-1)return -1;
    if(us_rec&&out){us_phase(cdb[0],4);if(us_capture_idle(4000u))return -1;}
    us_phase(cdb[0],3);
    if (us_bulk_in(c, 13,0) != 13 && (sie_fault || usb_cancel_requested() || us_bulk_in(c, 13,0) != 13))  /* the CSW (again after a stall) */
        return -1;
    if(memcmp(c,"USBS",4)||us_le(c+4,4)!=us_tag)return us_fail("BAD USB REPLY");
    if(!c[12]){
        if(got!=(int)n||us_le(c+8,4))return us_fail("SHORT USB READ");
        if(mismatch)return us_fail("RECORD VERIFY FAILED");
        us_phase(0,0);return 0;
    }
    us_err = "STICK ERROR";
    return 1;                                              /* (the command went through; the stick said no) */
}

static int us_scsi(const uint8_t *cdb,uint32_t clen,uint8_t *d,uint32_t n){
    return us_scsi_ex(cdb,clen,d,n,0);
}
/* Contiguous recording data only. WRITE is acknowledged by complete BOT
   including CSW; readback is deliberately deferred until capture stops. */
static int us_record_blocks(void *ctx,uint32_t lba,const uint8_t *data,unsigned count){
    (void)ctx;
    if(count!=MF_RECORD_BATCH_SECTORS||count>us_blocks||lba>us_blocks-count)return us_fail("BAD RECORD SECTORS");
    uint8_t cdb[10]={0x2a,0,(uint8_t)(lba>>24),(uint8_t)(lba>>16),(uint8_t)(lba>>8),(uint8_t)lba,0,0,(uint8_t)count,0};
    us_lba=~0u;return us_scsi(cdb,10,(uint8_t *)data,count*512u);
}
static int us_record_readback(void *ctx,uint32_t lba,uint8_t *data,unsigned count){
    (void)ctx;
    if(us_rec||count!=MF_RECORD_BATCH_SECTORS||count>us_blocks||lba>us_blocks-count)return us_fail("BAD VERIFY SECTORS");
    uint8_t cdb[10]={0x28,0,(uint8_t)(lba>>24),(uint8_t)(lba>>16),(uint8_t)(lba>>8),(uint8_t)lba,0,0,(uint8_t)count,0};
    us_lba=~0u;return us_scsi(cdb,10,data,count*512u);
}

static int us_read(uint32_t lba)                           /* a 512-byte sector into us_sec */
{
    uint8_t cdb[10] = {0x28, 0, (uint8_t)(lba >> 24), (uint8_t)(lba >> 16), (uint8_t)(lba >> 8), (uint8_t)lba,
                       0, 0, 1, 0};
    if(lba>=us_blocks)return us_fail("BAD SECTOR");
    if (lba == us_lba)
        return 0;
    us_lba = ~0u;
    if (us_scsi(cdb, 10, us_sec, 512))
        return -1;
    us_lba = lba;
    return 0;
}

static int us_write(uint32_t lba,const uint8_t *data){
    uint8_t cdb[10]={0x2a,0,(uint8_t)(lba>>24),(uint8_t)(lba>>16),(uint8_t)(lba>>8),(uint8_t)lba,0,0,1,0};
    if(lba>=us_blocks)return us_fail("BAD SECTOR");
    us_lba=~0u;
    return us_scsi(cdb,10,(uint8_t *)data,512);
}
static int us_sync(void){
    static const uint8_t cdb[10]={0x35};
    us_lba=~0u;return us_scsi(cdb,10,0,0);
}
static int us_mount(uint8_t *scratch,unsigned scratch_cap)
{
    static const uint8_t INQ[6] = {0x12, 0, 0, 0, 36, 0}, TUR[6] = {0}, SENSE[6] = {0x03, 0, 0, 0, 18, 0};
    uint32_t t, i;
    us_rec=0;
    us_err = "PLUG IN A USB STICK";
    us_line(3, "LOOKING FOR A STICK", US_DIM);
    us_lba = ~0u;
    fm1_usb_host_off();
    us_wait_ms(10);
    fm1_usb_host_on(us_ep0);
    us_wait_ms(10);
    fm1_usb_ep_rxbuf(US_EIN, us_rxb);
    sie_wr(US_DEVCTL, 3);                                  /* session + host request */
    for (t = 0; !(sie_rd(US_DEVCTL) & 0x40u); t++)         /* a full-speed device pulls DP up */
        if (t > 500u)
            return -1;
        else
            us_wait_ms(1);
    sie_wr(S_POWER, 8);                                    /* bus reset */
    us_wait_ms(20);
    sie_wr(S_POWER, 0);
    us_wait_ms(20);
    us_err="USB STICK OR HUB ERROR";
    if(uh_discover(&us_devices,us_control,us_wait_callback,0,scratch,scratch_cap)||sie_fault)return -1;
    us_mps=us_devices.msc.mps;us_bin=us_devices.msc.in;us_bout=us_devices.msc.out;
    sie_wr(S_FADDR,us_devices.msc.address);
    sie_wr(S_INDEX, US_EOUT), sie_wr(S_TXMAXP, 0xFF), sie_wr(S_TXCSR1, 0x48);   /* (the SDK's usb_h_ep_config:
                                                           * MAXP 1023, the DMA count sizes the packets), toggles to DATA0 */
    sie_wr(S_INDEX, US_EIN), sie_wr(S_RXMAXP, 0xFF), sie_wr(S_RXCSR1, 0x90);
    us_line(3, "STICK FOUND, ASKING IT", US_DIM);
    if (us_scsi(INQ, 6, us_buf, 36) < 0)
        return us_fail(us_err[0] == 'T' ? "STICK: NO ANSWER (TIMEOUT)" : "STICK: NO ANSWER");
    for (i = 0; (t = (uint32_t)us_scsi(TUR, 6, 0, 0)) != 0; i++) {   /* ready (some sticks take a few seconds) */
        if ((int)t < 0 || i > 30u)
            return us_fail("STICK NOT READY");
        us_scsi(SENSE, 6, us_buf, 18);
        us_wait_ms(100);
    }
    us_line(3, "READING THE STICK", US_DIM);
    const uint8_t cap[10]={0x25};
    if(us_scsi(cap,10,us_buf,8)||us_buf[4]||us_buf[5]||us_buf[6]!=2||us_buf[7])return us_fail("512 BYTE SECTORS ONLY");
    us_blocks=((uint32_t)us_buf[0]<<24)|((uint32_t)us_buf[1]<<16)|((uint32_t)us_buf[2]<<8)|us_buf[3];
    if(us_blocks==UINT32_MAX)return us_fail("STICK TOO LARGE");
    us_blocks++;
    return 0;
}

/* Only called outside playback/USB IO. Do not silently accept a replacement
   stick on the same port: a connection-change bit invalidates cached LBAs. */
static int us_media_present(void){
    if(!(sie_rd(US_DEVCTL)&0x40u)||sie_fault)return 0;
    if(!us_devices.hub_address)return 1;
    uint8_t p[4];
    if(us_control(0,us_devices.hub_address,us_devices.hub_mps,0xa3,0,0,us_devices.msc.port,p,4)!=4)return 0;
    return (p[0]&3u)==3u&&!(p[0]&8u)&&!(p[2]&1u)&&!sie_fault;
}
