"""Upscale the game's dumped textures with Real-ESRGAN into the texture replacement folder.

    python tools/upscale_textures.py [--dumps DIR] [--out DIR] [--esrgan EXE] [--scale 4] [--max 2048]

Dumps (settings dump_textures = true) are named WxH_<key>_<format>.png; the replacement keeps the name, the port
finds it by the key and takes any size. Skipped: P8 textures (this game's lightmaps and shadow shapes, smooth
light that a model would only add noise to), the font sheets (the Turkish patch draws into them), textures a
built-in pack replaces (the packs folder, which the replacement folder would win over), and textures under 32
pixels. A texture is wrapped with its own opposite edges before upscaling and cut out after, so one that repeats
over a wall has no seam. Alpha is upscaled on its own as a grey image. Existing results are kept (--force
makes them again). Real-ESRGAN: realesrgan-ncnn-vulkan from github.com/xinntao/Real-ESRGAN, out\\realesrgan here.
Needs Pillow.
"""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile

from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RELEASE = os.path.join(ROOT, 'out', 'build', 'release')
# the five sizes of BankGothic in interfc\indy.mbf
FONT_KEYS = {'32e55458f7625521', 'cbea35c4c8d7f69c', '63a2aab7d65f6005', '60a1460f61441655', '430238607f2021d7'}
SKIP_FORMATS = {'P8'}
MIN_SIDE = 32


def parse(name):
    stem, ext = os.path.splitext(name)
    parts = stem.split('_')
    if ext.lower() != '.png' or len(parts) < 3 or 'x' not in parts[0]:
        return None
    return parts[1].lower(), parts[-1]


def wrap(img, pad):
    w, h = img.size
    big = Image.new(img.mode, (w + 2 * pad, h + 2 * pad))
    for dx in (-1, 0, 1):
        for dy in (-1, 0, 1):
            big.paste(img, (pad + dx * w, pad + dy * h))
    return big


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--dumps', default=os.path.join(RELEASE, 'textures', 'dumps'))
    ap.add_argument('--out', default=os.path.join(RELEASE, 'textures', 'replacement'))
    ap.add_argument('--esrgan', default=os.path.join(ROOT, 'out', 'realesrgan', 'realesrgan-ncnn-vulkan.exe'))
    ap.add_argument('--model', default='realesrgan-x4plus')
    ap.add_argument('--scale', type=int, default=4)
    ap.add_argument('--max', type=int, default=2048, help='longest side of a result')
    ap.add_argument('--force', action='store_true')
    ap.add_argument('--batch', type=int, default=200, help='textures per Real-ESRGAN run')
    a = ap.parse_args()
    if not os.path.isfile(a.esrgan):
        sys.exit('no Real-ESRGAN at ' + a.esrgan)
    os.makedirs(a.out, exist_ok=True)

    pack_keys = set()
    for pack in (os.path.join(ROOT, 'packs'), os.path.join(RELEASE, 'textures', 'packs')):
        for _, _, files in os.walk(pack):
            pack_keys.update(p[0] for p in map(parse, files) if p)

    todo, skipped = [], {}
    for name in sorted(os.listdir(a.dumps)):
        p = parse(name)
        if not p:
            continue
        key, fmt = p
        why = None
        if fmt in SKIP_FORMATS:
            why = fmt
        elif key in FONT_KEYS:
            why = 'font'
        elif key in pack_keys:
            why = 'pack'
        elif not a.force and os.path.exists(os.path.join(a.out, name)):
            why = 'done'
        else:
            with Image.open(os.path.join(a.dumps, name)) as im:
                if min(im.size) < MIN_SIDE:
                    why = 'small'
        if why:
            skipped[why] = skipped.get(why, 0) + 1
        else:
            todo.append(name)
    print('to upscale: %d; skipped: %s' % (len(todo), ', '.join('%s %d' % kv for kv in sorted(skipped.items()))))
    if not todo:
        return

    # in batches, the work files beside the results (a whole game is a few GB of them)
    for at in range(0, len(todo), a.batch):
        batch = todo[at:at + a.batch]
        upscale(a, batch)
        print('%d / %d' % (at + len(batch), len(todo)), flush=True)
    print('made %d in %s' % (len(todo), a.out))


def upscale(a, todo):
    tmp = tempfile.mkdtemp(prefix='upscale_', dir=os.path.dirname(os.path.abspath(a.out)))
    try:
        src, dst = os.path.join(tmp, 'in'), os.path.join(tmp, 'out')
        os.makedirs(src)
        os.makedirs(dst)
        info = {}
        for name in todo:
            im = Image.open(os.path.join(a.dumps, name)).convert('RGBA')
            pad = max(4, min(im.size) // 16)
            alpha = im.getchannel('A')
            has_alpha = alpha.getextrema()[0] < 255
            stem = os.path.splitext(name)[0]
            wrap(im.convert('RGB'), pad).save(os.path.join(src, stem + '.png'))
            if has_alpha:
                wrap(Image.merge('RGB', (alpha, alpha, alpha)), pad).save(os.path.join(src, stem + '.a.png'))
            info[name] = (im.size, pad, has_alpha)
        subprocess.run([a.esrgan, '-i', src, '-o', dst, '-n', a.model, '-s', str(a.scale), '-f', 'png'],
                       check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        for name in todo:
            (w, h), pad, has_alpha = info[name]
            stem = os.path.splitext(name)[0]
            s = a.scale
            box = (pad * s, pad * s, (pad + w) * s, (pad + h) * s)
            rgb = Image.open(os.path.join(dst, stem + '.png')).convert('RGB').crop(box)
            if has_alpha:
                al = Image.open(os.path.join(dst, stem + '.a.png')).convert('L').crop(box)
                rgb.putalpha(al)
            if max(rgb.size) > a.max:
                f = a.max / max(rgb.size)
                rgb = rgb.resize((max(1, round(rgb.width * f)), max(1, round(rgb.height * f))), Image.LANCZOS)
            rgb.save(os.path.join(a.out, name))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

if __name__ == '__main__':
    main()
