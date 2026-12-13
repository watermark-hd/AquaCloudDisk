#!/usr/bin/env python3
"""src/app/AquaCloudDisk.icns を作る（Apple silicon Mac 側で実行）: python3 tools/make_icon.py

今の iconutil は Tiger が読める古い形式（is32 など）を書き出せないため、自前で組み立てる。
"""
import os, struct, subprocess, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))


def rle(b):
    """icns の 24 ビット画像用の圧縮（3 バイト以上の連続だけをまとめる）"""
    out, i, lit = bytearray(), 0, bytearray()

    def flush():
        while lit:
            part = lit[:128]
            out.append(len(part) - 1)
            out.extend(part)
            del lit[:128]

    while i < len(b):
        n = 1
        while i + n < len(b) and n < 130 and b[i + n] == b[i]:
            n += 1
        if n >= 3:
            flush()
            out += bytes((n + 125, b[i]))
            i += n
        else:
            lit.append(b[i])
            i += 1
    flush()
    return bytes(out)


def chunk(kind, data):
    return kind + struct.pack(">I", len(data) + 8) + data


with tempfile.TemporaryDirectory() as d:
    subprocess.run(["swift", os.path.join(HERE, "draw_icon.swift"), d], check=True)
    body = b""
    for n, rgb, mask in ((16, b"is32", b"s8mk"), (32, b"il32", b"l8mk"), (48, b"ih32", b"h8mk"), (128, b"it32", b"t8mk")):
        raw = open(f"{d}/icon_{n}.rgba", "rb").read()
        head = b"\0\0\0\0" if n == 128 else b""
        body += chunk(rgb, head + b"".join(rle(raw[k::4]) for k in range(3))) + chunk(mask, raw[3::4])
    png = open(f"{d}/icon_256.png", "rb").read()
    body += chunk(b"ic08", png)  # Leopard 以降用。Tiger は無視する
    open(os.path.join(HERE, "../src/app/AquaCloudDisk.icns"), "wb").write(chunk(b"icns", body))
    for n in (16, 32, 48, 64, 128, 256):  # 64 と 256 は App Console 用
        os.replace(f"{d}/icon_{n}.png", os.path.join(HERE, f"../art/icon_{n}.png"))
