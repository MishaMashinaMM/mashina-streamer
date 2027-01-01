# Hardware source provenance
All reused files retain GPL-3.0-only notices and existing attribution to Leo Kuroshita (Hügelton Instruments), Juan Ignacio Antonucci where applicable, and PHREAK by dag for the USB host transport.

- MASHINA MATRIX: https://github.com/MishaMashinaMM/mashina-matrix — `firmware/hal/fm1_{cc,time,gpio,sys,irq,guard,audio}.h`, `fm1_isr.S`, `fm1_vec.S`. STREAM retains one core, ALNK0 IRQ, watchdog, vector/stack/bus guards and bootloader entry. XIP entry and memory ranges adapted from `firmware/crt0.S` and `app.ld`.
- MASHINA LOADER: https://github.com/MishaMashinaMM/mashina-loader — `vendor/fm1_usb.h`, `fm1_lcd_hw.h`, `lcd.c`, `usb_storage_host.h`; `src/ui/main.c` small font, SIE helpers and panel scans; `src/runtime/mini_libc.c`.
- PHREAK transport upstream source: https://github.com/dagnazty/phreak-fm1/blob/a5b32b3c1ed9b4618fc6dfc0089ddec3646a615d/firmware/src/usbstick.c.

No vendor libraries, synth engines, sequencer, BLE, USB device stack, installer or flash writer are included. The transport enforces a SCSI MSC command allowlist, extended in v0.2 by WRITE(10) and SYNCHRONIZE CACHE(10) for project storage only.
- Package writer: adapted from MATRIX/Felucca's `tools/fm1pkg_make.py` (GPL-3.0-only, Leo Kuroshita); removed OTA member and normal updater path. SDK binary files are unmodified Apache-2.0 files verified at packaging; see docs/FIRST-TEST.md.
- v0.2 panel scan cadence and direction: MATRIX `firmware/hal/fm1_timer.h` adapted for 1 kHz and `fm1_input.h` quadrature/detent logic (same GPL-3.0-only attribution). No full synth panel driver copied.
- v0.5 TRS MIDI input: MASHINA `firmware/hal/fm1_uart.h` (blob 2323e0f0844719d921468a09b862bf3c9b11ccdf, GPL-3.0-only, Leo Kuroshita/Hügelton Instruments); UART1 RX DMA polling pattern from `firmware/src/midi_uart.c` (blob 3ac90aa3094eb360b07641f258d2434546ee8388). STREAM uses its own small channel-1 parser and audio event queue, no MASHINA synth or sequencer.
- v0.6.1 K1–K4 quadrature matrix from MASHINA `firmware/hal/fm1_input.h` (blob 49d970bd176142921c59a6c1ee664af2040f2e68, GPL-3.0-only, Leo Kuroshita/Hügelton Instruments). Only required matrix columns/PB7 pull-up added to existing STREAM scan; same detent decoder. K columns scanned only when not armed to avoid extra playback overhead.

- STREAMER v0.1 derives its streaming core, timing, USB read-only transport and packaging gates from MASHINA STREAM commit 89ff44f2c79fe6312fff887cff5c55712b474e3b. The reduced PCM arena, MAP assignment/browser, and product SEL/ENV UI are new.
- STREAMER panel coordinates/labels: MASHINA revision 730eaceb81f57020c2ff81fcc1db261e4b4305d3, firmware/hal/fm1_input.h and firmware/src/panel.c. Only the proven relevant matrix coordinates/default roles were adapted; no full synth input or synth UI imported.

- Physical MASTER ADC driver from MASHINA revision 730eaceb81f57020c2ff81fcc1db261e4b4305d3, firmware/hal/fm1_adc.h; PB6 only. Square-law taper adapted to existing Q7 mix scale.

- Button LED row/column map and GPIO drive from MASHINA/Felucca firmware/hal/fm1_input.h at 730eaceb81f57020c2ff81fcc1db261e4b4305d3; STREAMER uses short per-column pulses in its existing 1 kHz scan, not the upstream full input driver.

- Staged Wi-Fi recording transport: SUM-1 (grownseed/sum-1), `src/platform/wl82/wifi/`, portable WPA2 AP, crypto, DHCP, IP and PTK derivation, dual GPL-3.0-only OR MPL-2.0; copyright Henri David (2026). No SUM-1 flash, RF initialization, BLE, mixer, RPC or OTA imported at this stage. See docs/VBAN-TRANSPORT.md.

- v0.10.0 RF port: Felucca BSP `fm1_wifi.h` blob 35aa283fd3ec88292e8bd985b54f3ee68689b2f0, `fm1_ble_rf.h` 12872ae1012271b93eb8bceee7a739fd727d03fd, `chip/ble_rf_tables_v15.h` 2c4075e90c6906aab017e83f4685bafe438fc9cb, `fm1_rf_cal.h` 670819d327b842d6d57d169047110548bc64bd40, radio-only portion of `fm1_ble.h` 64b20ebf59e9493cce43aef7635e8b6507456a94; Apache/GPL/MPL notices retained. WLC table from SUM-1 blob 59400f523a45c25b8e6fe36f86b55676013ba722. Read-only WL82 receive descriptor reference: https://github.com/DimmKirr/modd/blob/main/docs/hardware/wifi/SPECSHEET.md. Foreground AP/USB integration is STREAMER-specific; no BLE protocol, no Wi-Fi IRQ, no flash writes.
