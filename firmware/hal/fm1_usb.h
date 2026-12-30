/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* FM1 USB0 host-mode register helpers retained from the shared HAL.
 * No USB device descriptors, audio/MIDI device endpoints or USB-device stack. */
#pragma once
#include <stdint.h>
#include "fm1_cc.h"

#define FM1_USB_CON0 (*(volatile uint32_t *)0x11800u)
#define FM1_USB_CON1 (*(volatile uint32_t *)0x11804u)
#define FM1_USB_EP_CNT(n) (*(volatile uint32_t *)(0x11808u + 4u * (n)))          /* EP0..3 */
#define FM1_USB_EP0_ADR (*(volatile uint32_t *)0x11818u)
#define FM1_USB_EP_TADR(n) (*(volatile uint32_t *)(0x1181Cu + 8u * ((n) - 1u)))  /* EP1..3 */
#define FM1_USB_EP_RADR(n) (*(volatile uint32_t *)(0x11820u + 8u * ((n) - 1u)))  /* EP1..3 */
#define FM1_USB_EP4_CNT (*(volatile uint32_t *)0x11834u)
#define FM1_USB_EP4_TADR (*(volatile uint32_t *)0x11838u)
#define FM1_USB_EP4_RADR (*(volatile uint32_t *)0x1183Cu)
#define FM1_USB_IO_CON1 (*(volatile uint32_t *)0x51004u)
#define FM1_USB_IO_CON0 (*(volatile uint32_t *)0x51000u)
#define FM1_CLK_CON1 (*(volatile uint32_t *)0x10010u)

/* SIE access through CON1: only while CON0.bit2 (USB_NRST) is set */
FM1_INLINE uint32_t fm1_usb_sie_on(void) { return FM1_USB_CON0 & 4u; }
FM1_INLINE void fm1_usb_sie_wr_start(uint32_t r, uint32_t v)
{
    FM1_USB_CON1 = ((r << 8) & 0xFFFF00u) | (v & 0xFFu);
    __asm__ volatile("csync" ::: "memory");
}
FM1_INLINE void fm1_usb_sie_rd_start(uint32_t r)
{
    FM1_USB_CON1 = ((r << 8) & 0xFFBF00u) | 0x4000u;
    __asm__ volatile("csync" ::: "memory");
}
FM1_INLINE uint32_t fm1_usb_sie_done(void) { return FM1_USB_CON1 & 0x8000u; }
FM1_INLINE uint32_t fm1_usb_sie_data(void) { return FM1_USB_CON1 & 0xFFu; }

FM1_INLINE void fm1_usb_ep0_buf(void *p) { FM1_USB_EP0_ADR = (uint32_t)(uintptr_t)p; }
FM1_INLINE void fm1_usb_ep_txbuf(uint32_t ep, void *p) { FM1_USB_EP_TADR(ep) = (uint32_t)(uintptr_t)p; }
FM1_INLINE void fm1_usb_ep_rxbuf(uint32_t ep, void *p) { FM1_USB_EP_RADR(ep) = (uint32_t)(uintptr_t)p; }
FM1_INLINE void fm1_usb_ep0_send(void *p, uint32_t n)
{
    __asm__ volatile("csync" ::: "memory");             /* the buffer is written before the DMA starts */
    FM1_USB_EP0_ADR = (uint32_t)(uintptr_t)p;
    FM1_USB_EP_CNT(0) = n;
}
FM1_INLINE void fm1_usb_ep_send(uint32_t ep, void *p, uint32_t n)
{
    __asm__ volatile("csync" ::: "memory");
    FM1_USB_EP_TADR(ep) = (uint32_t)(uintptr_t)p;
    FM1_USB_EP_CNT(ep) = n;
}
FM1_INLINE void fm1_usb_rx_sync(void) { __asm__ volatile("ssync" ::: "memory"); }

/* Host mode adapted from PHREAK a5b32b3c1ed9b4618fc6dfc0089ddec3646a615d; GPL-3.0-only. */
FM1_INLINE void fm1_usb_host_off(void)
{
    FM1_USB_CON0 = 0;
    FM1_USB_CON1 = 0;
    FM1_USB_IO_CON0 = 0;
    FM1_USB_IO_CON1 = 0;
}
FM1_INLINE void fm1_usb_host_on(void *ep0)
{
    FM1_CLK_CON1 &= ~3u;                                /* USB clock = PLL48M */
    FM1_USB_EP0_ADR = (uint32_t)(uintptr_t)ep0;
    FM1_USB_IO_CON0 |= (1u << 10) | (1u << 9);          /* DP / DM digital in */
    FM1_USB_IO_CON0 &= ~0xC0u;                          /* no pull-ups */
    FM1_USB_IO_CON0 |= 0x30u;                           /* the host's pull-downs */
    FM1_USB_IO_CON0 &= ~((1u << 8) | (1u << 11));
    FM1_USB_CON0 |= 0x25u;                              /* PHY_ON, USB_NRST, VBUS; CID 0 = host */
}

