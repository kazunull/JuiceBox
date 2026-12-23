"""Erzeugt server/cup_songs.json aus dem Katalog der App. Aufruf: python tools/cup_songs.py"""
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
RELEASED = "Compilation/1. Released Discography/"

songs = []
for item in json.loads((ROOT / "assets/images/music-index.json").read_text(encoding="utf-8"))["items"]:
    path = item["path"]
    # Titel wie parse_catalog() in src/music_api.c
    title = item["title"] if item.get("id") and item.get("title") else path.rsplit("/", 1)[1].rsplit(".", 1)[0]
    if path.startswith(RELEASED) and path.lower().endswith((".mp3", ".wav")) and len(title) <= 40:
        songs.append([path, title])
songs.sort()
assert len(songs) >= 200, "Katalog unvollstaendig"
(ROOT / "server/cup_songs.json").write_text(
    json.dumps(songs, ensure_ascii=False, indent=0) + "\n", encoding="utf-8", newline="\n")
print(f"{len(songs)} Titel")
