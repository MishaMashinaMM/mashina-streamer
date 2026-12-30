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
    for offset, value, reason in ((4,1,"wrong load type"), (8,7,"non-XIP executable"),
                                  (12,layout.POOL[0]+0x10000,"unexpected allocation"),
                                  (20,65536,"missing expanded audio arena")):
        bad = bytearray(blob)
        struct.pack_into("<I",bad,pool+offset,value)
        reject(bad,image,reason)
    reject(blob,image+b"\xff","incorrect raw image length")
    assert link(source.replace(".space 140000",".space 584336")).returncode != 0
    assert link(source.replace(".space 262144",".space 327680")).returncode != 0
    assert link(source.replace(".space 32768",".space 98304")).returncode != 0
print("Full XIP slot, NOLOAD pool, overflow and fail-closed target checks PASS")
