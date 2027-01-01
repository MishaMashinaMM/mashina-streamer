#!/usr/bin/env python3
import io
import struct
import sys
import wave
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from vban_record import Recorder, parse, STREAM, PCM_BYTES

def packet(seq, val):
    return b"VBAN\x10\xff\x01\x01" + STREAM + struct.pack("<I", seq) + bytes([val]) * PCM_BYTES

buf = io.BytesIO()
with wave.open(buf, "wb") as w:
    r = Recorder(w)
    a = packet(0xffffffff, 34)
    assert parse(a[:-1]) is None and parse(a[:4] + b"\x0f" + a[5:]) is None
    r.push(parse(a), 0)
    r.push(parse(packet(1, 56)), 0.001)
    r.push(parse(a), 0.002)
    r.push(parse(packet(0, 45)), 0.003)
    assert r.frames == 3 * 256 and not r.pending
    r.push(parse(packet(3, 99)), 0.004)
    try:
        r.poll(0.3)
        raise AssertionError("gap accepted")
    except RuntimeError:
        pass
buf.seek(0)
with wave.open(buf, "rb") as r:
    assert (r.getframerate(), r.getnchannels(), r.getsampwidth(), r.getnframes()) == (44100, 2, 2, 768)
    assert r.readframes(768) == bytes([34]) * PCM_BYTES + bytes([45]) * PCM_BYTES + bytes([56]) * PCM_BYTES
print("44.1 kHz stereo WAV, sequence wrap/reorder/duplicates, gap stops and exact prefix PASS")

# The actual firmware starts each OUT session at sequence zero.
buf2 = io.BytesIO()
with wave.open(buf2, "wb") as w:
    r = Recorder(w, initial_sequence=0)
    r.push(parse(packet(1, 1)), 0)
    assert r.frames == 0
    r.push(parse(packet(0, 0)), 0.001)
    assert r.frames == 512
print("Armed receiver detects missing initial packet and handles initial reorder PASS")
