#!/usr/bin/env python3
"""Record STREAMER-OUT VBAN, exactly 44.1 kHz stereo PCM16, on a computer."""
import argparse
import socket
import struct
import time
import wave
from pathlib import Path

RATE = 44100
FRAMES = 256
PCM_BYTES = FRAMES * 4
HEADER = 28
PORT = 6980
STREAM = b"STREAMER-OUT".ljust(16, b"\0")
REORDER = 8
GAP_SEC = 0.25
IDLE_SEC = 2.0
MAX_PCM = (0xFFFFFFFF - 36) // PCM_BYTES * PCM_BYTES


def parse(data):
    if (len(data) != HEADER + PCM_BYTES or data[:8] != b"VBAN\x10\xff\x01\x01"
            or data[8:24] != STREAM):
        return None
    return struct.unpack_from("<I", data, 24)[0], data[HEADER:]


class Recorder:
    """Preserve exact contiguous PCM; never substitute missing audio."""
    def __init__(self, wav, initial_sequence=None):
        self.wav = wav
        wav.setparams((2, 2, RATE, 0, "NONE", "not compressed"))
        self.expected = initial_sequence
        self.pending = {}
        self.gap_since = None
        self.last = None
        self.frames = 0

    def push(self, packet, now):
        seq, pcm = packet
        if self.expected is None:
            self.expected = seq
        delta = (seq - self.expected) & 0xFFFFFFFF
        if delta >= 0x80000000 or seq in self.pending:
            return
        if delta >= REORDER:
            raise RuntimeError(f"Missing VBAN packet {self.expected}; interrupted")
        self.pending[seq] = pcm
        self.last = now
        before = self.expected
        while self.expected in self.pending:
            if (self.frames + FRAMES) * 4 > MAX_PCM:
                raise RuntimeError("WAV size limit reached")
            self.wav.writeframesraw(self.pending.pop(self.expected))
            self.frames += FRAMES
            self.expected = (self.expected + 1) & 0xFFFFFFFF
        if not self.pending:
            self.gap_since = None
        elif self.gap_since is None or self.expected != before:
            self.gap_since = now

    def poll(self, now):
        if self.gap_since is not None and now - self.gap_since >= GAP_SEC:
            raise RuntimeError(f"Missing VBAN packet {self.expected}; interrupted")
        if self.last is not None and now - self.last >= IDLE_SEC:
            raise RuntimeError("Sender stopped or disconnected")


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("output", type=Path, help="new WAV file (will not overwrite)")
    ap.add_argument("--source", default="192.168.4.1", help="FM1 IPv4 address")
    ap.add_argument("--bind", default="0.0.0.0", help="local IPv4 address")
    args = ap.parse_args()
    if args.output.exists():
        ap.error("output already exists")
    output = args.output
    f = wav = rec = None
    reason = "Stopped"
    try:
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
            sock.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 262144)
            sock.bind((args.bind, PORT))
            sock.settimeout(0.1)
            print(f"Waiting for 44.1 kHz stereo STREAMER-OUT from {args.source}; Ctrl+C to finish.", flush=True)
            while True:
                now = time.monotonic()
                if rec:
                    rec.poll(now)
                try:
                    data, peer = sock.recvfrom(2048)
                except socket.timeout:
                    continue
                if peer[0] != args.source:
                    continue
                packet = parse(data)
                if packet is None:
                    continue
                if rec is None:
                    f = output.open("xb")
                    wav = wave.open(f, "wb")
                    rec = Recorder(wav, initial_sequence=0)
                    print("Recording", flush=True)
                rec.push(packet, time.monotonic())
    except KeyboardInterrupt:
        if rec and rec.pending:
            reason = "Stopped with missing packet; contiguous prefix only"
        else:
            reason = "Recording stopped"
    except (OSError, RuntimeError) as exc:
        reason = str(exc)
    finally:
        try:
            if wav is not None:
                wav.close()
        finally:
            if f is not None:
                f.close()
    print(reason)
    if rec is not None:
        print(f"{rec.frames/RATE:.3f} s written to {output}; no fabricated audio.")
    return 0 if reason == "Recording stopped" and rec else 1


if __name__ == "__main__":
    raise SystemExit(main())
