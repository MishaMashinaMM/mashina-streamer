# SPDX-License-Identifier: GPL-3.0-only
"""Fail closed on unexpected FM1 ELF sections, load ranges or raw image."""
import pathlib
import struct
import sys

XIP = (0x02000120, 0x0208EBB0)
RAM = (0x01C08000, 0x01C20000)
POOL = (0x01C20000, 0x01C6FC00)
NOINIT = (0x01C7C000, 0x01C7FD50)

def inside(addr, size, bounds):
    return bounds[0] <= addr <= bounds[1] and 0 <= size <= bounds[1]-addr

def check(blob, raw):
    def need(ok, reason):
        if not ok:
            raise ValueError(reason)
    need(blob[:7] == b'\x7fELF\x01\x01\x01', 'expected ELF32 little endian')
    fields = struct.unpack_from('<16sHHIIIIIHHHHHH', blob)
    _, typ, _, _, entry, phoff, shoff, _, _, phentsz, phnum, shentsz, shnum, shstr = fields
    need(typ == 2 and entry == XIP[0], 'wrong executable entry')
    need(phentsz == 32 and shentsz == 40 and 0 < shstr < shnum, 'invalid headers')
    sections = [struct.unpack_from('<10I', blob, shoff+i*shentsz) for i in range(shnum)]
    ns = sections[shstr]
    names = blob[ns[4]:ns[4]+ns[5]]
    alloc = {}
    ram_code = None
    for nameoff, kind, flags, addr, off, size, *_ in sections:
        if not (flags & 2) or not size:
            continue
        name = names[nameoff:].split(b'\0', 1)[0].decode('ascii')
        need(name not in alloc, f'duplicate {name}')
        bounds = {'.text':XIP,'.ram_text':RAM,'.data':RAM,'.bss':RAM,'.pool':POOL,'.noinit':NOINIT}.get(name)
        need(bounds is not None and inside(addr,size,bounds), f'unexpected allocation {name}')
        need((kind == 8) == (name in ('.bss','.pool','.noinit')), f'wrong load type {name}')
        need(not (flags & 4) or name in ('.text','.ram_text'), f'unexpected executable {name}')
        if name == '.ram_text':
            need(kind == 1 and (flags & 4) and not (flags & 1), 'RAM code must be executable PROGBITS')
            need(addr == RAM[0] and not (size & 3), 'RAM code startup alignment')
            need(off+size <= len(blob), 'RAM code section outside ELF')
            ram_code = (addr,size,off)
        alloc[name] = (addr,size)
    need('.text' in alloc and alloc['.text'][0] == XIP[0], 'no XIP text')
    need('.bss' in alloc and alloc['.bss'][1] >= 12288, 'missing assignment and runtime RAM allocation')
    need('.pool' in alloc and alloc['.pool'][0] == POOL[0]
         and alloc['.pool'][1] >= 256*1024, 'missing expanded audio arena')
    if ram_code:
        addr,size,_ = ram_code
        need(all(addr+size <= alloc[name][0] for name in ('.data','.bss') if name in alloc),
             'RAM code overlaps data or BSS')
    if '.data' in alloc:
        need(alloc['.data'][0]+alloc['.data'][1] <= alloc['.bss'][0], 'data and BSS overlap')
    end = XIP[0]
    code_loads = 0
    for i in range(phnum):
        kind, off, va, pa, filesz, memsz, flags, _ = struct.unpack_from('<8I',blob,phoff+i*phentsz)
        if kind != 1:
            continue
        need(filesz <= memsz, 'invalid segment size')
        need(any(inside(va,memsz,region) for region in (XIP,RAM,POOL,NOINIT)),
             'load segment crosses allowed memory bounds')
        if not filesz:
            continue
        need(inside(va,memsz,XIP) or inside(va,memsz,RAM), 'file-backed segment outside XIP or ordinary RAM')
        need(inside(pa,filesz,XIP) and off+filesz <= len(blob), 'load image not confined to XIP')
        if ram_code:
            addr,size,soff = ram_code
            if va <= addr and addr+size <= va+filesz:
                need((flags & 1) and soff == off+addr-va, 'RAM code load mismatch')
                code_loads += 1
        start = pa-XIP[0]
        need(raw[start:start+filesz] == blob[off:off+filesz], 'raw image does not match ELF')
        end = max(end,pa+filesz)
    need(not ram_code or code_loads == 1, 'RAM code missing or duplicate load segment')
    need(end>XIP[0] and len(raw)==end-XIP[0], 'incorrect raw image length')
    print('FM1 target layout PASS (not a flashable image)')
    for name,(addr,size) in alloc.items():
        print(f'{name:8s} 0x{addr:08x} {size:6d} bytes')
    print(f'XIP image {len(raw)} / {XIP[1]-XIP[0]} bytes; free {XIP[1]-XIP[0]-len(raw)}')
    ordinary_end = max(addr+size for name,(addr,size) in alloc.items() if name in ('.ram_text','.data','.bss'))
    print(f"Ordinary RAM free {RAM[1]-ordinary_end} bytes; pool free {POOL[1]-sum(alloc['.pool'])} bytes")
    # The remaining pool is shared by CHOP, pattern history, TAKE and
    # atomic SONG transactions; CHOP itself uses only 201 edges.
    syms = {}
    for _,kind,_,_,off,size,link,_,_,entsize in sections:
        if kind != 2 or entsize != 16 or link >= len(sections):
            continue
        strings = sections[link]
        table = blob[strings[4]:strings[4]+strings[5]]
        for at in range(off,off+size,entsize):
            nm,value,_,_,_,_ = struct.unpack_from('<IIIBBH',blob,at)
            name = table[nm:].split(b'\0',1)[0]
            if name in (b'_chop_start',b'_chop_end'):
                syms[name] = value
    if syms:
        start,stop = syms.get(b'_chop_start',0),syms.get(b'_chop_end',0)
        need(start%4==0 and stop==POOL[1] and start>=POOL[0]+256*1024 and stop-start>=36000,
             'marker workspace outside audited pool')
        print(f"Shared editor/history/TAKE/SONG workspace {stop-start} bytes; CHOP limit 200 slices (804 bytes)")

if __name__ == '__main__':
    check(pathlib.Path(sys.argv[1]).read_bytes(),pathlib.Path(sys.argv[2]).read_bytes())
