/* SPDX-License-Identifier: GPL-3.0-only
 * FM1 XIP entry adapted from MATRIX/Felucca (Leo Kuroshita).
 * No secondary core entry, flash routines or boot probe.
 */
.section .text.crt0,"ax",@progbits
.globl _start
_start:
    goto 1f
    rts
1:
    cli
    sp = _ustack_top
    ssp = _sstack_top
    call fm1_cstart
    goto .
