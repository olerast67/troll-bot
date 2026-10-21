#!/usr/bin/env python3
"""Troll Bot: video and audio material for shooting while the robot is not built yet.

The face is drawn with the same geometry and parameters as src/hal/face.cpp (128x128 screen),
then scaled up with nearest-neighbour so it looks like the real panel. Output goes to media/:

  media/faces/<NN>_<expression>.mp4   one clip per expression, 2.5 s, black background
  media/faces/<NN>_<expression>.png   a still of each expression
  media/faces_all.mp4                 all 18 in a row
  media/pranks/<name>.mp4             schematic prank clips with sound
  media/sounds/*.wav                  every sound as a separate file (speaker set + buzzer patterns)

Needs Pillow and ffmpeg on PATH.   python tools/render_media.py [sounds] [faces] [pranks]
"""
import math
import os
import random
import re
import struct
import subprocess
import sys
import wave

from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
OUT = os.path.join(ROOT, "media")
FPS = 30
W, H = 1920, 1080
SCALE = 6                      # 128 px screen -> 768 px
RATE = 44100
FONT_MONO = "C:/Windows/Fonts/consola.ttf"
FONT_UI = "C:/Windows/Fonts/arial.ttf"

EXPR = ["neutral", "sleepy", "asleep", "bored", "smug", "scheming", "evil", "angry", "offended",
        "innocent", "surprised", "scared", "dizzy", "dead", "sad", "suspicious", "mocking", "pleased"]

EYE_W, EYE_H, EYE_CY, EYE_L_CX, EYE_R_CX = 40, 44, 52, 36, 92
MOUTH_CX, MOUTH_CY = 64, 96
BLACK = (0, 0, 0)
BROW = (96, 96, 112)
TONGUE = (255, 96, 140)
TONGUE_LINE = (200, 40, 90)
TEXT = (235, 235, 240)
EYE = (120, 230, 255)
HOT = (255, 90, 40)
DEAD = (110, 110, 110)
SAD = (100, 190, 255)
FIELDS = ["open", "width", "browAngle", "browHeight", "pupil", "lookX", "lookY", "lidTop",
          "lidBottom", "special", "round", "shake", "breath", "colR", "colG", "colB"]


def clamp(v, a, b):
    return a if v < a else b if v > b else v


def ease(t):
    if t <= 0:
        return 0.0
    if t >= 1:
        return 1.0
    if t < 0.5:
        return 4 * t * t * t
    u = -2 * t + 2
    return 1 - u * u * u / 2


def base():
    return dict(open=1, width=1, browAngle=0, browHeight=0, pupil=0.5, lookX=0, lookY=0, lidTop=0,
                lidBottom=0, special=0, round=0.42, shake=0, breath=0,
                colR=EYE[0], colG=EYE[1], colB=EYE[2])


TABLE = {
    "sleepy": dict(lidTop=.5, browHeight=-.25, lookY=.25, pupil=.55),
    "asleep": dict(open=.04, breath=1, browHeight=-.3, pupil=0, round=.5),
    "bored": dict(lidTop=.45, browHeight=-.15, lookX=.6, lookY=.05, pupil=.45, round=.3),
    "smug": dict(open=.75, lidTop=.2, lidBottom=.35, pupil=.45, lookX=.25, round=.35),
    "scheming": dict(open=.55, lidTop=.3, browAngle=.6, browHeight=-.25, lookX=.6, pupil=.4, round=.3),
    "evil": dict(open=1.15, width=1.05, browAngle=.9, browHeight=-.45, pupil=.35, lidTop=.08, round=.35, col=HOT),
    "angry": dict(open=.8, lidTop=.25, browAngle=1, browHeight=-.6, pupil=.35, round=.3, col=HOT),
    "offended": dict(open=.9, lidTop=.15, lidBottom=.1, browHeight=.6, browAngle=-.2, lookX=-.8, lookY=-.3, pupil=.45),
    "innocent": dict(open=1.25, width=1.2, pupil=.85, browHeight=.5, browAngle=-.3, lookY=-.1, round=.5),
    "surprised": dict(open=1.2, width=1.05, pupil=.3, browHeight=.85, round=.5),
    "scared": dict(open=1.15, pupil=.3, browAngle=-.7, browHeight=.5, shake=1, round=.5),
    "dizzy": dict(special=2, browHeight=.2, browAngle=-.2, round=.5),
    "dead": dict(special=1, browAngle=.15, browHeight=.1, pupil=0, col=DEAD),
    "sad": dict(open=.85, browAngle=-.8, browHeight=.3, lidTop=.35, lookY=.5, pupil=.5, col=SAD),
    "suspicious": dict(open=.5, lidTop=.3, lidBottom=.1, lookX=-.9, browAngle=.4, pupil=.4, round=.3),
    "mocking": dict(lookX=.3, lookY=-.4, pupil=.5, round=.45),
    "pleased": dict(open=.9, lidBottom=.55, browHeight=.2, browAngle=-.1, round=.5),
}
ASYM = {
    "smug": (dict(browHeight=.6, browAngle=.35), dict(browHeight=-.15, browAngle=.15)),
    "suspicious": (dict(browHeight=.3), dict(browHeight=-.2)),
    "mocking": (dict(special=3, browHeight=.4, browAngle=-.1), dict(browHeight=-.2, browAngle=.2)),
}


def targets(e, susp_right=False):
    """Face::targetsFor() from src/hal/face.cpp."""
    p = base()
    t = dict(TABLE.get(e, {}))
    c = t.pop("col", None)
    p.update(t)
    if c:
        p.update(colR=c[0], colG=c[1], colB=c[2])
    if e == "suspicious" and susp_right:
        p["lookX"] = .9
    l, r = dict(p), dict(p)
    if e in ASYM:
        l.update(ASYM[e][0])
        r.update(ASYM[e][1])
    return l, r


def lerp_p(a, b, s):
    return {k: a[k] + (b[k] - a[k]) * s for k in FIELDS}


def wline(d, x0, y0, x1, y1, r, c):
    w = max(1, int(round(2 * r)))
    d.line([(x0, y0), (x1, y1)], fill=c, width=w)
    if w >= 3:
        rr = w / 2
        for x, y in ((x0, y0), (x1, y1)):
            d.ellipse([x - rr + .5, y - rr + .5, x + rr - .5, y + rr - .5], fill=c)


def arc_ring(img, cx, cy, r0, r1, a0, a1, c):
    mask = Image.new("L", img.size, 0)
    md = ImageDraw.Draw(mask)
    ro, ri = max(r0, r1), min(r0, r1)
    md.pieslice([cx - ro, cy - ro, cx + ro, cy + ro], a0, a1, fill=255)
    md.ellipse([cx - ri, cy - ri, cx + ri, cy + ri], fill=0)
    img.paste(c, mask=mask)


def draw_eye(img, p, cx, cy, left, t_ms):
    """Face::drawEye() + Face::drawBrow()."""
    d = ImageDraw.Draw(img)
    c = (int(clamp(p["colR"], 0, 255)), int(clamp(p["colG"], 0, 255)), int(clamp(p["colB"], 0, 255)))
    w = max(6, round(EYE_W * clamp(p["width"], .5, 1.4)))
    h = max(2, round(EYE_H * clamp(p["open"], .03, 1.35)))
    x0, y0 = cx - w // 2, cy - h // 2
    md = min(w, h)
    rad = min(round(md * clamp(p["round"], 0, .5)), md // 2)
    sp = round(p["special"])
    if sp == 1:
        m = 5
        wline(d, x0 + m, y0 + m, x0 + w - m, y0 + h - m, 3, c)
        wline(d, x0 + w - m, y0 + m, x0 + m, y0 + h - m, 3, c)
    else:
        tmp = img.copy()
        td = ImageDraw.Draw(tmp)
        td.rounded_rectangle([x0, y0, x0 + w - 1, y0 + h - 1], radius=rad, fill=c)
        if sp == 2:
            rot = t_ms * .006 * (1 if left else -1)
            maxr = md * .5 - 3
            px, py = cx, cy
            for i in range(1, 41):
                f = i / 40
                a = rot + f * 2.5 * 2 * math.pi
                x, y = cx + f * maxr * math.cos(a), cy + f * maxr * math.sin(a)
                wline(td, round(px), round(py), round(x), round(y), 1.2, BLACK)
                px, py = x, y
        elif h > 6:
            pr = 4 + 7 * clamp(p["pupil"], 0, 1)
            if sp == 3:
                lx, ly = 0, -1
            else:
                lx, ly = -clamp(p["lookX"], -1, 1), clamp(p["lookY"], -1, 1)
            mdx = max(0, w * .5 - pr - 3)
            mdy = max(0, h * .5 - pr - 3)
            px, py = cx + round(lx * mdx), cy + round(ly * mdy)
            pri = round(pr)
            if pri > 0:
                td.ellipse([px - pri, py - pri, px + pri, py + pri], fill=BLACK)
                hr = 3 if pri >= 8 else 2
                ho = round(pr * .4)
                td.ellipse([px - ho - hr, py - ho - hr, px - ho + hr, py - ho + hr], fill=(255, 255, 255))
        lt = clamp(p["lidTop"], 0, 1)
        if sp == 3 and lt < .45:
            lt = .45
        if lt > .005:
            lh = math.ceil(h * lt)
            sl = round(clamp(p["browAngle"], -1, 1) * .15 * h)
            yi, yo = y0 + lh + sl, y0 + lh - sl
            yl, yr = (yo, yi) if left else (yi, yo)
            td.polygon([(x0 - 1, y0 - 1), (x0 + w + 1, y0 - 1), (x0 + w + 1, yr), (x0 - 1, yl)], fill=BLACK)
        lb = clamp(p["lidBottom"], 0, 1)
        if lb > .005:
            lh = math.ceil(h * lb)
            rx = round(w * .62)
            ecy = y0 + h - lh + h
            td.ellipse([cx - rx, ecy - h, cx + rx, ecy + h], fill=BLACK)
        box = (x0, y0, x0 + w, y0 + h)
        img.paste(tmp.crop(box), box)
    bh = clamp(p["browHeight"], -1, 1)
    ba = clamp(p["browAngle"], -1, 1)
    ln = round(w * .9)
    by = y0 - 7 - round(bh * 9)
    sl = round(ba * 6)
    xi = cx + ln // 2 if left else cx - ln // 2
    xo = cx - ln // 2 if left else cx + ln // 2
    r = 1.4 + 1.4 * max(abs(ba), abs(bh))
    wline(d, xo, by - sl, xi, by + sl, r + 1.6, BLACK)
    wline(d, xo, by - sl, xi, by + sl, r, BROW)


def draw_mouth(img, e, col, t_ms):
    d = ImageDraw.Draw(img)
    cx = MOUTH_CX
    if e == "evil":
        cy = MOUTH_CY - 16
        arc_ring(img, cx, cy, 28, 20, 15, 165, col)
        for k in range(6):
            a = math.radians(35 + 22 * k)
            wline(d, round(cx + 19 * math.cos(a)), round(cy + 19 * math.sin(a)),
                  round(cx + 29 * math.cos(a)), round(cy + 29 * math.sin(a)), 1, BLACK)
    elif e == "sad":
        arc_ring(img, cx, MOUTH_CY + 20, 24, 21, 215, 325, col)
    elif e == "mocking":
        y = MOUTH_CY - 8
        wline(d, cx - 9, y, cx + 9, y, 1.5, col)
        ln = 12 + round(3 * math.sin(t_ms * .02))
        d.rounded_rectangle([cx - 5, y, cx + 4, y + ln - 1], radius=4, fill=TONGUE)
        d.line([(cx, y + 3), (cx, y + ln - 3)], fill=TONGUE_LINE)
    elif e == "pleased":
        arc_ring(img, cx, MOUTH_CY - 12, 13, 11, 25, 155, col)


class Face:
    """Mirror of the firmware face: eased expression changes, blinks, captions, hat."""

    def __init__(self, expr="neutral"):
        self.expr = expr
        self.susp = False
        self.tl, self.tr = targets(expr)
        self.fl, self.fr = self.tl, self.tr
        self.t0, self.ms = 0, 1
        self.blinks = []
        self.screen = True
        self.flash_until = -1
        self.caption = ""
        self.look = (0, 0)
        self.hat = False
        self.rng = random.Random(7)

    def set(self, expr, t, ms=250):
        if expr == "suspicious":
            self.susp = not self.susp
        self.fl, self.fr = self.cur(t)
        self.tl, self.tr = targets(expr, self.susp)
        self.expr, self.t0, self.ms = expr, t, max(1, ms)

    def cur(self, t):
        s = ease((t - self.t0) / self.ms)
        return lerp_p(self.fl, self.tl, s), lerp_p(self.fr, self.tr, s)

    def blink(self, t):
        self.blinks.append(t)

    def render(self, t):
        if t < self.flash_until:
            return Image.new("RGB", (128, 128), (255, 255, 255))
        img = Image.new("RGB", (128, 128), BLACK)
        if not self.screen:
            return img
        l, r = self.cur(t)
        for p in (l, r):
            p["lookX"] += self.look[0]
            p["lookY"] += self.look[1]
            if p["breath"] > .001:
                p["open"] += p["breath"] * .04 * (.5 + .5 * math.sin(t * 2 * math.pi / 3800))
        ph = 0
        if self.expr not in ("dead", "asleep", "dizzy"):
            for b in self.blinks:
                dt = t - b
                if 0 <= dt < 60:
                    ph = ease(dt / 60)
                elif 60 <= dt < 120:
                    ph = 1 - ease((dt - 60) / 60)
        if ph:
            for p in (l, r):
                p["open"] = max(.03, p["open"] * (1 - ph))
        jx = jy = 0
        if l["shake"] > .001:
            jx = round(l["shake"] * self.rng.uniform(-2, 2))
            jy = round(l["shake"] * self.rng.uniform(-2, 2))
        if self.expr == "dizzy":
            bl = round(3 * math.sin(t * .006))
            br = -bl
        else:
            bl = br = round(math.sin(t * 2 * math.pi / 4200))
        draw_eye(img, l, EYE_L_CX + jx, EYE_CY + jy + bl, True, t)
        draw_eye(img, r, EYE_R_CX + jx, EYE_CY + jy + br, False, t)
        if (t - self.t0) / self.ms >= .5:
            draw_mouth(img, self.expr, (int(l["colR"]), int(l["colG"]), int(l["colB"])), t)
        d = ImageDraw.Draw(img)
        if self.hat:
            d.polygon([(24, 13), (104, 13), (96, 1)], fill=(210, 30, 40))
            d.rectangle([18, 13, 109, 19], fill=(245, 245, 245))
            d.ellipse([98, 1, 106, 9], fill=(245, 245, 245))
        if self.caption:
            if self.caption.isdigit() and len(self.caption) <= 2:
                d.rectangle([0, 37, 127, 91], fill=BLACK)
                d.text((64, 64), self.caption, font=ImageFont.truetype(FONT_MONO, 50), fill=TEXT, anchor="mm")
            else:
                d.rectangle([0, 113, 127, 127], fill=BLACK)
                d.text((64, 126), self.caption, font=ImageFont.truetype(FONT_MONO, 11), fill=TEXT, anchor="mb")
        return img


# ---------------------------------------------------------------- video output

def ffmpeg_writer(path, audio=None):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    cmd = ["ffmpeg", "-y", "-loglevel", "error", "-f", "rawvideo", "-pix_fmt", "rgb24",
           "-s", f"{W}x{H}", "-r", str(FPS), "-i", "-"]
    if audio:
        cmd += ["-i", audio, "-c:a", "aac", "-b:a", "192k", "-shortest"]
    cmd += ["-c:v", "libx264", "-preset", "medium", "-crf", "16", "-pix_fmt", "yuv420p", path]
    return subprocess.Popen(cmd, stdin=subprocess.PIPE)


def screen_frame(face_img):
    canvas = Image.new("RGB", (W, H), BLACK)
    size = 128 * SCALE
    canvas.paste(face_img.resize((size, size), Image.NEAREST), ((W - size) // 2, (H - size) // 2))
    return canvas


def render_faces():
    allw = ffmpeg_writer(os.path.join(OUT, "faces_all.mp4"))
    prev = "neutral"
    for i, e in enumerate(EXPR):
        f = Face(prev)
        f.set(e, 0, 300)
        f.blink(1300)
        one = ffmpeg_writer(os.path.join(OUT, "faces", f"{i:02d}_{e}.mp4"))
        for k in range(int(2.5 * FPS)):
            t = int(k * 1000 / FPS)
            if e == "scheming":
                f.look = (-.35 if 900 < t < 1250 else 0, 0)
            frame = screen_frame(f.render(t)).tobytes()
            one.stdin.write(frame)
            allw.stdin.write(frame)
        one.stdin.close()
        one.wait()
        f.look = (0, 0)
        f.render(1000).resize((512, 512), Image.NEAREST).save(os.path.join(OUT, "faces", f"{i:02d}_{e}.png"))
        prev = e
        print("face", e, flush=True)
    allw.stdin.close()
    allw.wait()


# ---------------------------------------------------------------- audio

def parse_buzzer():
    src = open(os.path.join(ROOT, "src", "hal", "audio.cpp"), encoding="utf-8").read()
    out = {}
    for m in re.finditer(r"const ToneStep k(\w+)\[\]\s*=\s*\{(.*?)\};", src, re.S):
        steps = [(int(a), int(b)) for a, b in re.findall(r"\{\s*(\d+)\s*,\s*(\d+)\s*\}", m.group(2))]
        out[re.sub(r"(?<!^)(?=[A-Z])", "_", m.group(1)).lower()] = steps
    return out


def buzzer_samples(steps, vol=.35):
    x, ph = [], 0.0
    for hz, ms in steps:
        n = int(RATE * ms / 1000)
        for i in range(n):
            if hz == 0:
                x.append(0.0)
                continue
            ph += hz / RATE
            env = min(1, i / 40, (n - i) / 40)
            x.append((1 if (ph % 1) < .5 else -1) * vol * env)
    return x


def read_wav(path):
    with wave.open(path) as w:
        sr = w.getframerate()
        raw = w.readframes(w.getnframes())
    s = struct.unpack("<%dh" % (len(raw) // 2), raw)
    return [s[min(len(s) - 1, int(i * sr / RATE))] / 32768 for i in range(int(len(s) * RATE / sr))]


def write_wav(path, x):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(b"".join(struct.pack("<h", int(clamp(v, -1, 1) * 32000)) for v in x))


_BUZ = {}


def sound(name):
    p = os.path.join(ROOT, "data", "sounds", name + ".wav")
    if os.path.exists(p):
        return read_wav(p)
    if not _BUZ:
        _BUZ.update(parse_buzzer())
    return buzzer_samples(_BUZ[name])


def export_sounds():
    subprocess.run([sys.executable, os.path.join(ROOT, "tools", "gen_sounds.py")], check=True)
    for name, steps in parse_buzzer().items():
        write_wav(os.path.join(OUT, "sounds", "buzzer_" + name + ".wav"), buzzer_samples(steps, .5))
    src = os.path.join(ROOT, "data", "sounds")
    for fn in os.listdir(src):
        if fn.endswith(".wav"):
            write_wav(os.path.join(OUT, "sounds", "speaker_" + fn), read_wav(os.path.join(src, fn)))
    print("sounds", len(os.listdir(os.path.join(OUT, "sounds"))), flush=True)


# ---------------------------------------------------------------- prank clips

class Clip:
    def __init__(self, name, seconds):
        self.name = name
        self.n = int(seconds * FPS)
        self.track = [0.0] * int(seconds * RATE)
        self.ev = []

    def at(self, sec, fn):
        self.ev.append((int(sec * 1000), fn))

    def snd(self, sec, name, g=1.0):
        o = int(sec * RATE)
        for i, v in enumerate(sound(name)):
            if o + i < len(self.track):
                self.track[o + i] += v * g

    def run(self, face, scene):
        wav = os.path.join(OUT, "pranks", self.name + ".wav")
        write_wav(wav, self.track)
        out = ffmpeg_writer(os.path.join(OUT, "pranks", self.name + ".mp4"), wav)
        ev = sorted(self.ev, key=lambda e: e[0])
        j = 0
        for k in range(self.n):
            t = int(k * 1000 / FPS)
            while j < len(ev) and ev[j][0] <= t:
                ev[j][1](t)
                j += 1
            out.stdin.write(scene(face, t).tobytes())
        out.stdin.close()
        out.wait()
        os.remove(wav)
        print("prank", self.name, flush=True)


DESK_Y = 820


def robot(canvas, face_img, x, y=DESK_Y, scale=3):
    """Front view schematic: grey body with ears and wheels standing on the desk."""
    d = ImageDraw.Draw(canvas)
    bw, bh = 128 * scale + 80, 128 * scale + 120
    body = (48, 48, 52)
    d.polygon([(x - bw // 2 + 40, y - bh + 40), (x - bw // 2 + 70, y - bh - 60), (x - bw // 2 + 130, y - bh + 10)], fill=body)
    d.polygon([(x + bw // 2 - 40, y - bh + 40), (x + bw // 2 - 70, y - bh - 60), (x + bw // 2 - 130, y - bh + 10)], fill=body)
    d.rounded_rectangle([x - bw // 2, y - bh, x + bw // 2, y - 20], radius=60, fill=body)
    for wx in (x - bw // 2 + 70, x + bw // 2 - 70):
        d.ellipse([wx - 32, y - 64, wx + 32, y], fill=(25, 25, 27), outline=(70, 70, 75), width=4)
    canvas.paste(face_img.resize((128 * scale, 128 * scale), Image.NEAREST), (x - 64 * scale, y - bh + 40))
    return bw


def desk(canvas, edge_x=1500):
    d = ImageDraw.Draw(canvas)
    d.rectangle([0, DESK_Y, edge_x, DESK_Y + 40], fill=(92, 62, 40))
    d.rectangle([0, DESK_Y + 40, edge_x, H], fill=(20, 16, 12))


def mug(canvas, x, y, ang=0):
    m = Image.new("RGBA", (180, 180), (0, 0, 0, 0))
    d = ImageDraw.Draw(m)
    d.rounded_rectangle([30, 30, 130, 160], radius=14, fill=(225, 220, 210))
    d.arc([110, 60, 165, 125], -90, 90, fill=(225, 220, 210), width=12)
    d.rectangle([40, 38, 120, 52], fill=(90, 55, 30))
    m = m.rotate(-ang, resample=Image.BICUBIC, center=(80, 160))
    canvas.paste(m, (int(x - 80), int(y - 160)), m)


def label(canvas, text):
    d = ImageDraw.Draw(canvas)
    d.text((W // 2, 90), text, font=ImageFont.truetype(FONT_UI, 44), fill=(200, 200, 205), anchor="mm")


def bg():
    return Image.new("RGB", (W, H), (10, 10, 12))


def prank_mug():
    c = Clip("cat_mug", 12)
    f = Face("neutral")
    c.at(.3, f.blink)
    c.at(3.0, lambda t: f.set("scheming", t, 400))
    c.snd(3.2, "hehe")
    c.at(4.6, lambda t: setattr(f, "look", (-.6, 0)))
    c.at(5.6, lambda t: setattr(f, "look", (0, 0)))
    c.at(7.0, lambda t: f.set("smug", t, 200))
    c.at(8.6, lambda t: f.set("evil", t, 200))
    c.snd(8.7, "evil_laugh")
    c.at(10.4, lambda t: setattr(f, "caption", "упс"))

    def scene(face, t):
        cv = bg()
        desk(cv)
        s = t / 1000
        x = 500 + ease(min(1, s / 2.6)) * 520
        if 6.0 < s < 7.0:
            paw = -15 * ease(s - 6)
        elif 7.0 <= s < 7.25:
            paw = -15 + 75 * ease((s - 7) / .25)
        elif s >= 7.25:
            paw = 60 - 60 * ease(min(1, (s - 7.25) / .6))
        else:
            paw = 0
        bw = robot(cv, face.render(t), int(x))
        d = ImageDraw.Draw(cv)
        px, py = int(x + bw // 2 - 10), DESK_Y - 150
        d.rounded_rectangle([px, py - 18, px + 60 + int(paw), py + 18], radius=18, fill=(60, 60, 66))
        mx, my, ang = 1290, DESK_Y, 0
        if s >= 7.15:
            k = s - 7.15
            mx = 1290 + min(k, .35) / .35 * 260 + max(0, k - .35) * 200
            if k > .35:
                fall = k - .35
                my = DESK_Y + 2000 * fall * fall
                ang = 300 * fall
        if my < H + 200:
            mug(cv, mx, my, ang)
        return cv

    c.run(f, scene)


def prank_smoke():
    c = Clip("smoke_det", 12)
    f = Face("neutral")
    chirps = (1.5, 5.5, 9.5)
    for s in chirps:
        c.snd(s, "smoke_detector", .8)
    for s in (.5, 4.0, 8.0):
        c.at(s, f.blink)
    c.at(5.7, lambda t: f.set("innocent", t, 300))
    c.at(7.5, lambda t: f.set("neutral", t, 400))

    def scene(face, t):
        cv = bg()
        desk(cv, W)
        robot(cv, face.render(t), W // 2)
        s = t / 1000
        d = ImageDraw.Draw(cv)
        for c0 in chirps:
            if 0 <= s - c0 < .4:
                k = (s - c0) / .4
                for i in range(3):
                    r = 300 + 120 * i + 200 * k
                    d.arc([W // 2 - r, 380 - r, W // 2 + r, 380 + r], 200, 340, fill=(int(180 * (1 - k)),) * 3, width=4)
        if 2.4 < s < 5.0:
            label(cv, "через 2 минуты")
        if 6.4 < s < 9.0:
            label(cv, "через 3 минуты")
        return cv

    c.run(f, scene)


def prank_dead():
    c = Clip("play_dead", 10)
    f = Face("neutral")
    c.at(.8, lambda t: f.set("dead", t, 300))
    c.snd(.8, "sad_trombone", .7)
    c.at(2.6, lambda t: setattr(f, "screen", False))

    def jump(t):
        f.screen = True
        f.flash_until = t + 160
        f.set("scared", t, 1)

    c.at(6.4, jump)
    c.snd(6.4, "scream")
    c.at(7.4, lambda t: f.set("evil", t, 150))
    c.snd(7.5, "evil_laugh")

    def scene(face, t):
        cv = bg()
        desk(cv, W)
        robot(cv, face.render(t), 700)
        s = t / 1000
        if 3.4 < s < 7.2:
            hx = int(W + 50 - ease(min(1, (s - 3.4) / 2.8)) * 760)
            if s > 6.4:
                hx += int((s - 6.4) * 1800)
            d = ImageDraw.Draw(cv)
            skin = (196, 150, 120)
            d.rounded_rectangle([hx, 420, hx + 700, 560], radius=60, fill=skin)
            for i in range(4):
                d.rounded_rectangle([hx - 120, 425 + i * 34, hx + 40, 455 + i * 34], radius=15, fill=skin)
        return cv

    c.run(f, scene)


def prank_clock():
    c = Clip("clock", 15)
    f = Face("neutral")
    c.at(.5, lambda t: f.set("scheming", t, 300))
    for i in range(11):
        c.at(1.5 + i, lambda t, n=10 - i: setattr(f, "caption", str(n)))
        c.snd(1.5 + i, "tick")

    def end(t):
        f.caption = ""
        f.set("innocent", t, 300)

    c.at(12.0, end)
    c.at(13.6, f.blink)
    c.run(f, lambda face, t: screen_frame(face.render(t)))


def prank_no_off():
    c = Clip("no_off", 16)
    f = Face("neutral")
    press = (2.0, 5.5, 9.5)

    def first(t):
        f.set("innocent", t, 200)
        f.caption = "ты серьёзно?"

    def clear(t):
        f.caption = ""
        f.set("neutral", t)

    def back(t, e):
        f.screen = True
        f.set(e, t, 200)

    c.at(2.0, first)
    for k, dx in enumerate((.6, -.6, .6, -.6, 0)):
        c.at(2.4 + k * .18, lambda t, dx=dx: setattr(f, "look", (dx, 0)))
    c.at(4.2, clear)
    c.at(5.5, lambda t: setattr(f, "screen", False))
    c.at(7.5, lambda t: back(t, "smug"))
    c.snd(7.6, "hehe")
    c.at(9.5, lambda t: setattr(f, "screen", False))
    c.at(13.2, lambda t: back(t, "evil"))
    c.snd(13.2, "beep")
    c.at(15.0, lambda t: f.set("neutral", t, 400))

    def scene(face, t):
        cv = bg()
        desk(cv, W)
        robot(cv, face.render(t), W // 2)
        s = t / 1000
        d = ImageDraw.Draw(cv)
        down = any(0 <= s - p < .25 for p in press)
        bx, by = W // 2 + 380, DESK_Y - 80
        d.rounded_rectangle([bx - 50, by - (10 if down else 26), bx + 50, by], radius=12, fill=(200, 40, 40))
        d.rectangle([bx - 70, by, bx + 70, by + 12], fill=(60, 60, 64))
        if 10.0 < s < 13.0:
            label(cv, "40 секунд спустя")
        return cv

    c.run(f, scene)


def prank_newyear():
    c = Clip("newyear_gift", 9)
    f = Face("neutral")
    f.hat = True

    def evil(t):
        f.caption = ""
        f.set("evil", t, 200)

    def smug(t):
        f.caption = ""
        f.set("smug", t, 300)

    c.at(.5, lambda t: setattr(f, "caption", "до НГ 71 день"))
    c.at(3.5, evil)
    c.snd(3.5, "jingle")
    c.at(4.0, lambda t: setattr(f, "caption", "подарков не будет"))
    c.at(7.5, smug)
    c.run(f, lambda face, t: screen_frame(face.render(t)))


if __name__ == "__main__":
    what = sys.argv[1:] or ["sounds", "faces", "pranks"]
    if "sounds" in what:
        export_sounds()
    if "faces" in what:
        render_faces()
    if "pranks" in what:
        prank_mug()
        prank_smoke()
        prank_dead()
        prank_clock()
        prank_no_off()
        prank_newyear()
