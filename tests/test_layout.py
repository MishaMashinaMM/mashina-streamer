# SPDX-License-Identifier: GPL-3.0-only
"""Exercise real linker layout and raw-image checks without the pi32v2 compiler."""
import contextlib
import io
import pathlib
import struct
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import check_target as layout

def reject(elf, raw, reason):
    try:
        layout.check(elf, raw)
    except ValueError as exc:
        assert reason in str(exc), exc
    else:
        raise AssertionError("accepted invalid layout: " + reason)

with tempfile.TemporaryDirectory() as tmp:
    work = pathlib.Path(tmp)
    asm = work / "test.s"
    obj = work / "test.o"
    elf = work / "test.elf"
    raw = work / "test.raw"
    source = """
.section .text.crt0,"ax"
.global _start
_start: ret
.section .rodata,"a"
.space 140000
.section .data,"aw"
.long 0x12345678
.section .bss,"aw",@nobits
.space 32768
.section .pool,"aw",@nobits
.space 262144
.section .noinit,"aw",@nobits
.space 4
"""
    def link(text):
        asm.write_text(text)
        subprocess.run(["as", "--32", str(asm), "-o", str(obj)], check=True)
        return subprocess.run(["ld", "-m", "elf_i386", "-T", str(ROOT/"firmware/app.ld"),
                               "-o", str(elf), str(obj)], capture_output=True)
    result = link(source)
    assert result.returncode == 0, result.stderr.decode()
    subprocess.run(["objcopy", "-O", "binary", str(elf), str(raw)], check=True)
    blob, image = elf.read_bytes(), raw.read_bytes()
    assert 0x20000 < len(image) < 0x8EA90
    with contextlib.redirect_stdout(io.StringIO()):
        layout.check(blob, image)
    # ELF section table: find the workspace and corrupt its attributes.
    header = struct.unpack_from("<16sHHIIIIIHHHHHH", blob)
    shoff, shentsz, shnum, shstr = header[6], header[11], header[12], header[13]
    names_off, names_size = struct.unpack_from("<II", blob, shoff+shstr*shentsz+16)
    names = blob[names_off:names_off+names_size]
    pool = next(shoff+i*shentsz for i in range(shnum)
                if names[struct.unpack_from("<I",blob,shoff+i*shentsz)[0]:].split(b"\0",1)[0]==b".pool")
    for offset, value, reason in ((4,1,"wrong load type"), (8,7,"unexpected executable"),
                                  (12,layout.POOL[0]+0x10000,"unexpected allocation"),
                                  (20,65536,"missing expanded audio arena")):
        bad = bytearray(blob)
        struct.pack_into("<I",bad,pool+offset,value)
        reject(bad,image,reason)
    reject(blob,image+b"\xff","incorrect raw image length")
    # Link an actual RAM routine: VMA ordinary RAM, LMA same XIP image.
    ram_source = source + """
.section .ram_text,"ax"
.global ram_function
ram_function: nop; ret
.section .ram_text.extra,"ax"
nop; ret
"""
    result = link(ram_source)
    assert result.returncode == 0, result.stderr.decode()
    subprocess.run(["objcopy","-O","binary",str(elf),str(raw)],check=True)
    ram_blob, ram_image = elf.read_bytes(), raw.read_bytes()
    with contextlib.redirect_stdout(io.StringIO()):
        layout.check(ram_blob,ram_image)
    syms = {line.split()[-1]: int(line.split()[0],16) for line in
            subprocess.check_output(["nm","-n",str(elf)],text=True).splitlines()
            if len(line.split()) == 3}
    assert syms["_ram_text_start"] == layout.RAM[0] == syms["ram_function"]
    assert syms["_ram_text_end"] > syms["_ram_text_start"]
    assert syms["_ram_text_end"] <= syms["_data_start"]
    load = syms["_ram_text_load"] - layout.XIP[0]
    assert ram_image[load:load+4] == b"\x90\xc3\x90\xc3"
    assert syms["_image_end"] == layout.XIP[0] + len(ram_image)
    header = struct.unpack_from("<16sHHIIIIIHHHHHH",ram_blob)
    shoff, shentsz, shnum, shstr = header[6],header[11],header[12],header[13]
    names_off,names_size = struct.unpack_from("<II",ram_blob,shoff+shstr*shentsz+16)
    names=ram_blob[names_off:names_off+names_size]
    code = next(shoff+i*shentsz for i in range(shnum)
                if names[struct.unpack_from("<I",ram_blob,shoff+i*shentsz)[0]:].split(b"\0",1)[0]==b".ram_text")
    for offset,value,reason in ((4,8,"wrong load type"),(8,3,"RAM code must be executable"),
                                (12,layout.RAM[0]+4,"RAM code startup alignment"),
                                (20,6,"RAM code startup alignment")):
        bad=bytearray(ram_blob);struct.pack_into("<I",bad,code+offset,value)
        reject(bad,ram_image,reason)
    bad_raw=bytearray(ram_image);bad_raw[load]^=1
    reject(ram_blob,bad_raw,"raw image does not match ELF")
    assert link(ram_source.replace(".space 32768",".space 98304")).returncode != 0
    assert link(source.replace(".space 140000",".space 584336")).returncode != 0
    assert link(source.replace(".space 262144",".space 327680")).returncode != 0
    assert link(source.replace(".space 262144",".space 291000")).returncode != 0  # leaves <36,000-byte shared lease
    assert link(source.replace(".space 32768",".space 98304")).returncode != 0
print("Full XIP slot, RAM-code load image, NOLOAD pool, overflow and fail-closed target checks PASS")
