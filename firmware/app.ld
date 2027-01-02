/* SPDX-License-Identifier: GPL-3.0-only
 * FM1 XIP and stack addresses from MASHINA/MATRIX/Felucca.
 * Use the verified full application slot and separate 319 KiB RAM pool.
 * No storage or flash programming regions.
 */
ENTRY(_start)
MEMORY {
    XIP (rx) : ORIGIN = 0x02000120, LENGTH = 0x8EA90
    RAM (rwx) : ORIGIN = 0x01C08000, LENGTH = 96K
    POOL (rw) : ORIGIN = 0x01C20000, LENGTH = 0x4FC00
    NOINIT (rw) : ORIGIN = 0x01C7C000, LENGTH = 0x3D50
}
SECTIONS {
    .text : { KEEP(*(.text.crt0)) *(.text*) *(.rodata*) . = ALIGN(4); _etext = .; } > XIP
    /* Firmware-owned RAM routines (e.g. RF calibration when XIP is unavailable).
       Load bytes remain inside the same app image; no extra flash region. */
    .ram_text : { . = ALIGN(4); _ram_text_start = .; *(.ram_text .ram_text.*) . = ALIGN(4); _ram_text_end = .; } > RAM AT > XIP
    _ram_text_load = LOADADDR(.ram_text);
    .data : { . = ALIGN(4); _data_start = .; *(.data*) *(.sdata*) . = ALIGN(4); _data_end = .; } > RAM AT > XIP
    _data_load = LOADADDR(.data);
    _image_end = LOADADDR(.data) + SIZEOF(.data);
    .bss (NOLOAD) : { . = ALIGN(4); _bss_start = .; *(.bss*) *(.sbss*) *(COMMON) . = ALIGN(4); _bss_end = .; } > RAM
    .pool (NOLOAD) : { . = ALIGN(4); _pool_start = .; *(.pool*) . = ALIGN(4); _chop_start = .; . = ORIGIN(POOL)+LENGTH(POOL); _chop_end = .; _pool_end = .; } > POOL
    .noinit (NOLOAD) : { *(.noinit*) } > NOINIT
    _guard0 = 0x01C76000; _ustack_lo = 0x01C76100; _ustack_top = 0x01C7A000;
    _guard1 = 0x01C7A000; _sstack_lo = 0x01C7A100; _sstack_top = 0x01C7C000;
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
ASSERT(_start == 0x02000120, "wrong FM1 entry")
ASSERT(_image_end <= ORIGIN(XIP)+LENGTH(XIP), "XIP budget exceeded")
ASSERT(_ram_text_start == ORIGIN(RAM) && _ram_text_end <= _data_start, "RAM code overlaps data")
ASSERT((SIZEOF(.ram_text) == 0) || (_ram_text_load >= ORIGIN(XIP) && _ram_text_load+SIZEOF(.ram_text) <= _image_end), "RAM code load outside app image")
ASSERT(_bss_end <= ORIGIN(RAM)+LENGTH(RAM), "RAM budget exceeded")
ASSERT(_pool_start == ORIGIN(POOL) && _pool_end <= ORIGIN(POOL)+LENGTH(POOL), "POOL budget exceeded")
ASSERT(SIZEOF(.pool) >= 256K, "missing expanded audio arena")

ASSERT(_chop_end - _chop_start >= 36000, "shared CHOP/history/TAKE/SONG workspace too small")
