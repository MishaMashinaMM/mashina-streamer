# SPDX-License-Identifier: GPL-3.0-only
"""Verify the isolated RF burst cannot link a call/data reference into XIP."""
import pathlib
import re
import struct
import sys

def need(ok, message):
    if not ok:
        raise ValueError(message)

def elf(path):
    b = pathlib.Path(path).read_bytes()
    need(b[:7] == b'\x7fELF\x01\x01\x01', 'expected ELF32 little endian')
    f = struct.unpack_from('<16sHHIIIIIHHHHHH', b)
    off, size, count, names = f[6], f[11], f[12], f[13]
    need(size == 40, 'unexpected section header size')
    sections = [struct.unpack_from('<10I', b, off+i*size) for i in range(count)]
    def data(i):
        s = sections[i]
        return b[s[4]:s[4]+s[5]]
    def name(i):
        return data(names)[sections[i][0]:].split(b'\0',1)[0].decode()
    def symtab(i):
        s=sections[i]
        strs=data(s[6])
        for o in range(0,s[5],16):
            n,v,z,info,other,idx=struct.unpack_from('<IIIBBH',data(i),o)
            yield strs[n:].split(b'\0',1)[0].decode(),v,z,info,idx
    return sections,data,name,symtab

def check(obj, linked, disasm):
    ss,data,name,symtab=elf(obj)
    ram=next(i for i in range(len(ss)) if name(i)=='.ram_text')
    for i,s in enumerate(ss):
        if s[1] not in (4,9) or s[7]!=ram:
            continue
        syms=list(symtab(s[6]))
        step=12 if s[1]==4 else 8
        for o in range(0,s[5],step):
            _,info=struct.unpack_from('<II',data(i),o)
            sym=syms[info>>8]
            idx=sym[4]
            need(idx==ram or (0<idx<len(ss) and name(idx)=='.noinit.ble'),
                 'RF burst references unexpected symbol: '+str(sym))
    ss,data,name,symtab=elf(linked)
    ram=next(i for i in range(len(ss)) if name(i)=='.ram_text')
    start=ss[ram][3];end=start+ss[ram][5]
    funcs=[]
    for i,s in enumerate(ss):
        if s[1]==2:
            funcs.extend(x for x in symtab(i) if x[4]==ram and x[3]&15==2)
    need(len(funcs)==1 and funcs[0][0]=='fm1_rf_burst_run' and funcs[0][1]==start and funcs[0][2]>0 and funcs[0][1]+funcs[0][2]<=end,
         'unexpected linked RAM code: '+str(funcs))
    code=pathlib.Path(disasm).read_text()
    need('<fm1_rf_burst_run>:' in code, 'no RF burst disassembly')
    lines=[l for l in code.splitlines() if re.match(r'^\s*[0-9a-f]+:',l,re.I)]
    need(len(lines)>=3 and not any('<unknown>' in l.lower() or '\t.2byte' in l or '\t.4byte' in l for l in lines),
         'RF instruction decoding unavailable')
    for line in lines:
        need(not re.search(r'\b(?:call\w*|jal\w*|blx?|bsr)\b',line,re.I),'RF burst contains a subroutine call: '+line)
        # Resolved addresses, if printed, may name only this routine or its RAM state.
        for addr in re.findall(r'\b(?:0x)?([0-9a-f]{7,8})\b',line,re.I):
            n=int(addr,16)
            need(not 0x02000120<=n<0x0208ebb0,'RF burst references XIP: '+line)
        for target in re.findall(r'<([^>]+)>',line):
            need(target.startswith('fm1_rf_burst_run') or target.startswith('fm1_ble_bc'),
                 'RF burst references external symbol: '+line)
    print('RF critical RAM-only burst relocation, linked symbol and disassembly audit PASS')

if __name__=='__main__':
    check(*sys.argv[1:])
