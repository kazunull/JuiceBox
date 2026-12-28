"""Baut die Embleme deterministisch aus dem Referenzblatt.
python tools/emblems.py --sheet refs/level_rewards_sheet_source.jpg --out assets/emblems
Nur Pillow und numpy. Bricht ab, wenn nicht genau 10 Schilde und 18 Emojis gefunden werden."""
import argparse, colorsys, json, os, sys
from collections import deque
from pathlib import Path
import numpy as np
from PIL import Image, ImageDraw, ImageFilter

INK = (11, 11, 15)
# Familie -> (Grundton, heller Ton)
FAMILY = {"999": ("#7C3AED", "#E879F9"), "gbgr": ("#2563EB", "#7DD3FC"), "drfl": ("#DC2626", "#FB923C"),
          "lnd": ("#F5C451", "#FFF1C1"), "vault": ("#4BE09B", "#B4F7D6")}
LEVELS = [1, 5, 10, 15, 20, 25, 30, 35, 40, 50]
# Keine zwei Nachbarn (Reihe und Spalte) mit gleichem Grundton
BADGE_FAMILY = ["vault", "999", "gbgr", "drfl", "999", "gbgr", "drfl", "lnd", "999", "lnd"]
# Hoehe (Anteil am Zuschnitt), ab der das Band mit dem Text beginnt
# Fundreihenfolge (Zeile/Spalte) -> Reihenfolge der App (nach Level, wie src/emoji.c)
EMOJI_ORDER = [0, 1, 2, 3, 4, 5, 6, 8, 7, 9, 10, 11, 12, 13, 14, 15, 16, 17]

def rgb(hexs):
    return np.array([int(hexs[i:i+2], 16) for i in (1, 3, 5)], float)

def label(mask):
    """Zusammenhaengende Gebiete -> Liste (x0,y0,x1,y1,pixelzahl)."""
    h, w = mask.shape
    seen = np.zeros_like(mask)
    boxes = []
    for sy, sx in zip(*np.nonzero(mask)):
        if seen[sy, sx]:
            continue
        seen[sy, sx] = True
        q = deque([(sy, sx)]); x0 = x1 = sx; y0 = y1 = sy; n = 0
        while q:
            y, x = q.popleft(); n += 1
            x0, x1, y0, y1 = min(x0, x), max(x1, x), min(y0, y), max(y1, y)
            for ny, nx in ((y+1, x), (y-1, x), (y, x+1), (y, x-1)):
                if 0 <= ny < h and 0 <= nx < w and mask[ny, nx] and not seen[ny, nx]:
                    seen[ny, nx] = True; q.append((ny, nx))
        boxes.append((x0, y0, x1 + 1, y1 + 1, n))
    return boxes

def detect(sheet):
    a = np.asarray(sheet).astype(float)
    bg = np.median(a[a.sum(2) < 150], axis=0)
    fg = (np.sqrt(((a - bg) ** 2).sum(2)) > 45) & (a.max(2) > 110)
    q = 4
    small = np.asarray(Image.fromarray((fg * 255).astype(np.uint8)).resize((sheet.width // q, sheet.height // q), Image.BOX)) > 40
    small = np.asarray(Image.fromarray((small * 255).astype(np.uint8)).filter(ImageFilter.MaxFilter(3))) > 0
    k = sheet.width / 2000
    found = []
    for x0, y0, x1, y1, _ in label(small):
        box = (x0*q, y0*q, x1*q, y1*q)
        w, h = box[2]-box[0], box[3]-box[1]
        if 100*k < w < 380*k and 100*k < h < 380*k:
            found.append(box)
    rows = []
    for b in sorted(found, key=lambda b: b[1] + b[3]):
        cy = (b[1] + b[3]) / 2
        if rows and cy - rows[-1][0] < 120*k:
            rows[-1][1].append(b)
        else:
            rows.append((cy, [b]))
    counts = [len(r[1]) for r in rows]
    if counts != [5, 5, 6, 6, 6]:
        sys.exit(f"Erkennung fehlgeschlagen: Reihen {counts}, erwartet [5, 5, 6, 6, 6] (10 Schilde, 18 Emojis)")
    ordered = [sorted(r[1]) for r in rows]
    return ordered[0] + ordered[1], ordered[2] + ordered[3] + ordered[4]

def flood(allowed, seeds):
    h, w = allowed.shape
    out = np.zeros_like(allowed)
    q = deque(s for s in seeds if allowed[s])
    for s in q:
        out[s] = True
    while q:
        y, x = q.popleft()
        for ny, nx in ((y+1, x), (y-1, x), (y, x+1), (y, x-1)):
            if 0 <= ny < h and 0 <= nx < w and allowed[ny, nx] and not out[ny, nx]:
                out[ny, nx] = True; q.append((ny, nx))
    return out


def border(h, w):
    return [(y, x) for y in range(h) for x in (0, w-1)] + [(y, x) for x in range(w) for y in (0, h-1)]



def saturate(a, sat, contrast):
    lum = (a @ [.299, .587, .114])[..., None]
    a = lum + (a - lum) * sat
    return np.clip((a - 128) * contrast + 128, 0, 255)

def mean_saturation(a, alpha):
    m = alpha > 200
    p = a[m]
    mx, mn = p.max(1), p.min(1)
    return float(np.mean(np.where(mx > 0, (mx - mn) / np.maximum(mx, 1), 0)))






def cut_emoji(sheet, box, keep_sticker):
    pad = 8
    im = sheet.crop((box[0]-pad, box[1]-pad, box[2]+pad, box[3]+pad))
    a = np.asarray(im).astype(float)
    h, w, _ = a.shape
    bg = np.median(np.concatenate([a[0], a[-1]]), axis=0)
    outside = flood(np.sqrt(((a - bg) ** 2).sum(2)) < 62, border(h, w))
    solid = ~outside
    keep = np.zeros((h, w), bool)
    parts = label(solid)
    big = max(parts, key=lambda p: p[4])
    for x0, y0, x1, y1, n in parts:
        if n > 90 and y0 < big[3] - 6:  # tiefer liegt nur die eingebrannte Beschriftung
            keep[y0:y1, x0:x1] |= solid[y0:y1, x0:x1]
    before = mean_saturation(a, keep*255.0)
    if not keep_sticker:  # weisser Aufkleberrand -> Tintenkontur
        near = np.asarray(Image.fromarray((keep*255).astype(np.uint8)).filter(ImageFilter.MinFilter(19))) == 0
        ring = keep & near & (a.min(2) > 150) & (a.max(2) - a.min(2) < 60)
        edge = keep & (np.asarray(Image.fromarray((outside*255).astype(np.uint8)).filter(ImageFilter.MaxFilter(5))) > 0)
        ring = flood(ring | (edge & (a.min(2) > 90)), list(zip(*np.nonzero(edge))))
        a[ring] = INK
    a = saturate(a, 1.32, 1.15)
    return a, keep*255.0, before

def finish(a, alpha, hue_main, hue_light):
    """512 px: Kontur, Innenleuchten, Kantenlicht oben links, Farbsaum, weiches Halo."""
    art = Image.fromarray(np.dstack([a, alpha]).astype(np.uint8), "RGBA")
    side = max(art.size)
    sq = Image.new("RGBA", (side, side))
    sq.paste(art, ((side-art.width)//2, (side-art.height)//2))
    box = sq.getchannel("A").point(lambda v: 255 if v > 30 else 0).getbbox()
    sq = sq.crop(box)
    inner = 456
    k = inner / max(sq.size)
    sq = sq.convert("RGBa").resize((round(sq.width*k), round(sq.height*k)), Image.LANCZOS).convert("RGBA")
    canvas = Image.new("RGBA", (512, 512))
    canvas.paste(sq, ((512-sq.width)//2, (512-sq.height)//2))
    c = np.asarray(canvas).astype(float)
    mask = Image.fromarray(((c[..., 3] > 110) * 255).astype(np.uint8))
    mask = mask.filter(ImageFilter.GaussianBlur(1.6)).point(lambda v: 255 if v > 127 else 0)
    core = np.asarray(mask.filter(ImageFilter.GaussianBlur(.7))).astype(float) / 255
    ink = np.asarray(mask.filter(ImageFilter.MaxFilter(11)).filter(ImageFilter.GaussianBlur(.7))).astype(float) / 255
    saum = np.asarray(mask.filter(ImageFilter.MaxFilter(15)).filter(ImageFilter.GaussianBlur(.9))).astype(float) / 255
    colour = c[..., :3].copy()
    # Innenleuchten im Grundton und weisses Kantenlicht oben links (nur helle Flaechen)
    shrunk = np.asarray(mask.filter(ImageFilter.MinFilter(9)).filter(ImageFilter.GaussianBlur(2))).astype(float) / 255
    glow = np.clip(core - shrunk, 0, 1)[..., None]
    colour += (rgb(hue_light) - colour) * glow * .38
    shift = np.roll(np.roll(core, 5, 0), 5, 1)
    lit = np.clip(core - shift, 0, 1) * np.clip((colour.max(2) - 110) / 100, 0, 1)
    colour += (255 - colour) * (lit * .85)[..., None]
    # von aussen nach innen: Halo, Farbsaum, Tinte, Motiv
    halo = np.asarray(mask.filter(ImageFilter.MaxFilter(15)).filter(ImageFilter.GaussianBlur(8))).astype(float) / 255 * .18
    out_rgb = np.zeros((512, 512, 3)) + rgb(hue_main)*.35 + rgb(hue_light)*.65
    out_a = halo.copy()
    for cover, col in ((saum, rgb(hue_light)), (ink, np.array(INK, float)), (core, colour)):
        m = cover
        new_a = m + out_a * (1 - m)
        out_rgb = (col * m[..., None] + out_rgb * (out_a * (1 - m))[..., None]) / np.maximum(new_a, 1e-6)[..., None]
        out_a = new_a
    out_a[out_a < 3/255] = 0
    return Image.fromarray(np.dstack([np.clip(out_rgb, 0, 255), out_a*255]).round().astype(np.uint8), "RGBA")

def check(im, name):
    a = np.asarray(im).astype(float)
    semi = (a[..., 3] > 8) & (a[..., 3] < 247)
    edge = float(a[..., :3][semi].mean())
    if im.size != (512, 512) or im.mode != "RGBA" or edge < 40:
        sys.exit(f"{name}: Pruefung fehlgeschlagen (Groesse {im.size}, Kante {edge:.1f})")
    return edge

# ---------------- Schilde v2: 1024 px ----------------
# Namensband auf dem unteren Drittel (1024er-Masse)

# Randmetall je Level (Vorgabe): Rand und Band-Umrandung eines Abzeichens sind gleich













def scaled(im, size):
    return im.convert("RGBa").resize((size, size), Image.LANCZOS).convert("RGBA")



# ---------------- Abzeichen: 1:1 aus der freigegebenen Vorlage ----------------
N, PAD = 1024, .06
# Schriftmitte, halbe Breite und halbe Hoehe im Band, in Pixeln der 2000 x 800 Vorlage
PLATES = [(200, 306, 33, 12), (598, 304, 33, 12), (1000, 304, 39, 12), (1400, 303, 39, 12), (1798, 303, 40, 12),
          (200, 700, 41, 14), (598, 702, 40, 12), (1000, 700, 40, 12), (1400, 702, 41, 12), (1797, 702, 57, 11)]

def fill_holes(mask):
    h, w = mask.shape
    return ~flood(~mask, border(h, w))

def cut_cell(sheet, i):
    """Auf Schwarz freistellen: innen deckend, Leuchten aussen als echte Halbtransparenz.
    Ueber Schwarz gelegt ergibt sich wieder genau das Original."""
    cw, ch = sheet.width // 5, sheet.height // 2
    x0, y0 = (i % 5)*cw, (i // 5)*ch
    a = np.asarray(sheet.crop((x0, y0, x0 + cw, y0 + ch))).astype(float)
    peak = a.max(2)
    solid = fill_holes(peak > 105)
    alpha = np.clip((peak - 7) / 105, 0, 1)
    alpha[solid] = 1
    colour = np.where(solid[..., None], a, np.clip(a / np.maximum(alpha, 1/255)[..., None], 0, 255))
    yy, xx = np.nonzero(alpha > 8/255)
    return a, colour, alpha, (x0, y0), (int(xx.min()), int(yy.min()), int(xx.max()) + 1, int(yy.max()) + 1)

def clear_plate(colour, sheet_w, origin, i):
    """Nur die Schrift entfernen: jede Zeile aus den Bandpixeln links und rechts daneben verlaufen lassen."""
    k = sheet_w / 2000
    cx, cy, hw, hh = (v*k for v in PLATES[i])
    x0, x1 = int(cx - origin[0] - hw), int(cx - origin[0] + hw)
    y0, y1 = int(cy - origin[1] - hh), int(cy - origin[1] + hh)
    out = colour.copy()
    for y in range(y0, y1):
        left = np.median(colour[y, x0 - 4:x0], axis=0)
        right = np.median(colour[y, x1:x1 + 4], axis=0)
        t = np.linspace(0, 1, x1 - x0)[:, None]
        out[y, x0:x1] = left*(1 - t) + right*t
    soft = out[y0:y1, x0:x1].copy()
    for _ in range(2):  # Zeilenspruenge glaetten
        soft[1:-1] = (soft[:-2] + 2*soft[1:-1] + soft[2:]) / 4
    out[y0:y1, x0:x1] = soft
    return out, (x0, y0, x1, y1)

def shields_final(sheet, out, app_out):
    cuts = [cut_cell(sheet, i) for i in range(10)]
    side = max(max(b[2] - b[0], b[3] - b[1]) for *_, b in cuts)
    k = N*(1 - 2*PAD) / side
    (out / "mips").mkdir(parents=True, exist_ok=True)
    items = []
    for i, (orig, colour, alpha, origin, box) in enumerate(cuts):
        name = f"lvl_{i+1:02d}.png"
        colour, plate = clear_plate(colour, sheet.width, origin, i)
        art = Image.fromarray(np.dstack([colour, alpha*255]).round().astype(np.uint8), "RGBA").crop(box)
        size = (round(art.width*k), round(art.height*k))
        art = art.convert("RGBa").resize(size, Image.LANCZOS).convert("RGBA")
        sharp = art.convert("RGB").filter(ImageFilter.UnsharpMask(radius=.6, percent=60, threshold=2))
        sharp.putalpha(art.getchannel("A"))
        ox, oy = (N - size[0])//2, (N - size[1])//2
        im = Image.new("RGBA", (N, N))
        im.paste(sharp, (ox, oy))
        px = np.asarray(im).astype(float)
        al = px[..., 3]
        yy, xx = np.nonzero(al > 8)
        bbox = [int(xx.min()), int(yy.min()), int(xx.max()) + 1, int(yy.max()) + 1]
        margin = min(bbox[0], bbox[1], N - bbox[2], N - bbox[3]) / N
        parts = sum(1 for p in label(np.asarray(im.getchannel("A").resize((512, 512))) > 8) if p[4] > 25)
        rect = [int(ox + (plate[0] - box[0])*k), int(oy + (plate[1] - box[1])*k), int((plate[2] - plate[0])*k), int((plate[3] - plate[1])*k)]
        # Vergleich mit der Vorlage: ueber Schwarz, auf Originalgroesse, obere zwei Drittel
        black = Image.new("RGBA", (N, N), (0, 0, 0, 255))
        black.alpha_composite(im)
        back = black.crop((ox, oy, ox + size[0], oy + size[1])).convert("RGB").resize((box[2] - box[0], box[3] - box[1]), Image.LANCZOS)
        top = (box[3] - box[1])*2//3
        diff = float(np.abs(np.asarray(back).astype(float)[:top] - orig[box[1]:box[1] + top, box[0]:box[2]]).mean())
        print(f"{name}: Rand {margin*100:.1f} %  Teile {parts}  Abweichung oben {diff:.2f}/255  label_rect {rect}")
        if margin < .03 or parts != 1 or diff >= 3:
            sys.exit(f"{name}: Grenzwert verfehlt (Rand {margin:.3f}, Teile {parts}, Abweichung {diff:.2f})")
        im.save(out / name, optimize=True)
        for s in (512, 256):
            scaled(im, s).save(out / "mips" / f"lvl_{i+1:02d}_{s}.png", optimize=True)
        scaled(im, 174).save(Path(app_out) / f"emb_{name}", optimize=True)
        scaled(im, 256).save(Path(app_out) / f"emb256_{name}", optimize=True)
        items.append({"file": (out / name).as_posix(), "source": "refs/emblems_v6_final_sheet.jpg", "size": [N, N],
                      "bbox": bbox, "margin": round(margin, 4), "label_rect": rect, "diff_top": round(diff, 3)})
    rows = ",\n".join("    {%d, %d, %d, %d}" % tuple(it["label_rect"]) for it in items)
    Path("include/emblem_layout.h").write_text("/* Erzeugt von tools/emblems.py: Namensfeld je Abzeichen (x, y, b, h im 1024er-Bild). */\n#pragma once\n"
        "static const short EMBLEM_LABEL[10][4] = {\n" + rows + "\n};\n", encoding="utf-8")
    return items

def contact_sheet(out):
    from PIL import ImageFont
    font = lambda s: ImageFont.truetype("assets/fonts/figtree-600.ttf", s)
    cell, head, lab = 512 + 24, 80, 44
    width = 6*cell + 24
    height = head + 2*(cell + lab) + head + (64 + 24 + lab) + head + 3*(cell + lab) + 32
    board = Image.new("RGBA", (width, height), (5, 5, 5, 255))
    d = ImageDraw.Draw(board)
    tiles = []
    def put(path, x, y, size, text, tw):
        im = Image.open(path)
        if im.size[0] != size:
            im = scaled(im, size)
        board.alpha_composite(im.convert("RGBA"), (x, y))
        d.text((x + size/2, y + size + 8), text, font=font(tw), fill=(230, 230, 235), anchor="ma")
        tiles.append((x, y, x + size, y + size + lab))
    y = 0
    d.text((24, y + 24), "SHIELDS 512", font=font(36), fill=(75, 224, 155)); y += head
    for i in range(10):
        put(out / f"lvl_{i+1:02d}.png", 24 + (i % 5)*cell, y + (i//5)*(cell + lab), 512, f"LVL {LEVELS[i]}", 28)
    y += 2*(cell + lab)
    d.text((24, y + 24), "SHIELDS @64 px", font=font(36), fill=(75, 224, 155)); y += head
    for i in range(10):
        put(out / f"lvl_{i+1:02d}.png", 24 + i*160, y, 64, f"LVL {LEVELS[i]}", 18)
    y += 64 + 24 + lab
    d.text((24, y + 24), "EMOJIS 512", font=font(36), fill=(75, 224, 155)); y += head
    for i in range(18):
        put(out / f"emoji_{i+1:02d}.png", 24 + (i % 6)*cell, y + (i//6)*(cell + lab), 512, f"emoji_{i+1:02d}", 28)
    assert all(x0 > 0 and y0 > 0 and x1 < width and y1 < height for x0, y0, x1, y1 in tiles), "Kachel beruehrt den Rand"
    board.convert("RGB").save("dist/emblems_after.png")
    print(f"Kontaktbogen {width}x{height}, {len(tiles)} Kacheln, keine am Rand")

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--sheet", default="refs/level_rewards_sheet_source.jpg")
    ap.add_argument("--out", default="assets/emblems")
    ap.add_argument("--app-out", default="assets/images", help="Kopien, die ins Paket kommen")
    ap.add_argument("--final", default="refs/emblems_v6_final_sheet.jpg", help="freigegebene Abzeichen-Vorlage")
    ap.add_argument("--only-shields", action="store_true", help="Emojis nicht anfassen")
    ap.add_argument("--v1", default="refs/v1", help="v1-Schilde fuer den Schaerfevergleich")
    ap.add_argument("--keep-sticker", action="store_true", help="weissen Aufkleberrand der Emojis behalten")
    args = ap.parse_args()
    sheet = Image.open(args.sheet).convert("RGB")
    shields, emojis = detect(sheet)
    assert len(shields) == 10 and len(emojis) == 18
    out = Path(args.out); out.mkdir(parents=True, exist_ok=True)
    manifest = {"sheet": args.sheet, "items": []}
    def emit(name, box, a, alpha, before, main_c, light_c, family):
        im = finish(a, alpha, main_c, light_c)
        edge = check(im, name)
        im.save(out / name, optimize=True)
        # Kopie in der groessten Zeichengroesse der App (162 Abzeichen, 120 Emoji)
        size = 162 if name.startswith("lvl") else 120
        im.convert("RGBa").resize((size, size), Image.LANCZOS).convert("RGBA").save(Path(args.app_out) / ("emb_" + name), optimize=True)
        px = np.asarray(im).astype(float)
        after = mean_saturation(px[..., :3], px[..., 3])
        manifest["items"].append({"file": (out / name).as_posix(), "source_rect": [int(v) for v in box], "size": list(im.size),
                                  "family": family, "saturation_before": round(before, 4), "saturation_after": round(after, 4),
                                  "edge_rgb_mean": round(edge, 1)})
    manifest["items"] = shields_final(Image.open(args.final).convert("RGB"), out, args.app_out)
    if args.only_shields:  # Eintraege der eingefrorenen Emojis unveraendert uebernehmen
        old = json.loads((out / "manifest.json").read_text(encoding="utf-8"))
        manifest["items"] += [i for i in old["items"] if "emoji_" in i["file"]]
        (out / "manifest.json").write_text(json.dumps(manifest, indent=1), encoding="utf-8")
        contact_sheet(out)
        return
    for slot, src in enumerate(EMOJI_ORDER):
        a, alpha, before = cut_emoji(sheet, emojis[src], args.keep_sticker)
        fam = ["vault", "999", "gbgr", "drfl", "lnd"][slot % 5]
        p = a[alpha > 200]
        hues = p[(p.max(1) - p.min(1) > 90)]
        dom = hues.mean(0) if len(hues) > 50 else rgb("#8d6fe0")
        main_c = "#%02x%02x%02x" % tuple(int(v) for v in np.clip(dom, 40, 255))
        light_c = "#%02x%02x%02x" % tuple(int(v*.45 + 255*.55) for v in np.clip(dom, 40, 255))
        emit(f"emoji_{slot+1:02d}.png", emojis[src], a, alpha, before, main_c, light_c, "eigene Farbe")
    b = np.mean([i["saturation_before"] for i in manifest["items"]])
    c = np.mean([i["saturation_after"] for i in manifest["items"]])
    manifest["mean_saturation"] = {"before": round(float(b), 4), "after": round(float(c), 4), "delta_percent": round(float((c/b - 1)*100), 1)}
    (out / "manifest.json").write_text(json.dumps(manifest, indent=1), encoding="utf-8")
    contact_sheet(out)

if __name__ == "__main__":
    main()
