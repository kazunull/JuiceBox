"""Package small, source-provided JuiceBox covers and a startup catalog snapshot."""

import argparse
from concurrent.futures import ThreadPoolExecutor
from io import BytesIO
import json
from pathlib import Path
import struct
from threading import Semaphore
from urllib.parse import quote
from urllib.request import Request, urlopen

from PIL import Image, ImageOps

from build_cover_index import base_title, key


ART = "https://juicewrld.io/art/"
ARCHIVE = "https://juicewrldapi.com/juicewrld/files/download/?path="
ROOTS = ("Compilation/1. Released Discography/", "Compilation/2. Unreleased Discography/")
ARCHIVE_LIMIT = Semaphore(3)


def cover_url(source, value):
    return ARCHIVE + quote(value, safe="/") + "&small=true" if source == "A" else ART + value


def hash_url(url):
    value = 14695981039346656037
    for byte in url.encode():
        value = ((value ^ byte) * 1099511628211) & ((1 << 64) - 1)
    return value


def fetch_thumbnail(url):
    request = Request(url, headers={"User-Agent": "JuiceBox (PlayStation 4)"})
    try:
        if url.startswith(ARCHIVE):
            with ARCHIVE_LIMIT, urlopen(request, timeout=9) as response:
                body = response.read(12 * 1024 * 1024)
        else:
            with urlopen(request, timeout=9) as response:
                body = response.read(12 * 1024 * 1024)
        with Image.open(BytesIO(body)) as image:
            thumbnail = ImageOps.contain(ImageOps.exif_transpose(image), (184, 184))
            result = BytesIO()
            thumbnail.convert("RGB").save(result, format="JPEG", quality=83, optimize=True)
            return result.getvalue()
    except (OSError, ValueError, Image.DecompressionBombError):
        return None


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("assets", type=Path)
    parser.add_argument("catalog", type=Path)
    parser.add_argument("projects", type=Path)
    args = parser.parse_args()
    index_path = args.assets / "cover-index.tsv"
    rows = {parts[0]: parts[1:] for line in index_path.read_text(encoding="utf-8").splitlines()
            if not line.startswith("P:") for parts in [line.split("\t")]}
    index = {name: cover_url(source, value) for name, (source, value) in rows.items()}
    files = json.loads(args.catalog.read_text(encoding="utf-8"))["items"]
    catalog = {row["path"]: row["size"] for row in files
               if row["path"].startswith(ROOTS) and row["path"].lower().endswith(".mp3") and row["size"] > 0}
    per_song = {}
    for path in catalog:
        title = Path(path).stem
        exact, base = key(title), key(base_title(title))
        per_song[path] = {index[kind + name] for kind, name in
                          (("T:", exact), ("A:", exact), ("F:", base), ("A:", base))
                          if kind + name in index}
    projects = json.loads(args.projects.read_text(encoding="utf-8"))
    albums = {}
    for item in projects:
        url = item.get("cover") or ""
        if url.startswith(ART):
            albums[key(item["name"])] = url
    rows.update({"P:" + name: ("S", url.removeprefix(ART)) for name, url in albums.items()})
    index_path.write_text(
        "".join(f"{name}\t{source}\t{value}\n" for name, (source, value) in sorted(rows.items())),
        encoding="utf-8", newline="\n")
    urls = {url for name, url in index.items() if not name.startswith("A:")}
    urls.update(url for choices in per_song.values() for url in choices)
    urls.update(albums.values())
    ordered = sorted(urls, key=hash_url)
    with ThreadPoolExecutor(max_workers=14) as pool:
        data = [(url, content) for url, content in zip(ordered, pool.map(fetch_thumbnail, ordered)) if content]
    ready = {url for url, _ in data}
    print(f"Pack {len(data)}/{len(urls)} images. Catalog coverage: {sum(bool(v & ready) for v in per_song.values())}/{len(catalog)}")
    offset = 8 + len(data) * 16
    with (args.assets / "cover-thumbs.bin").open("wb") as file:
        file.write(struct.pack("<4sI", b"JBC1", len(data)))
        for url, content in data:
            file.write(struct.pack("<QII", hash_url(url), offset, len(content)))
            offset += len(content)
        for _, content in data:
            file.write(content)
    seed = {"items": [{"path": path, "size": size} for path, size in sorted(catalog.items())]}
    (args.assets / "catalog.json").write_text(json.dumps(seed, ensure_ascii=False, separators=(",", ":")), encoding="utf-8")


if __name__ == "__main__":
    main()
