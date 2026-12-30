#!/usr/bin/env python3
"""Όλες οι εικόνες του plugin: καρέ των controls, φόντα των σελίδων S88, πάνελ του Mac (panel.png, panel.json, s88.json).
Τα σχέδια των controls είναι από το graphics.py της CreativeCave (maschine-vst-soho-101, AGPL-3.0).  python3 tools/make_art.py"""
import json, random
from functools import lru_cache
from math import sin, cos, radians
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont, ImageFilter

ROOT = Path(__file__).resolve().parent.parent
OUT, SRC = ROOT / 'Art', ROOT / 'Art' / 'source'
S, INK, SILVER, CREAM = 3, '#19191c', '#c5c6c8', '#f4f0e2'
params = {p['key']: p for p in json.loads((ROOT / 'Data' / 'params.json').read_text())['params']}

def xy(*v): return tuple(round(i * S) for i in v)
def rect(d, x, y, w, h, c, r=0, outline=None, lw=1): d.rounded_rectangle(xy(x, y, x + w, y + h), round(S * r), fill=c, outline=outline, width=round(S * lw))
def line(d, x, y, u, v, c, w=1): d.line(xy(x, y, u, v), fill=c, width=round(S * w))
def disk(d, x, y, r, c): d.ellipse(xy(x - r, y - r, x + r, y + r), fill=c)
def grey(n): return (n, n, n + 2)
@lru_cache(None)
def font(n): return ImageFont.truetype(str(SRC / 'Jost-600-Semi.ttf'), int(n * S))
def text(d, x, y, t, n=15, c=INK, w=110, anchor='mm'):
    while font(n).getlength(t) > w * S: n -= .25
    d.text(xy(x, y), t, font=font(n), anchor=anchor, fill=c)
def led(d, x, y, on):
    disk(d, x, y, 6, '#717171'); disk(d, x, y - .5, 5.5, '#161417')
    disk(d, x, y, 4.6, '#ac1000' if on else '#421a19'); disk(d, x, y, 3.8, '#ff330e' if on else '#65191a')
    disk(d, x, y, 2.4, '#ffad79' if on else '#551718'); disk(d, x - 1, y - 1, 1.3, '#fff6df' if on else '#ac6254')
def position(a, r):
    a = radians(a); return (55 + r * sin(a), 61 - r * cos(a))

def frame(kind, k):
    im = Image.new('RGBA', xy(110, 124)); d = ImageDraw.Draw(im)
    if kind == 'slider':
        rect(d, 49, 5, 12, 114, '#999a9a', 4); rect(d, 49, 4, 12, 114, '#0e0e10', 4)
        for j in range(11):
            y = 108 - j * 9; w = 19 if j % 5 == 0 else 11
            for side in [-1, 1]: line(d, 55 + side * 11, y, 55 + side * (11 + w), y, '#e1e2e4', 1.2)
        y = 108 - 90 * k / 63
        rect(d, 39, y - 10, 34, 27, '#252629', 3); rect(d, 38, y - 13, 34, 26, '#09090a', 2)
        for j in range(23): rect(d, 39, y - 12 + j, 32, 1, grey(int(26 + 50 * (1 - j / 23) ** 2)))
        line(d, 40, y - 11, 70, y - 11, '#767679'); rect(d, 39, y - 1.6, 32, 3.2, '#f8f6e8')
    elif kind == 'switch':
        on = k >= 32
        led(d, 55, 33, on)
        rect(d, 26, 52, 58, 40, '#151517', 5); rect(d, 29, 55, 52, 35, '#9b907e', 4)
        rect(d, 29, 55, 52, 33 if on else 29, '#e3dac6' if on else '#f7f0db', 4)
        line(d, 32, 56, 78, 56, 'white')
    elif kind == 'patch':
        rect(d, 8, 21, 94, 83, '#dcdde0', 4); rect(d, 8, 20, 94, 83, '#414143', 4)
        rect(d, 10, 22, 90, 79, '#151415', 3); rect(d, 14, 26, 82, 46, '#370e0b', 2)
        text(d, 55, 47, str(round(k * 55 / 63)).zfill(2), 35, '#ff5738')
        for x in [16, 57]:
            rect(d, x, 77, 37, 19, '#958b78', 2); rect(d, x, 76, 37, 17, '#f1e4c9', 2)
            s = -1 if x == 16 else 1
            d.polygon([xy(x + 18 + 4 * s, 84), xy(x + 18 - 3 * s, 80), xy(x + 18 - 3 * s, 88)], fill=INK)
    else:
        for a in range(-150, 151, 15):
            major = a % 30 == 0
            line(d, *position(a, 39), *position(a, 51 if major else 45), SILVER, 2.2 if major else 1.2)
        shadow = Image.new('RGBA', im.size); disk(ImageDraw.Draw(shadow), 57, 68, 35, (0, 0, 0, 157))
        im.alpha_composite(shadow.filter(ImageFilter.GaussianBlur(3 * S)))
        disk(d, 55, 62, 36, '#111113')
        for a in range(0, 360, 6): line(d, *position(a, 30), *position(a, 35.6), grey(int(52 + 22 * cos(radians(a + 45)))), 1.5)
        disk(d, 55, 61, 32, '#0b0a0b'); disk(d, 55, 60, 31, '#646365'); disk(d, 55, 61, 30.5, '#161517')
        for r in range(89, 0, -1): disk(d, 55 - (1 - r / 90) * 6, 61 - (1 - r / 90) * 9, r / 3, grey(35 + int((90 - r) * .4)))
        a = -150 + k * 300 / 63
        line(d, *position(a, 9), *position(a, 33), '#f8f6ea', 3.3)
        text(d, 55, 112, '•', 12)
    return im.resize((110, 124), Image.Resampling.LANCZOS)

SLIDERS = {'vco_mod', 'pulse_width', 'pulse_level', 'saw_level', 'sub_level', 'noise_level', 'vcf_freq', 'vcf_res', 'vcf_env', 'vcf_mod', 'vcf_kybd',
           'attack', 'decay', 'sustain', 'release', 'lfo_rate', 'portamento', 'velocity', 'bend_vco', 'bend_vcf', 'bend_lfo', 'mod_wheel',
           'drive', 'tri_level', 'fm_amount'}
def kind(k):
    if k == 'preset': return 'patch'
    if k in SLIDERS: return 'slider'
    if k == 'load' or len(params[k].get('options', [])) == 2: return 'switch'
    return 'dial'

# ---------------- σελίδες S88 ----------------
PAGES = [('PLAY', 'PORTAMENTO   /   RESPONSE', ['preset', 'volume', 'tune', 'transpose', 'porta_mode', 'portamento', 'velocity', 'quality']),
         ('OSCILLATOR', 'SOURCE MIXER', ['range', 'vco_mod', 'pulse_width', 'pwm_source', 'pulse_level', 'saw_level', 'sub_level', 'sub_mode']),
         ('FILTER', 'TRACKING   /   VCA', ['vcf_freq', 'vcf_res', 'vcf_env', 'vcf_mod', 'vcf_kybd', 'noise_level', 'vca_mode', 'env_trigger']),
         ('ENVELOPE', 'MODULATOR', ['attack', 'decay', 'sustain', 'release', 'lfo_rate', 'lfo_wave', 'lfo_sync', 'lfo_div']),
         ('CIRCUIT BENT', 'FILTER FM   /   LFO', ['mods', 'drive', 'tri_level', 'pwm_mod_source', 'fm_source', 'fm_amount', 'lfo_range', 'lfo_trig']),
         ('PERFORMANCE', 'MODULATION   /   OUTPUT', ['bend_vco', 'bend_vcf', 'bend_lfo', 'pitch', 'mod_wheel', 'hold', 'pan', 'output']),
         ('ARPEGGIO', 'SEQUENCER', ['arp', 'hold', 'clock', 'lfo_rate', 'load', 'rest', 'legato', 'play'])]
S88_NAMES = {'pitch': 'BENDER', 'hold': 'PEDAL'}

def background(page, side):
    im = Image.new('RGB', xy(480, 237)); d = ImageDraw.Draw(im); rng = random.Random(72 + page * 2 + side)
    for y in range(im.height):
        g = int(62 + 5 * cos(y / 123) + rng.uniform(-2.2, 2.2)); d.line((0, y, im.width, y), fill=(g, g + 1, g + 4))
    title, head, row = PAGES[page]
    rect(d, 0, 0, 480, 33, '#97999e'); line(d, 0, 33, 480, 33, '#efeff0')
    if side == 0:
        text(d, 20, 15, 'SOHO-101', 24, INK, 148, 'lm'); text(d, 461, 16, title, 16, INK, 280, 'rm')
    else:
        text(d, 18, 16, head, 16, INK, 325, 'lm')
        for j in range(len(PAGES)): rect(d, 357 + 15 * j, 13, 10, 6, '#ff4829' if j == page else '#57585a', 1)
    d.rounded_rectangle(xy(4, 38, 476, 193), radius=18, outline='#c8c9ca', width=3)
    for i in range(4):
        k = row[i + 4 * side]
        name = 'HOLD' if (page == 6 and k == 'hold') else S88_NAMES.get(k, params[k]['name'])
        text(d, 60 + i * 120, 55, name, 15, '#fcfcf6', 102)
        if i < 3: line(d, 120 + i * 120, 39, 120 + i * 120, 192, '#bdbdc0', .8)
    line(d, 5, 66, 475, 66, '#bdbdc0', .8)
    rect(d, 0, 196, 480, 41, '#242528')
    for i in range(4):
        rect(d, 5 + i * 120, 201, 110, 32, '#555052', 3); rect(d, 6 + i * 120, 202, 108, 30, '#292a2c', 3)
    return im.resize((480, 237), Image.Resampling.LANCZOS)

# ---------------- πάνελ του Mac ----------------
W, H, CW = 1760, 970, 128
cells, buttons = [], []

def panel():
    im = Image.new('RGB', xy(W, H), '#404145'); d = ImageDraw.Draw(im)
    rect(d, 0, 0, W, 92, '#97999e'); line(d, 0, 92, W, 92, '#efeff0', 2)
    text(d, 30, 46, 'SOHO-101', 46, INK, 300, 'lm'); text(d, 262, 50, 'PRISMA AUDIO', 15, '#2c2c30', 200, 'lm')
    text(d, 1262, 26, 'QUALITY', 13, INK)

    def box(x0, x1, y, title, h=210):
        rect(d, x0, y, x1 - x0, h, None, 12, '#c8c9ca', 2)
        text(d, x0 + 14, y + 16, title, 17, CREAM, 300, 'lm'); line(d, x0 + 6, y + 31, x1 - 6, y + 31, '#8b8c90')

    def section(x, y, title, keys):
        w = CW * len(keys)
        box(x, x + w, y, title)
        for i, k in enumerate(keys):
            cx, top = x + CW * i + CW // 2, y + 28
            text(d, cx, top + 12, 'PITCH' if k == 'pitch' else 'PEDAL' if k == 'hold' else params[k]['name'], 16, CREAM, 120)
            rect(d, cx - 55, top + 154, 110, 26, '#292a2c', 4, '#555052')
            cells.append(dict(key=k, x=cx, y=top, kind='bender' if k == 'pitch' else kind(k)))
            if i: line(d, x + CW * i, y + 36, x + CW * i, y + 202, '#55565a')
        return x + w + 12

    def row(y, sections):
        total = sum(CW * len(k) for _, k in sections) + 12 * (len(sections) - 1)
        x, extra = 24, (W - 48 - total) / max(1, len(sections) - 1)
        for title, keys in sections: x = int(section(x, y, title, keys) + extra)

    row(104, [('MODULATOR', ['lfo_rate', 'lfo_wave', 'lfo_sync', 'lfo_div']),
              ('VCO', ['range', 'vco_mod', 'pulse_width', 'pwm_source']),
              ('SOURCE MIXER', ['pulse_level', 'saw_level', 'sub_level', 'sub_mode', 'noise_level'])])
    row(318, [('VCF', ['vcf_freq', 'vcf_res', 'vcf_env', 'vcf_mod', 'vcf_kybd']), ('VCA', ['vca_mode', 'volume']),
              ('ENVELOPE', ['attack', 'decay', 'sustain', 'release', 'env_trigger'])])
    row(532, [('CONTROLLER', ['tune', 'transpose', 'porta_mode', 'portamento']),
              ('BENDER', ['bend_vco', 'bend_vcf', 'bend_lfo', 'pitch', 'mod_wheel']),
              ('OUTPUT', ['velocity', 'hold', 'pan', 'output'])])
    end = section(24, 746, 'CIRCUIT BENT', ['mods', 'drive', 'tri_level', 'pwm_mod_source', 'fm_source', 'fm_amount', 'lfo_range', 'lfo_trig'])

    x0, x1 = end, end + 290
    box(x0, x1, 746, 'ARPEGGIO')
    for i, (label, key, value) in enumerate([('UP', 'arp', 1), ('U&D', 'arp', 2), ('DOWN', 'arp', 3), ('HOLD', 'hold', 1)]):
        cx = x0 + 40 + i * 70
        text(d, cx, 796, label, 15, CREAM); buttons.append(dict(key=key, value=value, x=cx, y=824, w=54, h=38, led=True))
    x2, x3 = x1 + 12, 1736
    box(x2, x3, 746, 'SEQUENCER')
    step = (x3 - x2) / 4
    for i, key in enumerate(['load', 'rest', 'legato', 'play']):
        cx = int(x2 + step * i + step / 2)
        text(d, cx, 796, key.upper(), 15, CREAM); buttons.append(dict(key=key, value=1, x=cx, y=824, w=54, h=38, led=True))
    text(d, x0 + 14, 922, 'CLOCK', 15, CREAM, 80, 'lm')
    for i in range(5): buttons.append(dict(key='clock', value=i, x=x0 + 98 + i * 42, y=922, w=40, h=28, led=False))
    for i, v in enumerate([0, 1, 2]): buttons.append(dict(key='quality', value=v, x=1261 + i * 70, y=57, w=66, h=34, led=False))
    rect(d, x2 + 14, 896, x3 - x2 - 28, 50, '#370e0b', 6)
    text(d, x2 + 28, 921, 'STEPS', 15, '#ff5738', 100, 'lm')
    im.resize((W, H), Image.Resampling.LANCZOS).save(OUT / 'panel.png', optimize=True)
    return dict(width=W, height=H, cells=cells, buttons=buttons, steps=[x2 + 130, 896, x3 - x2 - 158, 50])

if __name__ == '__main__':
    OUT.mkdir(exist_ok=True)
    layout = panel()
    # ένα καρέ-strip ανά είδος μέσα στο plugin· για το S88 το ίδιο αρχείο με το όνομα κάθε παραμέτρου (Art/s88)
    (OUT / 's88').mkdir(exist_ok=True)
    strips = {}
    for k in sorted({c['key'] for c in layout['cells']} | {k for _, _, r in PAGES for k in r}):
        t = kind(k)
        if k == 'pitch' and t != 'dial': pass
        if t not in strips:
            strip = Image.new('RGBA', (110, 124 * 64))
            for f in range(64): strip.paste(frame(t, f), (0, f * 124))
            strips[t] = strip
            strip.save(OUT / f'strip_{t}.png', optimize=True)
        strips[t].save(OUT / 's88' / f"{params[k]['name']}.png", optimize=True)
    for c in layout['cells']:
        if c['kind'] != 'bender': c['strip'] = f"strip_{c['kind']}.png"
    pages = []
    for i, (title, _, row) in enumerate(PAGES):
        names = []
        for side, label in enumerate(['left', 'right']): background(i, side).save(OUT / f'soho101p{i + 1}-{label}.png', optimize=True)
        pages.append(dict(name=title, left=f'soho101p{i + 1}-left.png', right=f'soho101p{i + 1}-right.png', params=[params[k]['name'] for k in row]))
    (ROOT / 'Data' / 's88.json').write_text(json.dumps(dict(format=1, match='name', valueY=217, pages=pages), indent=1))
    (ROOT / 'Data' / 'panel.json').write_text(json.dumps(layout))
    print(len(cells), 'controls,', len(buttons), 'κουμπιά,', len(pages), 'σελίδες')
