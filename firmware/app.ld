/* SPDX-License-Identifier: GPL-3.0-only
 * FM1 XIP and stack addresses from MATRIX/Felucca. STREAM uses just the
 * ordinary 96 KiB RAM window and a small retained boot watchdog record.
 * No storage or flash programming regions.
 */
ENTRY(_start)
MEMORY {
    XIP (rx) : ORIGIN = 0x02000120, LENGTH = 0x20000
    RAM (rw) : ORIGIN = 0x01C08000, LENGTH = 96K
    NOINIT (rw) : ORIGIN = 0x01C7C000, LENGTH = 0x3D50
}
SECTIONS {
    .text : { KEEP(*(.text.crt0)) *(.text*) *(.rodata*) . = ALIGN(4); _etext = .; } > XIP
    .data : { . = ALIGN(4); _data_start = .; *(.data*) *(.sdata*) . = ALIGN(4); _data_end = .; } > RAM AT > XIP
    _data_load = LOADADDR(.data);
    _image_end = LOADADDR(.data) + SIZEOF(.data);
    .bss (NOLOAD) : { . = ALIGN(4); _bss_start = .; *(.bss*) *(.sbss*) *(COMMON) . = ALIGN(4); _bss_end = .; } > RAM
    .noinit (NOLOAD) : { *(.noinit*) } > NOINIT
    _guard0 = 0x01C76000; _ustack_lo = 0x01C76100; _ustack_top = 0x01C7A000;
    _guard1 = 0x01C7A000; _sstack_lo = 0x01C7A100; _sstack_top = 0x01C7C000;
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
ASSERT(_start == 0x02000120, "wrong FM1 entry")
ASSERT(_image_end <= ORIGIN(XIP)+LENGTH(XIP), "XIP budget exceeded")
ASSERT(_bss_end <= ORIGIN(RAM)+LENGTH(RAM), "RAM budget exceeded")
