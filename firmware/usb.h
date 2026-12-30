/* SPDX-License-Identifier: GPL-3.0-only */
/* SIE register access from MASHINA LOADER src/ui/main.c. */
enum {S_FADDR=0,S_POWER=1,S_INDEX=14,S_TXMAXP=16,S_CSR0=17,S_TXCSR1=17,S_RXMAXP=19,S_RXCSR1=20,S_COUNT0=22,S_RXCOUNT1=22};
static int sie_fault;
static void sie_wr(uint32_t r,uint32_t v){
    if(!fm1_usb_sie_on()){sie_fault=1;return;}
    fm1_usb_sie_wr_start(r,v);uint32_t n=20000;
    while(!fm1_usb_sie_done()&&--n){}if(!n)sie_fault=1;
}
static uint32_t sie_rd(uint32_t r){
    if(!fm1_usb_sie_on()){sie_fault=1;return 0;}
    fm1_usb_sie_rd_start(r);uint32_t n=20000;
    while(!fm1_usb_sie_done()&&--n){}if(!n){sie_fault=1;return 0;}
    return fm1_usb_sie_data();
}

#include "usb_storage_host.h"
