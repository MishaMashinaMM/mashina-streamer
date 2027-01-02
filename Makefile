# SPDX-License-Identifier: GPL-3.0-only
TOOLCHAIN ?= toolchain
CC_FM1 := $(TOOLCHAIN)/bin/clang
LD_FM1 := $(TOOLCHAIN)/bin/ld.lld
OBJCOPY := $(TOOLCHAIN)/bin/llvm-objcopy
NM := $(TOOLCHAIN)/bin/llvm-nm
OBJDUMP := $(TOOLCHAIN)/bin/llvm-objdump
CFLAGS := -target pi32v2 -mcpu=r3 -DFM1B_WIFI_AP=1 -Os -ffreestanding -fno-builtin -fno-stack-protector -fno-unwind-tables -fno-asynchronous-unwind-tables -ffunction-sections -fdata-sections -Wall -Wno-unused-function -Wno-unused-variable -Ifirmware/hal -Ifirmware/include -Icore
SRC := firmware/main.c firmware/mini_libc.c core/wav.c core/crc32.c core/fat32.c core/pitch.c core/sequencer.c core/patterns.c core/seq_edit.c core/song.c core/song_matrix.c core/song_store.c core/scene.c core/performance.c core/live_take.c core/midi.c core/browser.c core/sel_tree.c core/library.c core/project.c core/effects.c core/macros.c core/usb_perf.c core/record.c core/usb_host.c core/record_capture.c core/vban.c core/wifi_rec_ap.c core/wifi/wifi_ap.c core/wifi/wifi_ap_dhcp.c core/wifi/wifi_crypto.c core/wifi/wifi_ip.c core/wifi/wifi_ptk.c core/sample_edit.c core/sample_process.c core/sample_chop.c
ASM := firmware/start.S firmware/hal/fm1_isr.S firmware/hal/fm1_vec.S
OBJS := $(SRC:%.c=build/%.o) $(ASM:%.S=build/%.o)
.PHONY: target clean
target: build/stream.elf build/stream.raw build/stream.symbols.txt
	python3 tools/check_target.py build/stream.elf build/stream.raw > build/stream-layout.txt
	cat build/stream-layout.txt
	$(OBJDUMP) -d --no-show-raw-insn --section=.ram_text build/stream.elf > build/stream-rf-burst.txt
	python3 tools/check_rf_burst.py build/firmware/main.o build/stream.elf build/stream-rf-burst.txt
build/%.o: %.c $(wildcard firmware/*.h firmware/hal/* firmware/include/* core/*.h core/wifi/*.h)
	mkdir -p $(dir $@)
	$(CC_FM1) $(CFLAGS) -c $< -o $@
build/%.o: %.S
	mkdir -p $(dir $@)
	$(CC_FM1) -target pi32v2 -mcpu=r3 -c $< -o $@
build/stream.elf: $(OBJS) firmware/app.ld
	$(LD_FM1) --gc-sections -T firmware/app.ld -Map build/stream.map -o $@ $(OBJS)
build/stream.raw: build/stream.elf
	$(OBJCOPY) -O binary $< $@
build/stream.symbols.txt: build/stream.elf
	$(NM) -n $< > $@
clean:
	rm -rf build
