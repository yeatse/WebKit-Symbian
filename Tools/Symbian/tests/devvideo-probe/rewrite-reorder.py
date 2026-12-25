#!/usr/bin/env python3
"""Copies an Annex B H.264 stream, setting max_num_reorder_frames to 0 in
every SPS, so that a decoder honouring it outputs pictures in decoding order.

usage: rewrite-reorder.py <in.264> <out.264>

Handles the SPS x264 writes: no scaling matrices, no HRD parameters, and a
VUI that ends with bitstream_restriction.
"""
import sys


class Bits:
    def __init__(self, data):
        self.data, self.pos = data, 0

    def u(self, n):
        value = 0
        for _ in range(n):
            value = (value << 1) | ((self.data[self.pos >> 3] >> (7 - (self.pos & 7))) & 1)
            self.pos += 1
        return value

    def ue(self):
        zeros = 0
        while not self.u(1):
            zeros += 1
        return (1 << zeros) - 1 + self.u(zeros)

    def se(self):
        value = self.ue()
        return (value + 1) // 2 if value & 1 else -(value // 2)


def unescape(payload):
    out, zeros = bytearray(), 0
    for b in payload:
        if zeros >= 2 and b == 3:
            zeros = 0
            continue
        out.append(b)
        zeros = zeros + 1 if b == 0 else 0
    return bytes(out)


def escape(rbsp):
    out, zeros = bytearray(), 0
    for b in rbsp:
        if zeros >= 2 and b <= 3:
            out.append(3)
            zeros = 0
        out.append(b)
        zeros = zeros + 1 if b == 0 else 0
    return bytes(out)


def rewrite_sps(rbsp):
    r = Bits(rbsp)
    r.u(8)  # NAL header
    profile = r.u(8)
    r.u(16)
    r.ue()
    if profile in (100, 110, 122, 244, 44, 83, 86, 118, 128, 138, 139, 134, 135):
        if r.ue() == 3:
            r.u(1)
        r.ue(); r.ue(); r.u(1)
        if r.u(1):
            raise ValueError("scaling matrices")
    r.ue()
    poc_type = r.ue()
    if poc_type == 0:
        r.ue()
    elif poc_type == 1:
        r.u(1); r.se(); r.se()
        for _ in range(r.ue()):
            r.se()
    r.ue(); r.u(1); r.ue(); r.ue()
    if not r.u(1):
        r.u(1)
    r.u(1)
    if r.u(1):
        r.ue(); r.ue(); r.ue(); r.ue()
    if not r.u(1):
        raise ValueError("no VUI")
    if r.u(1) and r.u(8) == 255:
        r.u(32)
    if r.u(1):
        r.u(1)
    if r.u(1):
        r.u(4)
        if r.u(1):
            r.u(24)
    if r.u(1):
        r.ue(); r.ue()
    if r.u(1):
        r.u(65)
    if r.u(1) or r.u(1):
        raise ValueError("HRD parameters")
    r.u(1)
    if not r.u(1):
        raise ValueError("no bitstream restriction")
    r.u(1); r.ue(); r.ue(); r.ue(); r.ue()
    keep = r.pos
    r.ue()
    max_dec = r.ue()
    bits = "".join(format(b, "08b") for b in rbsp)[:keep]
    bits += "1"  # ue(0)
    length = (max_dec + 1).bit_length()
    bits += "0" * (length - 1) + format(max_dec + 1, "b")
    bits += "1"
    bits += "0" * (-len(bits) % 8)
    return bytes(int(bits[i:i + 8], 2) for i in range(0, len(bits), 8))


def main():
    data = open(sys.argv[1], "rb").read()
    starts = []
    i = 0
    while True:
        i = data.find(b"\x00\x00\x01", i)
        if i < 0:
            break
        starts.append(i + 3)
        i += 3
    out = bytearray(data[:starts[0]] if starts else data)
    for n, start in enumerate(starts):
        end = starts[n + 1] - 3 if n + 1 < len(starts) else len(data)
        while n + 1 < len(starts) and end > start and data[end - 1] == 0:
            end -= 1
        nal = data[start:end]
        if nal and nal[0] & 0x1f == 7:
            nal = escape(rewrite_sps(unescape(nal)))
        out += nal + data[end:starts[n + 1]] if n + 1 < len(starts) else nal + data[end:]
    open(sys.argv[2], "wb").write(out)


main()
