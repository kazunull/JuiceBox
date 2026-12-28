"""Build the on-console artwork lookup from JuiceWRLD.io API JSON snapshots."""

import argparse
from collections import defaultdict
import json
from pathlib import Path
import re


VERSION_SUFFIX = re.compile(r"\s*(?:\[v\d[\d.]*\]|\(v\d[\d.]*\))$", re.IGNORECASE)
ART = re.compile(r"https://juicewrld\.io/art/([\w.-]+)", re.ASCII)


def key(title):
    return "".join(c.lower() if c.isascii() else c for c in title
                   if c.isalnum() or not c.isascii())


def base_title(title):
    return VERSION_SUFFIX.sub("", title)


def artwork(url):
    match = ART.fullmatch(url or "")
    return match.group(1) if match and match.group(1) not in {".", ".."} else ""


def make_index(songs, covers, projects, eras, files):
    by_id = {song["id"]: song for song in songs}
    families = {sid: song.get("family") or sid for sid, song in by_id.items()}
    shared = {artwork(item.get("cover")) for item in projects + eras}
    art_families = defaultdict(set)
    for sid, song in by_id.items():
        art_families[artwork(song.get("cover"))].add(families[sid])
    for cover in covers:
        sid = cover.get("songId")
        if sid in families:
            art_families[artwork(cover.get("image"))].add(families[sid])
    shared.update(name for name, owners in art_families.items() if len(owners) > 1)

    exact = {}
    for cover in sorted(covers, key=lambda a: (not a.get("main"), not a.get("primary"), a["id"])):
        sid = cover.get("songId")
        name = artwork(cover.get("image"))
        if sid in by_id and name and name not in shared and not cover.get("official"):
            exact.setdefault(sid, ("C", name))
    for sid, song in by_id.items():
        name = artwork(song.get("cover"))
        if name and name not in shared:
            exact.setdefault(sid, ("S", name))

    family_art = {}
    for sid, (source, name) in sorted(exact.items(), key=lambda item: (
            item[1][0] != "C",
            VERSION_SUFFIX.search(by_id[item[0]]["title"]) is not None, item[0])):
        family_art.setdefault(families[sid], ("F", name))

    index = {}
    title_ids = defaultdict(set)
    alias_families = defaultdict(set)
    for sid, song in by_id.items():
        family = families[sid]
        selected = exact.get(sid) or family_art.get(family)
        if selected:
            index["I:" + sid] = selected
        title_ids[key(song["title"])].add(sid)
        for alias in (family, base_title(song["title"])):
            alias_families[key(alias)].add(family)

    for name, ids in title_ids.items():
        owners = {families[sid] for sid in ids}
        if name and len(owners) == 1:
            selected = index.get("I:" + next(iter(ids))) if len(ids) == 1 else family_art.get(next(iter(owners)))
            if selected:
                index["T:" + name] = selected
    for name, owners in alias_families.items():
        # A family alias must agree with any exact title using the same key.
        owners |= {families[sid] for sid in title_ids.get(name, ())}
        if name and len(owners) == 1:
            selected = family_art.get(next(iter(owners)))
            if selected:
                index["F:" + name] = selected
    artists = {"raiden": 0, "rashy": 1}
    archive = {}
    for entry in files:
        path = entry["path"]
        parts = path.split("/")
        if len(parts) != 3 or parts[0] != "Cover Arts" or parts[1] == "Official Covers" or any(c in path for c in "\t\r\n"):
            continue
        title, dot, extension = parts[2].rpartition(".")
        if not dot or extension.lower() not in {"jpg", "jpeg", "png", "webp"}:
            continue
        name = key(title)
        if len(name) < 3 or (len(name) < 5 and len(alias_families[name]) != 1) or len({families[sid] for sid in title_ids.get(name, ())}) > 1:
            continue
        candidate = (artists.get(parts[1].lower(), 2), path)
        if name not in archive or candidate < archive[name]:
            archive[name] = candidate
    for name, (_, path) in archive.items():
        index["A:" + name] = ("A", path)
    for sid, song in by_id.items():
        fallback = index.get("A:" + key(song["title"]))
        current = index.get("I:" + sid)
        if fallback and (not current or current[0] == "F"):
            index["I:" + sid] = fallback
    return index


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("snapshots", type=Path, help="directory with songs, covers, projects and eras JSON arrays")
    parser.add_argument("output", type=Path)
    parser.add_argument("catalog", type=Path, help="provider's files/list-all JSON response")
    args = parser.parse_args()
    rows = [json.loads((args.snapshots / f"{name}.json").read_text(encoding="utf-8"))
            for name in ("songs", "covers", "projects", "eras")]
    files = json.loads(args.catalog.read_text(encoding="utf-8"))["items"]
    index = make_index(*rows, files)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with args.output.open("w", encoding="utf-8", newline="\n") as f:
        for lookup, (source, filename) in sorted(index.items()):
            f.write(f"{lookup}\t{source}\t{filename}\n")
    print(f"{len(index)} artwork lookups from {len(rows[0])} versions and {len(rows[1])} community art entries")


if __name__ == "__main__":
    main()
