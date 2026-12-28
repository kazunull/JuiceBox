import json
import random
import sqlite3
import threading
import unittest
from collections import Counter
from contextlib import closing
from typing import Any
from unittest.mock import patch

import cards
import chat_server as chat
import test_chat_server
from test_cup import WED, at

DAY = "day:2026-12-23"
MONDAY = "2026-12-21"


class CardTest(unittest.TestCase):
    def setUp(self):
        self.db = sqlite3.connect(":memory:")
        self.addCleanup(self.db.close)
        with patch.object(chat.time, "time", return_value=WED):
            chat.initialize(self.db)
        for name in ("Fox", "Bear"):
            self.db.execute("INSERT INTO accounts(name,digest) VALUES(?,?)", (name, name.encode()))

    def call(self, route, data, status=200, name="Fox", now=WED) -> Any:
        got, result = cards.handle(self.db, route, data, name, now)
        self.assertEqual(got, status)
        return result

    def page(self, level: Any = 1, **kw):
        return self.call("/cards", {"level": level}, **kw)

    def open(self, source: Any = DAY, status=200, drawn=None, **kw):
        if drawn:
            with patch.object(cards, "draw", lambda dry: (drawn, dry+1)):
                return self.call("/cards/open", {"source": source}, status, **kw)
        return self.call("/cards/open", {"source": source}, status, **kw)

    def points(self, day, score, name="Fox"):
        self.db.execute("INSERT INTO cup_plays VALUES(?,?,?,?)", (day, name, '{"round":10}', score))

    def test_card_list(self):
        self.assertEqual((len(cards.CARDS), len(set(cards.CARDS)), sum(cards.TIERS), sum(cards.ODDS)), (300, 300, 300, 10000))
        self.assertEqual([cards.tier(n) for n in (1, 160, 161, 250, 251, 290, 291, 300)], [0, 0, 1, 1, 2, 2, 3, 3])

    def test_one_daily_pack_and_midnight(self):
        self.assertEqual(self.page()["packs"], [DAY])
        first = self.open()
        self.assertEqual(self.open(), first)
        self.assertEqual(self.page()["packs"], [])
        late, early = at("2026-12-23T23:59"), at("2026-12-24T00:00")
        self.open("day:2026-12-24", 409, now=late)
        self.assertEqual(self.page(now=early)["packs"], ["day:2026-12-24"])
        self.assertEqual(self.open(now=early), first)        # verlorene Antwort nach Mitternacht
        self.open(DAY, 409, name="Bear", now=early)          # nicht geoeffnet, Tag vorbei

    def test_duplicates_shards_and_craft(self):
        reply = self.open(drawn=[1, 1, 161])
        self.assertEqual(reply["cards"], [[1, 1, 0, 0], [1, 0, 0, 1], [161, 1, 0, 0]])
        self.assertEqual(self.open()["shards"], 1)           # Wiederholung zaehlt nicht doppelt
        self.assertEqual(self.open("day:2026-12-24", drawn=[1, 161, 161], now=WED+86400)["shards"], 1+1+3+3)
        self.call("/cards/craft", {"card": 162}, 409)
        self.assertEqual(self.call("/cards/craft", {"card": 2})["shards"], 3)
        self.assertEqual(self.call("/cards/craft", {"card": 2})["shards"], 3)
        self.assertEqual(self.page()["owned"], [[1, 0], [2, 0], [161, 0]])

    def test_serials(self):
        self.assertEqual(self.open(drawn=[1, 2, 300])["cards"][2], [300, 1, 1, 0])
        self.assertEqual(self.open(drawn=[300, 299, 300], name="Bear")["cards"],
                         [[300, 1, 2, 0], [299, 1, 1, 0], [300, 0, 2, 40]])
        self.db.execute("INSERT INTO accounts(name,digest) VALUES('Owl',x'01')")
        cards.state(self.db, "Owl")
        self.db.execute("UPDATE card_state SET shards=300 WHERE name='Owl'")
        self.assertEqual(self.call("/cards/craft", {"card": 300}, name="Owl")["shards"], 0)
        self.assertEqual(self.page(name="Owl")["owned"], [[300, 0]])
        self.assertEqual(self.open(drawn=[300, 1, 161], name="Owl")["cards"][0], [300, 0, 3, 40])
        self.assertEqual(self.page(name="Owl")["owned"][-1], [300, 3])

    def test_level_packs(self):
        self.assertEqual(self.page(12)["packs"], [DAY, "level:5", "level:10"])
        self.assertEqual(self.page(3)["packs"], [DAY, "level:5", "level:10"])
        self.open("level:15", 409)
        self.open("level:5")
        self.assertEqual(self.page(50)["packs"], [DAY]+[f"level:{n}" for n in range(10, 51, 5)])

    def test_cup_packs(self):
        for day in ("2026-12-14", "2026-12-15", "2026-12-16"):   # Woche vor dem Start
            self.points(day, 1000)
        for day, score in (("2026-12-21", 900), ("2026-12-22", 900), ("2026-12-23", 800)):
            self.points(day, score)
        self.assertEqual(self.page()["packs"], [DAY, f"cup:{MONDAY}:1"])
        self.open("cup:2026-12-14:1", 409)
        self.open(f"cup:{MONDAY}:2", 409)
        self.points("2026-12-24", 1000)
        later = at("2027-01-05T12:00")                       # bleibt auch nach der Woche liegen
        self.assertEqual(self.page(now=later)["packs"], ["day:2027-01-05", f"cup:{MONDAY}:1", f"cup:{MONDAY}:2"])
        self.open(f"cup:{MONDAY}:2", now=later)
        self.db.execute("INSERT INTO cup_reviews VALUES('2026-12-24','Fox','test',0)")
        self.db.execute("INSERT INTO cup_reviews VALUES('2026-12-23','Fox','test',0)")
        self.assertEqual(self.page(now=later)["packs"], ["day:2027-01-05"])   # ungepruefte Runden zaehlen nicht

    def test_favorite(self):
        self.assertEqual(cards.favorite(self.db, "Fox"), [])
        self.call("/cards/favorite", {"card": 1}, 409)
        self.open(drawn=[1, 2, 161])
        self.assertEqual(self.call("/cards/favorite", {"card": 161}), {"favorite": 161})
        self.assertEqual(cards.favorite(self.db, "Fox"), [161, cards.CARDS[160]])
        self.assertEqual(self.page()["favorite"], 161)

    def test_invalid_values(self):
        for level in (None, 0, 51, True, "5"):
            self.page(level, status=400)
        for source in (None, 1, "x"*25):
            self.open(source, 400)
        for source in ("", "day:", "level:7", "level:0", f"cup:{MONDAY}:9", DAY+" "):
            self.open(source, 409)
        for card in (None, 0, 301, True, "1"):
            self.call("/cards/craft", {"card": card}, 400)
            self.call("/cards/favorite", {"card": card}, 400)
        self.assertEqual(self.page()["owned"], [])

    def test_odds(self):
        count, packs = Counter(), 200000
        with patch.object(cards, "RNG", random.Random(999)), patch.object(cards, "PITY", 10**9):
            for _ in range(packs):
                tiers = [cards.tier(card) for card in cards.draw(0)[0]]
                self.assertGreater(max(tiers), 0)
                count.update(tiers)
        self.assertAlmostEqual(count[2]/packs/3, .03, delta=.0015)     # die Selten-Regel erhoeht das nicht
        self.assertAlmostEqual(count[3]/packs/3, .0025, delta=.0005)
        self.assertAlmostEqual(count[0]/packs/3, .63, delta=.005)

    def test_legendary_after_200_packs(self):
        with patch.object(cards.RNG, "choices", side_effect=lambda *_, **__: [0, 1, 0]):
            dry = 0
            for number in range(1, 401):
                drawn, dry = cards.draw(dry)
                self.assertEqual(max(map(cards.tier, drawn)) == 3, number % 200 == 0)


class CardHttpTest(test_chat_server.ServerCase):
    def test_pack_over_http(self):
        self.call("/cards", {"level": 1}, status=401)
        self.call("/cards", token=self.token, status=400)
        page = self.call("/cards", {"level": 5}, self.token)
        self.assertEqual(page["packs"][1:], ["level:5"])
        reply = self.call("/cards/open", {"source": "level:5"}, self.token)
        self.assertEqual(self.call("/cards/open", {"source": "level:5"}, self.token), reply)
        card = reply["cards"][0][0]
        self.call("/cards/favorite", {"card": card}, self.token)
        self.assertEqual(self.call("/cup", token=self.token)["favorite"], [card, cards.CARDS[card-1]])
        self.call("/cards/craft", {"card": 300}, self.token, status=409)
        self.call("/cards/nix", {"card": 300}, self.token, status=404)
        self.admin("--ban", "Fox")
        self.call("/cards", {"level": 5}, self.token, status=423)

    def test_full_collection_fits(self):
        with closing(sqlite3.connect(self.path)) as db, db:
            db.executemany("INSERT INTO card_owned VALUES('Fox',?,99999)", [(n,) for n in range(1, 301)])
        page = self.call("/cards", {"level": 50}, self.token)
        self.assertLess(len(json.dumps(page, separators=(",", ":"))), 40000)

    def test_packs_at_the_same_time(self):
        self.call("/cards", {"level": 50}, self.token)
        with patch.object(cards, "draw", lambda dry: ([1, 1, 161], dry+1)):
            for first in (5, 30):                   # zehn auf einmal: der Server nimmt hoechstens 16 an
                sources = [f"level:{n}" for n in range(first, first+25, 5)]*2
                threads = [threading.Thread(target=self.call, args=("/cards/open", {"source": s}, self.token)) for s in sources]
                for thread in threads:
                    thread.start()
                for thread in threads:
                    thread.join()
        with closing(sqlite3.connect(self.path)) as db:
            self.assertEqual(db.execute("SELECT shards,dry FROM card_state").fetchone(), (1+9*(1+1+3), 10))


if __name__ == "__main__":
    unittest.main()
