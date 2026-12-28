"""Misst den Hintergrund wie in der Vorgabe: 12x8 Zellen, 35. Perzentil, Vergleich mit den Referenzen."""
import colorsys, sys
import numpy as np
from PIL import Image

def grid(path):
    a = np.asarray(Image.open(path).convert("RGB").resize((1920, 1080))).astype(float)
    out = []
    for r in range(8):
        for c in range(12):
            cell = a[r*135:(r+1)*135, c*160:(c+1)*160].reshape(-1, 3)
            lum = cell @ [.299, .587, .114]
            sel = cell[np.abs(lum - np.percentile(lum, 35)) < 1.5]
            rgb = sel.mean(0)
            h, s, v = colorsys.rgb_to_hsv(*(rgb/255))
            out.append((r, c, "#%02x%02x%02x" % tuple(int(x) for x in rgb), h*360, v*100))
    return out

pure = np.asarray(Image.open("dist/ambient_only.png").convert("RGB")).astype(float)
def free_cells(shot):
    """Zellen, in denen die App wirklich den Hintergrund zeigt (keine Karte, kaum Text)."""
    a = np.asarray(Image.open(shot).convert("RGB").resize((1920, 1080))).astype(float)
    d = np.abs(a - pure).mean(2)
    return [(r, c) for r in range(8) for c in range(12) if np.mean(d[r*135:(r+1)*135, c*160:(c+1)*160] < 6) > .55]

for name, ref, shot in (("Start", "refs/shader_home_ref.jpg", "dist/preview_home.png"),
                        ("Radio", "refs/shader_radio_ref.jpg", "dist/preview_radio_on.png")):
    A, B, free = grid(ref), grid(shot), free_cells(shot)
    rows = [(x, y) for x, y in zip(A, B) if (x[0], x[1]) in free]
    both = 0
    print(f"== {name}: {len(rows)} freie Zellen (Referenz | App)")
    for (r, c, hx, h, v), (_, _, hx2, h2, v2) in rows:
        dh = abs((h - h2 + 180) % 360 - 180)
        ok = dh <= 15 and abs(v - v2) <= 5
        both += ok
        print(f"  z{r} s{c:2}: {hx} {h:3.0f} {v:4.1f} | {hx2} {h2:3.0f} {v2:4.1f} {'ok' if ok else ''}")
    corner = [v for r, c, _, _, v in B if (c + .5)/12 < .25 and (r + .5)/8 > .80]
    print(f"{name}: {both}/{len(rows)} freie Zellen im Rahmen; unten links Helligkeit max {max(corner):.1f} %")
