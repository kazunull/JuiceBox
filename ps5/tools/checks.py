"""Abschlusspruefung der UI-Runde: Sticker-Namen und Hintergruende. Aufruf im Projektordner."""
import json, re, sys, colorsys
from pathlib import Path
from PIL import Image
sys.path.insert(0, "server")
import chat_server

import subprocess
subprocess.run([sys.executable, "tools/i18n_check.py"], check=True)

OLD = [o for o, n in chat_server.ALIASES]
man = [e["code"] for e in json.loads(Path("assets/emojis/manifest.json").read_text(encoding="utf-8"))["emojis"]]
app = re.findall(r'\{"(:[a-z]+:)",\d+\}', Path("src/emoji.c").read_text(encoding="utf-8"))
assert len(set(man)) == 18 and man == app and [c.strip(":") for c in man] == list(chat_server.LEVELS), "Sticker-Listen weichen ab"
hits = []
for root in ("src", "include", "tools", "server", "assets", "docs", "JuiceBox Wiki"):
    for p in Path(root).rglob("*"):
        if p.suffix in (".c", ".h", ".py", ".md", ".json") and p.name != "checks.py":
            t = p.read_text(encoding="utf-8", errors="ignore")
            hits += [f"{p}: :{o}:" for o in OLD if f":{o}:" in t]
assert not hits, hits
print(f"Sticker: 18 eindeutige Codes, App = Server = Manifest, alte Codes im Projekt: 0, Umschreibungen: {len(OLD)}")

# 40 Hintergrundpunkte je Bildschirm, ausserhalb der Karten
def strip(y, x0, x1, n): return [(x0 + (x1 - x0)*i//(n - 1), y) for i in range(n)]
SCREENS = {
    "999 Modus":  ("dist/preview_extras.png",  strip(110, 620, 1890, 14) + strip(178, 620, 1890, 13) + strip(918, 380, 1890, 13)),
    "Level":      ("dist/preview_level.png",   strip(20, 30, 1890, 14) + strip(140, 300, 990, 13) + strip(1005, 30, 1890, 13)),
    "Universum":  ("dist/preview_universe.png", strip(125, 30, 1890, 14) + strip(960, 30, 1890, 13) + strip(1000, 620, 1890, 13)),
}
failed = False
for name, (file, points) in SCREENS.items():
    im = Image.open(file).convert("RGB")
    px = [im.getpixel(p) for p in points]
    sat = 100*sum(colorsys.rgb_to_hsv(*(c/255 for c in p))[1] for p in px)/len(px)
    lum = [0.299*r + 0.587*g + 0.114*b for r, g, b in px]
    ok = sat >= 8 or max(lum) - min(lum) >= 12
    failed |= not ok
    print(f"{name}: {len(px)} Punkte, Saettigung {sat:.1f} %, Helligkeitsspanne {max(lum)-min(lum):.1f}, {'ok' if ok else 'ZU FLACH'}")
sys.exit(1 if failed else 0)
