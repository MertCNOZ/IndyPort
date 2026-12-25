"""Checks a sound dump (XBE_AUDIO_DUMP, 48 kHz float WAV, stereo or 5.1): per half second the level, each channel's level, peak, clipped samples,
silent stretches inside sound and sample to sample jumps that sound as clicks.

Usage: python tools/audio_check.py out/audio.wav
"""
import array
import math
import struct
import sys


def main():
    data = open(sys.argv[1], "rb").read()
    rate = struct.unpack_from("<I", data, 24)[0]
    channels = struct.unpack_from("<H", data, 22)[0]
    names = ["L", "R", "C", "LFE", "BL", "BR"][:channels]
    at = data.find(b"data") + 8
    samples = array.array("f")
    samples.frombytes(data[at:at + (len(data) - at) // (4 * channels) * (4 * channels)])
    frames = len(samples) // channels
    print(f"{frames / rate:.1f} s at {rate} Hz, {channels} channels")
    block = rate // 2
    for start in range(0, frames - block + 1, block):
        s = samples[start * channels:(start + block) * channels]
        peak = max(abs(v) for v in s)
        rms = math.sqrt(sum(v * v for v in s) / len(s))
        clipped = sum(1 for v in s if abs(v) >= 1.0)
        # a click: a jump between neighbours far above the block's usual step
        steps = [abs(s[i] - s[i - channels]) for i in range(channels, len(s))]
        mean_step = sum(steps) / len(steps) or 1e-9
        clicks = sum(1 for d in steps if d > 0.25 and d > mean_step * 40)
        # holes: runs of 5+ ms of exact zeros while the block has sound
        holes, run = 0, 0
        for i in range(0, len(s), channels):
            if not any(s[i:i + channels]):
                run += 1
            else:
                if run >= rate // 200 and rms > 0.01:
                    holes += 1
                run = 0
        levels = " ".join(f"{n} {math.sqrt(sum(v * v for v in s[c::channels]) / block):.3f}" for c, n in enumerate(names))
        flag = " CLIP" * (clipped > 0) + " CLICKS" * (clicks > 2) + " HOLES" * (holes > 0)
        print(f"{start / rate:6.1f}s rms {rms:.3f} ({levels}) peak {peak:.2f} clipped {clipped} "
              f"clicks {clicks} holes {holes}{flag}")


if __name__ == "__main__":
    main()
