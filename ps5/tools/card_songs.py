"""Prueft tools/card_picks.json und schreibt server/cards.json (Reihenfolge = Kartennummer).

Nach der Veroeffentlichung darf sich keine Karte mehr aendern: Spieler besitzen Nummern.
"""
import io
import json
import struct
import sys
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT/"server"))
from cup import base

TIERS = {"common": 160, "rare": 90, "epic": 40, "legendary": 10}
IMAGES = ROOT/"assets/images"


def covers():
    """Song-ID -> Cover-Bild, soweit es im Paket liegt."""
    raw = (IMAGES/"cover-thumbs.bin").read_bytes()
    packed = {key: raw[start:start+size] for key, start, size in
              struct.iter_unpack("<QII", raw[8:8+16*struct.unpack("<I", raw[4:8])[0]])}
    found = {}
    for line in (IMAGES/"cover-index.tsv").read_text(encoding="utf-8").splitlines():
        key, _, file = line.split("\t")
        url = ("https://juicewrld.io/" if file.startswith("media/") else "https://juicewrld.io/art/")+file
        value = 14695981039346656037
        for c in url.encode():
            value = ((value ^ c)*1099511628211) & (2**64-1)
        if key.startswith("I:") and value in packed:
            found[key[2:]] = packed[value]
    return found


def look(image):
    """Farben und Kanten eines Covers, klein genug zum Vergleichen."""
    picture = Image.open(io.BytesIO(image)).convert("RGB")
    grey = np.asarray(picture.convert("L").resize((17, 16), Image.Resampling.BOX), float)
    return np.asarray(picture.resize((16, 16), Image.Resampling.BOX), float), grey[:, 1:] > grey[:, :-1]


def same_cover(a, b):
    """Auch dasselbe Bild in anderer Groesse, Farbe oder mit anderem Schriftzug."""
    color = np.sqrt(((a[0]-b[0])**2).mean())
    edges = (a[1] != b[1]).sum()
    return bool(edges < 45 and color < 80 or color < 28 and edges < 100)


def main():
    picks = json.loads((ROOT/"tools/card_picks.json").read_text(encoding="utf-8"))
    songs = {s["id"]: s["title"] for s in json.loads((IMAGES/"music-index.json").read_text(encoding="utf-8"))["items"]}
    with_cover, ids, titles, looks = covers(), [], {}, []
    for tier, count in TIERS.items():
        assert len(picks[tier]) == count, f"{tier}: {len(picks[tier])} statt {count}"
        for song, title in picks[tier]:
            assert songs.get(song) == title, f"nicht im Katalog: {song} / {title}"
            assert song in with_cover, f"ohne Cover: {title}"
            assert base(title) not in titles, f"doppelt: {title} und {titles[base(title)]}"
            titles[base(title)] = title
            new = look(with_cover[song])
            for other, old in looks:
                assert not same_cover(new, old), f"gleiches Cover: {title} und {other}"
            looks.append((title, new))
            ids.append(song)
    (ROOT/"server/cards.json").write_text(json.dumps(ids, indent=0)+"\n", encoding="utf-8", newline="\n")
    print(len(ids), "Karten")


if __name__ == "__main__":
    main()
