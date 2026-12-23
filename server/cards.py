"""999 Sammlung: Song-Karten aus Packs. Der Server zieht und speichert, die App zeigt nur an."""
import json
import secrets
from datetime import date
from pathlib import Path

import cup

CARDS = json.loads(Path(__file__).with_name("cards.json").read_text(encoding="utf-8"))   # Song-IDs, Nummer = Position + 1
TIERS = (160, 90, 40, 10)                 # Standard, Selten, Episch, Legendaer
ODDS = (8000, 1675, 300, 25)              # von 10000, je Karte
SHARDS = (1, 3, 10, 40)                   # Wunschpunkte fuer eine doppelte Karte
COSTS = (5, 15, 50, 300)
PITY = 200                                # spaetestens dieses Pack enthaelt eine Legendaere
MAX_PACKS = 40                            # Packs je Antwort
RNG = secrets.SystemRandom()


def initialize(db, now):
    monday = cup.monday(cup.berlin(now).date()).isoformat()
    db.executescript(f"""
        CREATE TABLE IF NOT EXISTS card_packs(
            name TEXT COLLATE NOCASE, source TEXT, stamp REAL NOT NULL, result TEXT NOT NULL, PRIMARY KEY(name,source));
        CREATE TABLE IF NOT EXISTS card_owned(
            name TEXT COLLATE NOCASE, card INTEGER, serial INTEGER NOT NULL DEFAULT 0, PRIMARY KEY(name,card));
        CREATE TABLE IF NOT EXISTS card_state(
            name TEXT PRIMARY KEY COLLATE NOCASE, shards INTEGER NOT NULL DEFAULT 0, dry INTEGER NOT NULL DEFAULT 0,
            favorite INTEGER NOT NULL DEFAULT 0, level INTEGER NOT NULL DEFAULT 0);
        CREATE TABLE IF NOT EXISTS card_start(id INTEGER PRIMARY KEY CHECK(id=1), monday TEXT NOT NULL);
        INSERT OR IGNORE INTO card_start VALUES(1,'{monday}');
    """)   # im Skript, weil der Aufrufer nichts bestaetigt


def tier(card):
    for index, count in enumerate(TIERS):
        if card <= count:
            return index
        card -= count
    raise ValueError(card)


def pick(index):
    first = sum(TIERS[:index])
    return first+1+RNG.randrange(TIERS[index])


def draw(dry):
    """Drei Kartennummern und die neue Zahl der Packs ohne Legendaere."""
    tiers = RNG.choices(range(4), ODDS, k=3)
    if max(tiers) == 0:
        tiers[2] = 1
    if dry+1 >= PITY and 3 not in tiers:
        tiers[2] = 3
    return [pick(index) for index in tiers], 0 if 3 in tiers else dry+1


def state(db, name):
    db.execute("INSERT OR IGNORE INTO card_state(name) VALUES(?)", (name,))
    return db.execute("SELECT shards,dry,favorite,level FROM card_state WHERE name=?", (name,)).fetchone()


def packs(db, name, now):
    """Offene Packs: Tag, Turnier (aelteste zuerst), Level."""
    opened = {row[0] for row in db.execute("SELECT source FROM card_packs WHERE name=?", (name,))}
    found = [f"day:{cup.berlin(now).date().isoformat()}"]
    start = db.execute("SELECT monday FROM card_start").fetchone()[0]
    weeks = {cup.monday(date.fromisoformat(day)) for (day,) in db.execute(
        "SELECT day FROM cup_plays WHERE name=? AND day>=?", (name, start))}
    for week in sorted(weeks):
        points = next((points for points, who in cup.standings(db, week) if who.lower() == name.lower()), 0)
        found += [f"cup:{week.isoformat()}:{number}" for number, (need, _) in enumerate(cup.MEDALS, 1) if points >= need]
    found += [f"level:{level}" for level in range(5, state(db, name)[3]+1, 5)]
    return [source for source in found if source not in opened]


def favorite(db, name):
    """[Nummer, Song-ID] fuer die Spielerkarte im Turnier, leer ohne Lieblingskarte."""
    row = db.execute("SELECT favorite FROM card_state WHERE name=? AND favorite>0", (name,)).fetchone()
    return [row[0], CARDS[row[0]-1]] if row else []


def overview(db, data, name, now):
    level = data.get("level")
    if type(level) is not int or not 1 <= level <= 50:
        return 400, {}
    shards, _, chosen, _ = state(db, name)
    db.execute("UPDATE card_state SET level=max(level,?) WHERE name=?", (level, name))
    owned = [list(row) for row in db.execute("SELECT card,serial FROM card_owned WHERE name=? ORDER BY card", (name,))]
    return 200, {"cards": CARDS, "tiers": TIERS, "owned": owned, "shards": shards, "favorite": chosen,
                 "packs": packs(db, name, now)[:MAX_PACKS]}


def collect(db, name, card):
    """Legt eine gezogene Karte ab: [Nummer, neu, Seriennummer, Wunschpunkte]."""
    index = tier(card)
    row = db.execute("SELECT serial FROM card_owned WHERE name=? AND card=?", (name, card)).fetchone()
    serial = row[0] if row else 0
    if index == 3 and not serial:
        serial = 1+db.execute("SELECT coalesce(max(serial),0) FROM card_owned WHERE card=?", (card,)).fetchone()[0]
    db.execute("INSERT OR REPLACE INTO card_owned VALUES(?,?,?)", (name, card, serial))
    return [card, int(not row), serial, SHARDS[index] if row else 0]


def open_pack(db, data, name, now):
    source = data.get("source")
    if not isinstance(source, str) or len(source) > 24:
        return 400, {}
    shards, dry, _, _ = state(db, name)
    row = db.execute("SELECT result FROM card_packs WHERE name=? AND source=?", (name, source)).fetchone()
    if row:                                # Antwort ging verloren: dieselben Karten noch einmal
        return 200, {"source": source, "cards": json.loads(row[0]), "shards": shards}
    if source not in packs(db, name, now):
        return 409, {}
    numbers, dry = draw(dry)
    result = [collect(db, name, card) for card in numbers]
    shards += sum(card[3] for card in result)
    db.execute("INSERT INTO card_packs VALUES(?,?,?,?)", (name, source, now, json.dumps(result)))
    db.execute("UPDATE card_state SET shards=?,dry=? WHERE name=?", (shards, dry, name))
    return 200, {"source": source, "cards": result, "shards": shards}


def craft(db, card, name):
    shards = state(db, name)[0]
    if db.execute("SELECT 1 FROM card_owned WHERE name=? AND card=?", (name, card)).fetchone():
        return 200, {"shards": shards}     # Antwort ging verloren: nichts doppelt abziehen
    shards -= COSTS[tier(card)]
    if shards < 0:
        return 409, {}
    db.execute("INSERT INTO card_owned VALUES(?,?,0)", (name, card))
    db.execute("UPDATE card_state SET shards=? WHERE name=?", (shards, name))
    return 200, {"shards": shards}


def choose(db, card, name):
    if not db.execute("SELECT 1 FROM card_owned WHERE name=? AND card=?", (name, card)).fetchone():
        return 409, {}
    state(db, name)
    db.execute("UPDATE card_state SET favorite=? WHERE name=?", (card, name))
    return 200, {"favorite": card}


def handle(db, route, data, name, now):
    if not db.in_transaction:              # Wunschpunkte und Pechzaehler duerfen sich nicht ueberholen
        db.execute("BEGIN IMMEDIATE")
    if route == "/cards":
        return overview(db, data, name, now)
    if route == "/cards/open":
        return open_pack(db, data, name, now)
    card = data.get("card")
    if type(card) is not int or not 1 <= card <= len(CARDS):
        return 400, {}
    return craft(db, card, name) if route == "/cards/craft" else choose(db, card, name)
