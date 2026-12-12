"""Every texture in the game's level archives (pak\\*.pak), saved as the port's texture dumps would name them.

    python tools/extract_pak_textures.py [--game ISO_OR_FOLDER] [--out DIR] [--only PATTERN] [--list]

Then tools/upscale_textures.py --dumps DIR makes replacements of them without playing the game through.

A pak is a run of resources, each with a header: u32 1, u32 its own offset in the file, u32 its size, u32 size,
u32 0, u32 name length, the name ("textures\\levels\\...\\croccity.mtx"); the next one starts at offset + size. In
a .mtx resource each texture is: name fields, then u32 width, u32 height, 0, 0, u32 level 0 size, u32 8, u32
format (0x41 DXT1, 0x45 DXT5), u32 1, the level 0 data, its mipmaps. The port keys a texture by the SDK Hash of
its level 0 bytes seeded with the Hash of {Xbox format, width, height} (gpu/texturedumper.cpp Key); DXT1 is
Xbox format 0x0C, DXT5 0x0F. Checked against the game's own dumps of level 1.

The game is the Xbox disc image (xiso) or a folder with its files; the default is game_path in settings.toml.
"""
import argparse
import array
import fnmatch
import io
import mmap
import os
import re
import struct
import sys

from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RELEASE = os.path.join(ROOT, 'out', 'build', 'release')
FORMATS = {0x41: (0x0C, 'DXT1'), 0x45: (0x0F, 'DXT5')}

# ---- the port's texture key (sdk runtime/gpu/shaders.cpp Hash)
M = (1 << 64) - 1
K0, K1 = 0x9E3779B97F4A7C15, 0xE7037ED1A0B428DB


def _mix(a, b):
    r = a * b
    return (r & M) ^ (r >> 64)


def sdk_hash(b, h=1469598103934665603):
    n = len(b)
    seed = h ^ K0
    full = n // 16 * 16
    if full:
        q = array.array('Q')
        q.frombytes(bytes(b[:full]))
        for i in range(0, len(q), 2):
            seed = _mix(q[i] ^ K1, q[i + 1] ^ seed)
    r = n - full
    if r:
        if r >= 8:
            x = struct.unpack_from('<Q', b, full)[0]
            y = struct.unpack_from('<Q', b, n - 8)[0]
        else:
            x = int.from_bytes(bytes(b[full:n]), 'little')
            y = 0
        seed = _mix(x ^ K1, y ^ seed ^ r)
    return _mix(seed ^ K0, n ^ K1)


def texture_key(xbox_format, w, h, data):
    k = sdk_hash(data, sdk_hash(struct.pack('<3I', xbox_format, w, h)))
    return k or 1


# ---- the game's files
def xiso_files(m):
    """{lower case path: (offset, size)} of an Xbox disc image"""
    base = None
    for at in (0x10000, 0x18300000 + 0x10000, 0xFDA0000 + 0x10000, 0x2080000 + 0x10000):
        if m[at:at + 20] == b'MICROSOFT*XBOX*MEDIA':
            base = at - 0x10000
            break
    if base is None:
        sys.exit('not an Xbox disc image')
    root, _ = struct.unpack_from('<II', m, base + 0x10000 + 20)
    files = {}

    def walk(sector, path):
        stack = [0]
        while stack:
            p = base + sector * 2048 + stack.pop()
            left, right, start, size, attr, nl = struct.unpack_from('<HHIIBB', m, p)
            if left == 0xFFFF:
                continue
            name = path + m[p + 14:p + 14 + nl].decode('latin-1')
            if attr & 0x10:
                walk(start, name + '\\')
            else:
                files[name.lower()] = (base + start * 2048, size)
            if left:
                stack.append(left * 4)
            if right:
                stack.append(right * 4)

    walk(root, '')
    return files


def self_offsets(d, start, length):
    """positions in d[start:start+length] where a u32 holds its own offset minus 4 (a resource header)"""
    hits = []
    for a in range(4):
        s = start + a
        n = (min(len(d), start + length) - s) // 4
        if n <= 0:
            continue
        arr = array.array('I')
        arr.frombytes(d[s:s + 4 * n])
        for k, v in enumerate(arr):
            if v == s + 4 * k - 4:
                hits.append(v)
    return sorted(hits)


def resources(d):
    """(offset, size, name) of the resources in a pak"""
    out, p, window = [], 0, 1 << 22
    while p < len(d):
        hits = [h for h in self_offsets(d, p, window) if h >= p]
        if not hits:
            p += window
            continue
        p = hits[0]
        while p + 24 <= len(d):
            one, off, s1, s2, zero, nl = struct.unpack_from('<6I', d, p)
            if one != 1 or off != p or not 0 < nl < 260 or s1 < 24 + nl or p + s1 > len(d):
                break
            out.append((p, s1, bytes(d[p + 24:p + 24 + nl]).decode('latin-1')))
            p += s1
        else:
            break
        p += 1
    return out


def textures(d, res):
    for p, s1, name in res:
        if not name.lower().endswith('.mtx'):
            continue
        end, q = p + s1, p + 24 + len(name)
        while q + 32 <= end:
            w, h, z0, z1, size, eight, fmt, one = struct.unpack_from('<8I', d, q)
            if (eight == 8 and one == 1 and fmt in FORMATS and z0 == 0 and z1 == 0 and 0 < w <= 4096
                    and 0 < h <= 4096 and not w & (w - 1) and not h & (h - 1)
                    and size == max(1, w // 4) * max(1, h // 4) * (8 if fmt == 0x41 else 16)):
                yield name, w, h, fmt, q + 32, size
                q += 32 + size
            else:
                q += 1


def decode(fmt, w, h, data):
    four = b'DXT1' if fmt == 0x41 else b'DXT5'
    head = struct.pack('<4s7I44x2I4s20x4I4x', b'DDS ', 124, 0x1007, h, w, len(data), 0, 1, 32, 4, four,
                       0x1000, 0, 0, 0)
    return Image.open(io.BytesIO(head + bytes(data))).convert('RGBA')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--game', help='the disc image or game folder (default: game_path in settings.toml)')
    ap.add_argument('--out', default=os.path.join(RELEASE, 'textures', 'extracted'))
    ap.add_argument('--only', default='*', help='paks to read, as a pattern: "res_m01*"')
    ap.add_argument('--list', action='store_true', help='count only, save nothing')
    a = ap.parse_args()
    game = a.game
    if not game:
        t = open(os.path.join(RELEASE, 'settings.toml'), encoding='utf-8').read()
        game = re.search(r'^game_path\s*=\s*"(.*)"', t, re.M).group(1).replace('\\\\', '\\')

    if os.path.isdir(game):
        pakdir = os.path.join(game, 'pak')
        paks = {('pak\\' + f).lower(): os.path.join(pakdir, f) for f in os.listdir(pakdir)}
        src = None
    else:
        fh = open(game, 'rb')
        src = mmap.mmap(fh.fileno(), 0, access=mmap.ACCESS_READ)
        paks = {k: v for k, v in xiso_files(src).items() if k.startswith('pak\\')}
    names = sorted(k for k in paks if k.endswith('.pak') and fnmatch.fnmatch(k[4:], a.only.lower()))
    if not a.list:
        os.makedirs(a.out, exist_ok=True)
    have = {f.split('_')[1] for f in os.listdir(a.out)} if os.path.isdir(a.out) else set()
    seen, total, saved = set(), 0, 0
    for n in names:
        if src is None:
            d = memoryview(open(paks[n], 'rb').read())
        else:
            off, size = paks[n]
            d = memoryview(src)[off:off + size]
        new = 0
        for name, w, h, fmt, at, size in textures(d, resources(d)):
            total += 1
            xf, fname = FORMATS[fmt]
            k = '%016x' % texture_key(xf, w, h, d[at:at + size])
            if k in seen:
                continue
            seen.add(k)
            new += 1
            if a.list or k in have:
                continue
            decode(fmt, w, h, d[at:at + size]).save(os.path.join(a.out, '%dx%d_%s_%s.png' % (w, h, k, fname)))
            saved += 1
        print('%-36s %5d new' % (n, new), flush=True)
        d.release()
    print('textures %d, different %d, saved %d into %s' % (total, len(seen), saved, a.out))


if __name__ == '__main__':
    main()
