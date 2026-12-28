"""Schneidet die Kartenbilder des Entwurfs fuer die App zu (braucht OpenCV).

python tools/card_art.py <Ordner mit f_*.png> assets/images
Das Coverfenster wird durchsichtig: Die App malt zuerst das Cover, dann den Rahmen darueber.
"""
import sys
from pathlib import Path

import cv2
import numpy as np

SRC, OUT = map(Path, sys.argv[1:3])


def read(name):
    return cv2.imread(str(SRC/f"f_{name}.png"), cv2.IMREAD_UNCHANGED)


def rounded(shape, x, y, w, h, r):
    """Weiche Maske 0..1 fuer ein abgerundetes Rechteck."""
    k, mask = 8, np.zeros((shape[0]*8, shape[1]*8), np.uint8)
    x, y, w, h, r = (round(v*k) for v in (x, y, w, h, r))
    cv2.rectangle(mask, (x+r, y), (x+w-r, y+h), 255, -1)
    cv2.rectangle(mask, (x, y+r), (x+w, y+h-r), 255, -1)
    for cx, cy in ((x+r, y+r), (x+w-r, y+r), (x+r, y+h-r), (x+w-r, y+h-r)):
        cv2.circle(mask, (cx, cy), r, 255, -1)
    return cv2.resize(mask, (shape[1], shape[0]), interpolation=cv2.INTER_AREA)/255


def save(name, image):
    cv2.imwrite(str(OUT/f"card_{name}.png"), image, [cv2.IMWRITE_PNG_COMPRESSION, 9])


for name in ("common", "rare", "epic", "legendary"):
    art = read(name)
    h, w = art.shape[:2]
    if name == "legendary":             # leeres Nummernschild weg, die App malt es nur bei Seriennummern
        hole = np.zeros((h, w), np.uint8)
        hole[24:64, 282:368] = 255
        art[:, :, :3] = cv2.inpaint(art[:, :, :3], hole, 7, cv2.INPAINT_TELEA)
    window = rounded(art.shape, .076*w, .1195*h, .846*w, .564*h, 10)
    art[:, :, 3] = (art[:, :, 3]*(1-window)).round()
    save(name, art)

back = read("back")
hsv = cv2.cvtColor(back[:, :, :3], cv2.COLOR_BGR2HSV).astype(np.float32)
gold = np.clip((np.minimum(hsv[:, :, 0]/4, (45-hsv[:, :, 0])/8)), 0, 1)       # nur der goldene Rahmen, nicht das Logo
h, w = back.shape[:2]
gold *= 1-rounded(back.shape, .24*w, .28*h, .52*w, .4*h, 20)
for name, hue, saturation in (("back", 90, .25), ("back_epic", 141, 1.0)):
    tint = hsv.copy()
    tint[:, :, 0], tint[:, :, 1] = hue, tint[:, :, 1]*saturation
    tint = cv2.cvtColor(tint.astype(np.uint8), cv2.COLOR_HSV2BGR)
    out = back.copy()
    out[:, :, :3] = (back[:, :, :3]*(1-gold[..., None])+tint*gold[..., None]).round()
    save(name, out)
save("back_legendary", back)
save("pack", read("pack"))
for side, angle in (("l", 8.7), ("r", -8.7)):
    art = cv2.copyMakeBorder(read(f"pack_{side}"), 40, 40, 50, 50, cv2.BORDER_CONSTANT, value=(0, 0, 0, 0))
    art[:, :, :3] = art[:, :, :3]*(art[:, :, 3:] > 0)
    h, w = art.shape[:2]
    save(f"pack_{side}", cv2.warpAffine(art, cv2.getRotationMatrix2D((w/2, h/2), angle, 1), (w, h), flags=cv2.INTER_AREA))
