import argparse
import binascii
import math
import random
import struct
import zlib
from pathlib import Path


def checked_uid(first, second, third):
    raw = struct.pack("<III", first, second, third)
    check = binascii.crc_hqx(raw[::2], 0) | binascii.crc_hqx(raw[1::2], 0) << 16
    return raw + struct.pack("<I", check)


def text_field(body, value):
    data = value.encode("utf-16le")
    body.append(len(data) // 2)
    if data and len(body) % 2:
        body.append(0xAB)
    body.extend(data)


def resource(uid2, uid3, body, offset=False):
    return (checked_uid(0x101F4A6B, uid2, uid3) + struct.pack("<BHB", int(offset), len(body), 0)
            + body + struct.pack("<HH", 20, 20 + len(body)))


def registration():
    body = bytearray(8)
    text_field(body, "MahoPics")
    body.extend(bytes(4))
    text_field(body, r"\resource\apps\MahoPics")
    body.extend(struct.pack("<I4B", 1, 0, 0, 0, 0))
    text_field(body, "")
    body.extend(struct.pack("<BHHHI", 0, 0, 0, 0, 0))
    return resource(0x101F8021, 0xE2C70032, body)


def captions():
    body = bytearray(8)
    text_field(body, "MahoPics")
    body.extend(bytes(8))
    text_field(body, "MahoPics")
    body.extend(struct.pack("<H", 1))
    text_field(body, r"\resource\apps\MahoPics.mbm")
    body.extend(struct.pack("<H", 0))
    text_field(body, "")
    return resource(0, 0, body, True)


def icon():
    side = 64
    pixels, mask = bytearray(), bytearray()
    for y in range(side):
        for x in range(side):
            inside = max(abs(x - 31.5) - 21, 0) ** 2 + max(abs(y - 31.5) - 21, 0) ** 2 < 64
            rgb = (247, 156, 71)
            if inside and 8 <= x <= 55 and 8 <= y <= 55:
                rgb = (30, 42, 48)
                if (x - 43) ** 2 + (y - 21) ** 2 < 28:
                    rgb = (255, 215, 136)
                if y >= 23 + abs(x - 23) * 0.88:
                    rgb = (187, 111, 66)
                if y >= 34 + abs(x - 40) * 0.70:
                    rgb = (246, 165, 88)
                if y >= 44 + abs(x - 17) * 0.30:
                    rgb = (91, 62, 54)
            pixels.extend(reversed(rgb))
            mask.append(255 if inside else 0)
    def bitmap(data, bpp, colour):
        return struct.pack("<10I", len(data) + 40, 40, side, side, 0, 0, bpp, colour, 0, 0) + data
    image, alpha = bitmap(pixels, 24, 1), bitmap(mask, 8, 0)
    trailer = 20 + len(image) + len(alpha)
    return (checked_uid(0x10000037, 0x10000042, 0) + struct.pack("<I", trailer) + image + alpha
            + struct.pack("<III", 2, 20, 20 + len(image)))


def mix(a, b, amount):
    amount = max(0, min(1, amount))
    return tuple(round(x + (y - x) * amount) for x, y in zip(a, b))


def gradient(stops, value):
    for (lo, a), (hi, b) in zip(stops, stops[1:]):
        if value <= hi:
            return mix(a, b, (value - lo) / (hi - lo))
    return stops[-1][1]


def png(width, height, paint):
    raw = bytearray()
    for y in range(height):
        raw.append(1)
        previous = (0, 0, 0)
        for x in range(width):
            pixel = paint(x, y)
            raw.extend((v - p) & 255 for v, p in zip(pixel, previous))
            previous = pixel
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def afterglow():
    width, height = 480, 320
    rand = random.Random(144)
    sets = []
    for step, amplitude, base, colour in [(79, 27, 154, (137, 83, 91)), (59, 33, 176, (99, 65, 81)),
                                          (93, 30, 197, (63, 53, 70)), (64, 21, 221, (36, 43, 52))]:
        coarse = [base + rand.randrange(-amplitude, amplitude) for _ in range(width // step + 3)]
        ridge = [round(coarse[x // step] + (coarse[x // step + 1] - coarse[x // step]) * (x % step) / step
                       + 2.8 * math.sin(x * 0.12) + 1.3 * math.sin(x * 0.33)) for x in range(width)]
        sets.append((ridge, colour))
    sky = [(0, (42, 42, 68)), (0.32, (153, 89, 106)), (0.68, (249, 167, 107)), (1, (255, 214, 143))]
    def paint(x, y):
        horizon = 224
        if y >= horizon:
            ripple = math.sin(y * 2.22 + math.sin(x * 0.044 + y * 0.12) * 2)
            result = mix((110, 91, 96), (39, 62, 72), (y - horizon) / 93)
            light = max(0, 1 - abs(x - 325) / (10 + (y - horizon) * 0.85))
            if ripple > 0.4:
                result = mix(result, (244, 173, 107), light * (0.36 + 0.52 * ripple))
            return result
        result = gradient(sky, y / horizon)
        dist = math.hypot(x - 325, y - 104)
        result = mix(result, (255, 177, 108), max(0, 1 - dist / 117) * 0.6)
        result = mix(result, (255, 221, 154), min(1, max(0, 32.8 - dist)))
        for ridge, c in sets:
            if y >= ridge[x]:
                result = mix(c, (202, 130, 113), max(0, 0.28 - (y - ridge[x]) * 0.012))
        return result
    return png(width, height, paint)


def blue_hour():
    width, height = 432, 432
    rand = random.Random(77)
    stars = {(rand.randrange(width), rand.randrange(215)): rand.randrange(60, 170) for _ in range(188)}
    buildings = []
    for layer, base, bmin, bmax in [(0, 275, 12, 31), (1, 324, 24, 52)]:
        row, x = [], -2
        while x < width:
            w = rand.randrange(bmin, bmax)
            peak = rand.randrange(base - 115, base - 18)
            row.extend([(x, w, peak, rand.randrange(900))] * w)
            x += w
        buildings.append(row)
    def paint(x, y):
        c = gradient([(0,(18,31,56)),(.48,(77,108,140)),(.78,(193,151,146)),(1,(233,174,137))], y / 315)
        if (x, y) in stars:
            q = stars[x, y]
            c = (q, q + 10, q + 18)
        if (x-105)**2+(y-89)**2 < 23**2 and (x-113)**2+(y-83)**2 > 22**2:
            c = (246, 221, 198)
        for layer, row in enumerate(buildings):
            x0, w, top, seed = row[x]
            if y < top:
                continue
            c = ((47,65,90), (27,39,58))[layer]
            wx, wy = x-x0, y-top
            if wx >= 3 and wx < w-3 and wy > 4 and wx%7 in (2,3) and wy%10 in (2,3,4):
                if ((wx//7 * 37 + wy//10 * 17 + seed) % 11) < 4:
                    c = ((172,141,122), (237,172,111))[layer]
        if y >= 331:
            c = mix((49, 62, 81), (24, 39, 57), (y-331)/101)
            shine = max(0, math.sin(x*.071+math.sin(y*.75)*1.8))**8
            c = mix(c, (228,163,111), shine*max(0,1-(y-331)/123)*.44)
        if 294 <= y <= 300 or (60 <= x <= 67 or 310 <= x <= 317) and 233 <= y <= 345:
            c = (19,30,44)
        for left, right in [(0,64),(64,314),(314,450)]:
            if left <= x <= right:
                t = (x-left)/(right-left)
                cable = 237 + 176*t*(1-t)
                if abs(y-cable) < 1.6 or x%13 == 0 and cable <= y <= 294:
                    c = (26,36,49)
        return c
    return png(width, height, paint)


def transit():
    width, height = 360, 480
    rand = random.Random(253)
    stars = {(rand.randrange(width), rand.randrange(height)): rand.randrange(75, 235) for _ in range(510)}
    def paint(x, y):
        glow = max(0, 1 - math.hypot((x-250)*.85, y-230) / 340)
        c = mix((14, 23, 35), (45, 70, 77), glow * glow)
        if (x, y) in stars:
            value = stars[x, y]
            c = (value, value, min(255, value + 13))
        px, py = x - 198, y - 219
        u, v = px * .927 - py * .375, px * .375 + py * .927
        radius = math.hypot(u, v * 3.5)
        ring = 112 < radius < 200 and not 166 < radius < 174
        if ring:
            t = .46 + .25 * math.sin(radius * .62) + .13 * math.sin(radius * 1.85)
            c = mix((138, 139, 128), (250, 223, 172), t)
        r2 = px*px + py*py
        if r2 < 92**2 and not (v > 0 and ring):
            z = math.sqrt(92**2 - r2)
            band = (py*.927 + px*.375 + z*.16) / 92
            wav = math.sin(22*band + .7*math.sin(px*.035) + .18*math.sin(py*.12))
            t = .51 + .19*wav + .13*math.cos(band*9)
            base = mix((169, 106, 68), (255, 215, 149), t)
            lit = max(.08, min(1, (-px*.52 - py*.65 + z*.63) / 92))
            c = mix((34, 41, 47), base, .12 + .88*lit)
        dist = math.hypot(x-71, y-87)
        if dist < 14:
            c = mix((62, 75, 76), (213, 203, 174), max(0, 1 - math.hypot(x-65, y-82)/21))
        return c
    return png(width, height, paint)


def main():
    parser = argparse.ArgumentParser(description="Generate MahoPics launcher resources and sample prints")
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--output", type=Path, default=Path(__file__).resolve().parent / "assets")
    args = parser.parse_args()
    outputs = {"MahoPics_reg.rsc": registration, "MahoPics.rsc": captions, "MahoPics.mbm": icon,
               "Afterglow.png": afterglow, "Blue Hour.png": blue_hour, "Transit.png": transit}
    if not args.check:
        args.output.mkdir(parents=True, exist_ok=True)
    for name, generate in outputs.items():
        dest, data = args.output / name, generate()
        if args.check:
            if not dest.is_file() or dest.read_bytes() != data:
                raise SystemExit(f"{name} differs from its generated content")
        else:
            dest.write_bytes(data)
        print(f"{name}  {len(data)} bytes")


if __name__ == "__main__":
    main()
