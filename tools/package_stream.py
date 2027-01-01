#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Publish a loader-only STREAM candidate after exact package/write-set checks."""
import argparse
import hashlib
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile

import check_target
import check_manual
import fm1pkg_make as pkg

ROOT = Path(__file__).resolve().parents[1]
LOADER_REF = "a62e64c89900ccaf4d232723caae16bb0857c374"
SDK_REF = "d179b4484759423312073f5fbb232501aa491047"
SDK_SHA256 = {
    "uboot.boot": "4e3b4c220dc96641cb5a723f41e68ce41d5261ae9434bb33fbd7f2c59976ded4",
    "cfg_tool.bin": "276579954f076886a6a7694f65dc71c034a63a2c204b76749065c0ac7b010d1b",
    "cfg/eq_cfg_hw.bin": "41167491bffed4651750719c973d2758adeb9021a5670d02d6a53c85ed80ea7d",
}
PRODUCT = "FM-1_9510"
FILENAME = "MASHINA-STREAMER-v0.22.0.fwsc"
TAG = b"MASHINA-STREAM-APP-ONLY-V1".ljust(32, b"\0")
APP_FIRST, APP_END, CAPACITY = 0x4000, 0x93000, 0x100000

def require(ok, message):
    if not ok:
        raise ValueError(message)

def verify_package(raw, flash, app):
    """Decode the actual candidate independently of its construction order."""
    require(pkg.APP_SLOT == check_target.XIP[1]-check_target.XIP[0], "slot size mismatch")
    require(len(flash) == APP_END and 0 < len(app) <= pkg.APP_SLOT, "image size")
    logical = bytearray()
    identity = ""
    for i in range(20):
        o = i*48
        logical.extend(raw[o:o+47])
        m = raw[o+47]
        if m != 0x7d:
            identity += chr((m-i-1)&255)
    logical.extend(raw[960:])
    require(identity == PRODUCT, "wrong package identity")
    hdr = bytearray(logical[:64])
    pkg.enc(hdr, 0, 64)
    hcrc, dcrc, total, count = struct.unpack_from("<HHIH", hdr)
    require(count == 1 and total == len(logical) and hdr[16:22] == b"AC791N",
            "package must contain one FM1 member only")
    require(hcrc == pkg.crc16(hdr[2:]), "package header CRC")
    e = bytearray(logical[64:144])
    require(dcrc == pkg.crc16(e), "package directory CRC")
    pkg.enc(e, 0, 80)
    typ, idx, crc, reserved, offset, size = struct.unpack_from("<HHHHII", e)
    require(typ == idx == reserved == 0 and offset == 0x400 and size == APP_END
            and e[64:80].split(b"\0", 1)[0] == b"flash.bin"
            and offset+size == len(logical), "unexpected member or payload range")
    extracted = bytes(logical[offset:offset+size])
    require(crc == pkg.crc16(extracted) and extracted == flash, "flash member differs")
    # The encrypted application contains exact linked bytes followed only by
    # erased padding for the existing FM1 app slot. The established loader
    # separately validates the header, app/region descriptors and config CRCs.
    area = bytearray(extracted[APP_FIRST:])
    pkg.sfc(area, 0, len(area), 0, pkg.KEY)
    require(area[0xe0:0x100] == TAG, "package tag differs")
    require(area[0x120:0x120+len(app)] == app, "linked application changed")
    require(area[0x120+len(app):0x120+pkg.APP_SLOT] == b"\xff"*(pkg.APP_SLOT-len(app)),
            "unexpected code beyond linked application")
    print("FWSC structure and exact linked app bytes PASS (one flash member; no OTA/resources)")

def check_ref(loader):
    actual = subprocess.check_output(["git","-C",str(loader),"rev-parse","HEAD"],text=True).strip()
    require(actual == LOADER_REF, "loader audit revision mismatch")
    require(not subprocess.check_output(["git","-C",str(loader),"status","--porcelain","--untracked-files=no"],text=True).strip(),
            "loader audit tracked source has modifications")

def audit_install(loader, package, flash, work):
    """Use pinned LOADER planner/writer; compare every byte of modeled NOR."""
    subprocess.run(["make","-C",str(loader),"build/standard-test"],check=True)
    gate = work/"chip-gate"
    subprocess.run([os.environ.get("CC","cc"),"-std=c11","-Wall","-Wextra","-Werror",
                    "-DML_STANDARD_INSTALL=1","-I"+str(loader/"src/flash"),
                    "-I"+str(loader/"src/firmware"),str(ROOT/"tests/package_chip_gate.c"),
                    "-o",str(gate)],check=True)
    subprocess.run([str(gate)],check=True)
    sys.path.insert(0,str(loader/"tests"))
    import test_standard
    audit = loader/"build/standard-test"
    before, after = work/"before.bin", work/"after.bin"
    report = []
    for chip, tag, seed in (("856014",b"MASHINA-FM1-LIB96-MPS2-ABI-0001",0x35),
                            ("B36014",b"UNRELATED-FIRMWARE",0xc2)):
        initial = test_standard.raw_flash(APP_END,tag)
        device = bytearray((i^(i>>8)^seed)&255 for i in range(CAPACITY))
        device[:len(initial)] = initial
        before.write_bytes(device); after.unlink(missing_ok=True)
        r = subprocess.run([str(audit),str(package),str(before),str(after),"ok"],
                           check=True,capture_output=True,text=True)
        print(r.stdout,end="")
        expected = bytearray(device)
        expected[APP_FIRST:APP_END] = flash[APP_FIRST:APP_END]
        require("PLAN OK 143 0 " in r.stdout and "INSTALL OK verified 256 reset 0 " in r.stdout
                and after.read_bytes() == expected, "incorrect installer write set")
        report.append(f"{chip} geometry gate + modeled install: 143 app sectors, zero resource/reset sectors; all 256 checked, outside app unchanged")
    for mode, reason in (("wrong-backup","BACKUP DOES NOT MATCH DEVICE"),
                         ("changed-source","FWSC SECTOR READ OR CRC ERROR")):
        after.unlink(missing_ok=True)
        r = subprocess.run([str(audit),str(package),str(before),str(after),mode],
                           capture_output=True,text=True)
        require(r.returncode != 0 and reason in r.stdout and not after.exists(),
                "installer did not refuse "+mode)
        report.append(mode+": rejected before erase")
    print("\n".join(report))
    return report

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--loader-audit",required=True,type=Path)
    ap.add_argument("--build",type=Path,default=ROOT/"build")
    args=ap.parse_args()
    # A firmware package must include its matching, current offline user manual.
    check_manual.validate(package_filename=FILENAME)
    build=args.build.resolve()
    dest=build/"stream-fwsc"
    if dest.exists():
        shutil.rmtree(dest)
    loader=args.loader_audit.resolve()
    check_ref(loader)
    app=(build/"stream.raw").read_bytes()
    check_target.check((build/"stream.elf").read_bytes(),app)
    for rel, expected in SDK_SHA256.items():
        require(hashlib.sha256(pkg.sdk_file(rel)).hexdigest()==expected,"SDK integrity mismatch: "+rel)
    flash=pkg.flash_image(app,pkg.KEY,layout_tag=TAG)
    raw=pkg.ufw(flash,PRODUCT)
    verify_package(raw,flash,app)
    with tempfile.TemporaryDirectory(prefix="stream-audit-",dir=build) as tmp:
        work=Path(tmp); candidate=work/"candidate.fwsc";candidate.write_bytes(raw)
        report=audit_install(loader,candidate,flash,work)
    # Promotion only after ALL gates. No updater and no release.
    with tempfile.TemporaryDirectory(prefix="stream-promote-",dir=build) as tmp:
        staged=Path(tmp)/"verified";staged.mkdir()
        (staged/FILENAME).write_bytes(raw)
        (staged/"SHA256SUMS").write_text(f"{hashlib.sha256(raw).hexdigest()}  {FILENAME}\n")
        (staged/"INSTALL-AUDIT.txt").write_text(
            f"STREAMER app-only candidate; target {len(app)} B; FWSC {len(raw)} B\n"
            f"Loader {LOADER_REF}\nSDK {SDK_REF} (all three file hashes verified)\n"
            "Allowed flash range: 0x4000..0x92fff; no embedded OTA loader.\n"
            +"\n".join(report)+"\nv0.22.0 adds 44.1 kHz stereo Wi-Fi VBAN final-mix output, retains MPR-only arrangement capture and MAP feedback; retains sample-accurate BPM timing, idle-only SEL operations and RAM-sized CHOP. Test with a backed-up spare FAT32 USB. New-chip writes not validated.\n")
        shutil.copy(build/"stream-layout.txt",staged/"TARGET-LAYOUT.txt")
        shutil.copy(ROOT/"docs/FIRST-TEST.md",staged/"READ-ME-FIRST.md")
        shutil.copy(check_manual.MANUAL,staged/"USER-MANUAL.html")
        shutil.copy(ROOT/"tools/vban_record.py",staged/"vban_record.py")
        shutil.copy(ROOT/"LICENSE",staged/"LICENSE")
        shutil.copy(ROOT/"firmware/UPSTREAM.md",staged/"UPSTREAM.md")
        shutil.copytree(ROOT/"LICENSES",staged/"LICENSES")
        staged.rename(dest)
    print("Verified MASHINA STREAMER LOADER-only candidate:",dest/FILENAME)

if __name__=="__main__":
    main()
