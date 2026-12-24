#!/usr/bin/env python3
"""Writes the short test files in tests/fixtures. Needs ffmpeg; the results are in the repo, so tests do not."""
import math
import os
import struct
import subprocess
import zlib

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "fixtures")
os.makedirs(OUT, exist_ok=True)


def path(name):
    return os.path.join(OUT, name)


def png(size, rgb):
    rows = b"".join(b"\0" + bytes(rgb) * size for _ in range(size))

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    head = struct.pack(">IIBBBBB", size, size, 8, 2, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", head) + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b"")


def ffmpeg(*args):
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-fflags", "+bitexact", *args], check=True)


def silence(name, codec, *extra, seconds="0.5", rate="44100"):
    tags = {"title": "Žluté světlo", "artist": "Kabinet 9", "album": "Noční směna", "album_artist": "Kabinet 9", "track": "3/12", "disc": "2/2", "date": "2019-04-05"}
    meta = [x for k, v in tags.items() for x in ("-metadata", f"{k}={v}")]
    ffmpeg("-f", "lavfi", "-i", f"anullsrc=r={rate}:cl=stereo", "-t", seconds, "-c:a", codec, *meta, *extra, path(name))


def id3v2(frames):
    """ID3v2.3 tag from raw frames: {id: (encoding byte, bytes)}"""
    body = b"".join(k.encode() + struct.pack(">IH", len(v) + 1, 0) + bytes([enc]) + v for k, (enc, v) in frames.items())
    n = len(body)
    return b"ID3\x03\0\0" + bytes([(n >> 21) & 127, (n >> 14) & 127, (n >> 7) & 127, n & 127]) + body


def wav(name, rate, samples):
    data = b"".join(struct.pack("<hh", s, s) for s in samples)
    with open(path(name), "wb") as f:
        f.write(b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 1, 2, rate, rate * 4, 4, 16) + b"data" + struct.pack("<I", len(data)) + data)


def ape(name):
    """Monkey's Audio: no free encoder in ffmpeg, but a silent frame is only a header with a flag."""
    rate, blocks = 44100, 22050
    frame = struct.pack("<II", 0x80000000, 3) + b"\0" * 32
    descriptor = b"MAC " + struct.pack("<HHIIIIIII", 3990, 0, 52, 24, 4, 0, len(frame), 0, 0) + b"\0" * 16
    header = struct.pack("<HHIIIHHI", 2000, 32, 73728, blocks, 1, 16, 2, rate)
    items = {"Title": "Žluté světlo", "Artist": "Kabinet 9", "Album": "Noční směna", "Album Artist": "Kabinet 9", "Track": "3/12", "Disc": "2/2", "Year": "2019"}
    body = b"".join(struct.pack("<II", len(v.encode()), 0) + k.encode() + b"\0" + v.encode() for k, v in items.items())

    def mark(flags):
        return b"APETAGEX" + struct.pack("<IIII", 2000, len(body) + 32, len(items), flags) + b"\0" * 8

    with open(path(name), "wb") as f:
        f.write(descriptor + header + struct.pack("<I", 52 + 24 + 4) + frame + mark(0xA0000000) + body + mark(0x80000000))


silence("full.mp3", "libmp3lame", "-b:a", "64k", "-id3v2_version", "3")
silence("full.flac", "flac", "-metadata", "replaygain_track_gain=-7.50 dB", "-metadata", "replaygain_track_peak=0.98", "-metadata", "replaygain_album_gain=-6.25 dB")
silence("aac.m4a", "aac", "-b:a", "48k")
silence("alac.m4a", "alac")
silence("full.ogg", "libvorbis")
silence("full.opus", "libopus", "-b:a", "32k", rate="48000")
silence("full.wav", "pcm_s16le", rate="8000")
silence("full.aiff", "pcm_s16be", "-write_id3v2", "1", rate="8000")
silence("full.wma", "wmav2", "-b:a", "48k")
silence("full.wv", "wavpack")
ape("full.ape")

# embedded picture
with open(path("cover.png"), "wb") as f:
    f.write(png(500, (61, 220, 151)))
ffmpeg("-i", path("full.mp3"), "-i", path("cover.png"), "-map", "0:a", "-map", "1:v", "-c", "copy", "-disposition:v", "attached_pic",
       "-metadata:s:v", "comment=Cover (front)", "-id3v2_version", "3", path("cover.mp3"))

# bare MP3 frames for hand-made tags
ffmpeg("-f", "lavfi", "-i", "anullsrc=r=44100:cl=stereo", "-t", "0.3", "-c:a", "libmp3lame", "-b:a", "64k", "-write_id3v1", "0", "-id3v2_version", "0", "-f", "mp3", path("untagged.mp3"))
with open(path("untagged.mp3"), "rb") as f:
    frames = f.read()
with open(path("cp1250.mp3"), "wb") as f:
    f.write(id3v2({"TIT2": (0, "Růžový šál".encode("cp1250")), "TPE1": (0, "Řeka".encode("cp1250")), "TALB": (0, "Příště".encode("cp1250"))}) + frames)
with open(path("cp1250-v1.mp3"), "wb") as f:
    f.write(frames + b"TAG" + "Růžový šál".encode("cp1250").ljust(30, b"\0") + "Řeka".encode("cp1250").ljust(30, b"\0") + "Příště".encode("cp1250").ljust(30, b"\0") + b"2003" + b"\0" * 29 + b"\x07" + b"\xff")
with open(path("broken.mp3"), "wb") as f:
    f.write(b"this is no music at all\n" * 40)

# one tone cut in two: the join must not be audible
def tone(rate, start, count):
    return [int(12000 * math.sin(2 * math.pi * 441 * (start + i) / rate)) for i in range(count)]


for rate, name in ((48000, "48"), (44100, "44")):
    n = rate * 6 // 10
    wav(f"part{name}-1.wav", rate, tone(rate, 0, n))
    wav(f"part{name}-2.wav", rate, tone(rate, n, n))
    for i in (1, 2):
        ffmpeg("-i", path(f"part{name}-{i}.wav"), "-c:a", "flac", path(f"part{name}-{i}.flac"))
        if name == "44":
            ffmpeg("-i", path(f"part{name}-{i}.wav"), "-c:a", "libmp3lame", "-b:a", "192k", path(f"part{name}-{i}.mp3"))
        os.remove(path(f"part{name}-{i}.wav"))
