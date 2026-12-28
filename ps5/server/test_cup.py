import json
import pathlib
import sqlite3
import unittest
from contextlib import closing
from datetime import datetime, timedelta, timezone
from unittest.mock import patch

import chat_server as chat
import cup
import test_chat_server


def at(text):
    """Deutsche Ortszeit im Winter -> Unixzeit."""
    return datetime.fromisoformat(text).replace(tzinfo=timezone(timedelta(hours=1))).timestamp()


WED = at("2026-12-23T12:00")
WED_DAY = datetime(2026, 12, 23).date()


class CupTest(unittest.TestCase):
    def setUp(self):
        self.db = sqlite3.connect(":memory:")
        self.addCleanup(self.db.close)
        chat.initialize(self.db)
        for name in ("Fox", "Bear", "Owl"):
            self.db.execute("INSERT INTO accounts(name,digest) VALUES(?,?)", (name, name.encode()))

    def call(self, route, data=None, name="Fox", now=WED, status=200):
        got, result = cup.handle(self.db, route, data or {}, name, now)
        self.assertEqual(got, status)
        return result

    def correct(self, day="2026-12-23", name="Fox"):
        """Richtige Antworten in der Reihenfolge dieses Spielers."""
        when = datetime.fromisoformat(day).date()
        state, _ = cup.load(self.db, when, name)
        return [cup.shown(self.db, when, state, i)[2] for i in range(10)]

    def paths(self, day="2026-12-23"):
        return {q["path"] for q in json.loads(
            self.db.execute("SELECT questions FROM cup_days WHERE day=?", (day,)).fetchone()[0])}

    def answer(self, seq, number, pick, status=200, day="2026-12-23", **kw):
        return self.call("/cup/answer", {"day": day, "seq": seq, "round": number, "pick": pick}, status=status, **kw)

    def score(self, name, day, points):
        self.db.execute("INSERT INTO cup_plays VALUES(?,?,?,?)", (day, name, json.dumps(
            {"seq": 10, "round": 10, "long": 0, "missed": -1, "last": None}), points))

    def play(self, name, seconds, now=WED, right=10):
        """Ganze Runde, jede Antwort nach so vielen Sekunden."""
        reply = {}
        for i in range(10):
            start = self.call("/cup/start", name=name, now=now)
            good = self.correct(name=name)[i]
            if i >= right:
                self.answer(start["seq"]+1, i, -1, name=name, now=now)
                start["seq"] += 1
                good ^= 1
            now += seconds
            reply = self.answer(start["seq"]+1, i, good, name=name, now=now)
        return reply

    def test_same_songs_own_order(self):
        orders = set()
        for name in ("Fox", "Bear", "Owl"):
            self.call("/cup/start", name=name)
            state, _ = cup.load(self.db, WED_DAY, name)
            seen = [cup.shown(self.db, WED_DAY, state, i) for i in range(10)]
            self.assertEqual({path for path, _, _ in seen}, self.paths())
            for path, answers, correct in seen:
                self.assertEqual(answers[correct], dict(cup.SONGS)[path])
                self.assertEqual(len({cup.base(t) for t in answers}), 4)
            orders.add(json.dumps(seen))
        self.assertEqual(len(orders), 3)

    def test_start_reveals_one_question_without_song(self):
        start = cup.handle(self.db, "/cup/start", {}, "Fox", WED, b"geheim")[1]
        self.assertEqual(list(start), ["day", "seq", "round", "long", "missed", "score", "left", "question"])
        code, answers = start["question"]
        self.assertRegex(code, "^[0-9a-f]{32}$")
        self.assertEqual(len(answers), 4)
        text = json.dumps(start)
        for path in self.paths():
            self.assertNotIn(path, text)
        for hidden in ("correct", "order", "mix", "Compilation"):
            self.assertNotIn(hidden, text)
        state, _ = cup.load(self.db, WED_DAY, "Fox")
        path = cup.shown(self.db, WED_DAY, state, 0)[0]
        self.assertEqual(code, cup.song_code(b"geheim", WED_DAY, "Fox", 0, path))
        self.assertEqual([p for p, _ in cup.SONGS if cup.song_code(b"geheim", WED_DAY, "Fox", 0, p) == code], [path])
        self.assertNotIn(code, [cup.song_code(b"", WED_DAY, "Fox", 0, p) for p, _ in cup.SONGS])
        self.assertNotEqual(code, cup.song_code(b"geheim", WED_DAY, "Bear", 0, path))

    def test_next_question_only_after_answer(self):
        first = self.call("/cup/start")["question"]
        self.assertEqual(self.call("/cup/start")["question"], first)
        good = self.correct()
        self.answer(1, 0, good[0])
        self.answer(2, 1, good[1], 409)          # Frage 2 wurde noch nicht abgerufen
        self.assertNotEqual(self.call("/cup/start")["question"], first)
        self.answer(2, 1, good[1])

    def test_time_limit(self):
        self.assertEqual(self.call("/cup/start")["left"], 60)
        self.assertEqual(self.call("/cup/start", now=WED+20)["left"], 40)     # erneuter Abruf gibt keine Zeit
        good = self.correct()
        self.assertEqual(self.answer(1, 0, -1, now=WED+30)["result"], "long")
        self.assertEqual(self.call("/cup/start", now=WED+63)["left"], 0)
        late = self.answer(2, 0, good[0], now=WED+66)
        self.assertEqual((late["result"], late["correct"], late["score"], late["round"]), ("late", good[0], 0, 1))
        self.assertEqual(self.answer(2, 0, good[0], now=WED+67), late)        # wiederholt: nichts doppelt
        self.assertEqual(self.call("/cup/start", now=WED+500)["left"], 60)    # Pause zwischen Fragen ist frei
        self.assertEqual(self.answer(3, 1, good[1], now=WED+564)["score"], 100)
        self.call("/cup/start", now=WED+600)
        self.assertEqual(self.answer(4, 2, -2, now=WED+660)["result"], "late")

    def test_closed_app_loses_one_question(self):
        self.call("/cup/start")
        for now in (WED+66, WED+67):
            again = self.call("/cup/start", now=now)
            self.assertEqual((again["round"], again["score"], again["seq"]), (1, 0, 0))
        self.answer(1, 0, 0, 409, now=WED+68)
        self.answer(1, 1, self.correct()[1], now=WED+68)
        self.assertEqual(self.call("/cup/start", now=WED+7200)["round"], 2)

    def test_last_question_expires(self):
        self.play("Fox", 5, right=9)
        self.assertEqual(self.call("/cup/start", now=WED+900)["question"], [])
        for i in range(9):
            seq = self.call("/cup/start", name="Bear")["seq"]
            self.answer(seq+1, i, self.correct(name="Bear")[i], name="Bear", now=WED+5)
        self.call("/cup/start", name="Bear", now=WED+10)
        end = self.call("/cup/start", name="Bear", now=WED+100)
        self.assertEqual((end["round"], end["left"], end["question"], end["score"]), (10, 0, [], 900))

    def test_one_account_per_console(self):
        for name, console in (("Fox", b"a"), ("Bear", b"a"), ("Owl", b"b")):
            self.db.execute("INSERT INTO installations VALUES(?,?)", (name, console))
        self.call("/cup/start")
        self.call("/cup/start", name="Bear", status=409)
        self.assertEqual(self.call("/cup", name="Bear")["round"], -1)
        self.call("/cup/start", name="Owl")
        self.call("/cup/start")
        self.call("/cup/start", name="Bear", now=at("2026-12-28T12:00"))      # neue Woche, neue Wahl
        self.call("/cup/start", name="Fox", now=at("2026-12-28T13:00"), status=409)

    def test_bot_round_waits_for_review(self):
        self.assertIn("Fox", self.play("Fox", .2)["_notify"])
        self.assertNotIn("_notify", self.play("Bear", 3))
        self.assertNotIn("_notify", self.play("Owl", .2, right=4))            # blind geraten faellt nicht auf
        page = self.call("/cup")
        self.assertEqual([row[1] for row in page["table"]], ["Bear", "Owl"])
        self.assertEqual((page["review"], page["rank"], page["score"]), (1, 0, 1000))
        self.assertEqual(self.call("/cup", name="Bear")["review"], 0)
        self.assertTrue(cup.judge(self.db, "Fox", "2026-12-23", False))
        self.assertEqual(self.call("/cup")["review"], 2)
        self.assertTrue(cup.judge(self.db, "Fox", "2026-12-23", True))
        page = self.call("/cup")
        self.assertEqual((page["review"], page["week"]), (0, 1000))
        self.assertTrue(cup.judge(self.db, "Bear", "2026-12-23", False))      # auch ohne automatischen Verdacht
        self.assertEqual([row[1] for row in self.call("/cup")["table"]], ["Fox", "Owl"])
        self.assertFalse(cup.judge(self.db, "Nobody", "2026-12-23", True))

    def test_round_from_before_the_update(self):
        cup.questions(self.db, WED_DAY)
        self.db.execute("INSERT INTO cup_plays VALUES('2026-12-23','Fox',?,100)", (json.dumps(
            {"seq": 1, "round": 1, "long": 0, "missed": -1, "last": None}),))
        self.assertEqual(self.call("/cup/start")["round"], 1)
        self.assertEqual(self.answer(2, 1, self.correct()[1])["score"], 200)

    def test_versions_share_base(self):
        self.assertEqual(cup.base("Lucid Dreams"), cup.base("lucid dreams (forget me)"))
        self.assertNotEqual(cup.base("(Intro)"), "")

    def test_perfect_round_and_single_attempt(self):
        for i in range(10):
            self.call("/cup/start")
            pick = self.correct()[i]
            reply = self.answer(i+1, i, pick, now=WED+3)
            self.assertEqual((reply["result"], reply["score"], reply["round"]), ("right", 100*(i+1), i+1))
        again = self.call("/cup/start")
        self.assertEqual((again["round"], again["score"]), (10, 1000))
        self.answer(11, 10, 0, 409)
        self.answer(11, 9, 0, 409)
        page = self.call("/cup")
        self.assertEqual((page["round"], page["score"], page["week"], page["rank"]), (10, 1000, 1000, 1))
        self.assertEqual(page["days"], [["2026-12-23", 1000, 1]])

    def test_retry_long_and_resume(self):
        self.call("/cup/start")
        good = self.correct()
        bad = (good[0]+1) % 4
        reply = self.answer(1, 0, bad)
        self.assertEqual((reply["result"], reply["correct"], reply["round"]), ("retry", -1, 0))
        resumed = self.call("/cup/start")
        self.assertEqual((resumed["seq"], resumed["long"], resumed["missed"]), (1, 1, bad))
        self.answer(2, 0, bad, 400)
        self.answer(2, 0, -1, 400)
        self.assertEqual(self.answer(2, 0, good[0])["score"], 50)
        self.call("/cup/start")
        self.assertEqual(self.answer(3, 1, -1)["result"], "long")
        self.assertEqual(self.call("/cup/start")["long"], 1)
        reply = self.answer(4, 1, (good[1]+1) % 4)
        self.assertEqual((reply["result"], reply["correct"], reply["score"]), ("wrong", good[1], 50))
        self.assertEqual(self.call("/cup/start")["long"], 0)

    def test_repeated_action_counts_once(self):
        self.call("/cup/start")
        good = self.correct()
        first = self.answer(1, 0, good[0])
        self.assertEqual(self.answer(1, 0, good[0]), first)
        self.answer(1, 0, (good[0]+1) % 4, 409)
        self.answer(3, 1, good[1], 409)
        self.assertEqual(self.call("/cup/start")["score"], 100)

    def test_invalid_values_change_nothing(self):
        self.answer(1, 0, 0, 409)
        self.call("/cup/start")
        for seq, number, pick in ((True, 0, 0), (1, "0", 0), (1, 0, 4), (1, 0, -3), (1, 0, None), (1, 0, 1.0)):
            self.answer(seq, number, pick, 400)
        self.call("/cup/answer", {}, status=400)
        self.answer(1, 0, 0, 409, day="2026-12-22")
        self.assertEqual(self.call("/cup/start")["seq"], 0)

    def test_midnight_grace(self):
        late, grace, over = at("2026-12-23T23:59"), at("2026-12-24T00:14"), at("2026-12-24T00:15")
        self.call("/cup/start", now=late)
        self.answer(1, 0, self.correct()[0], now=late+30)
        self.assertEqual(self.call("/cup/start", now=grace)["day"], "2026-12-23")
        self.assertEqual(self.call("/cup", now=grace)["days"], [["2026-12-23", 100, 0]])
        self.assertEqual(self.answer(2, 1, -1, now=grace+30)["result"], "long")
        self.answer(3, 1, 0, 409, now=over)
        self.assertEqual(self.call("/cup/start", now=over)["day"], "2026-12-24")
        self.assertEqual(self.call("/cup", now=over)["days"][0], ["2026-12-23", 100, 1])
        self.assertEqual(self.call("/cup/start", name="Bear", now=grace)["day"], "2026-12-24")

    def test_clock(self):
        for utc, local in (("2026-03-29T00:59", "2026-03-29T01:59"), ("2026-03-29T01:00", "2026-03-29T03:00"),
                           ("2026-10-25T00:59", "2026-10-25T02:59"), ("2026-10-25T01:00", "2026-10-25T02:00")):
            stamp = datetime.fromisoformat(utc+"+00:00").timestamp()
            self.assertEqual(cup.berlin(stamp).isoformat(timespec="minutes"), local)
        self.assertEqual(self.call("/cup", now=at("2026-12-27T23:59"))["left"], 60)
        # Woche mit Zeitumstellung: Samstag 12 Uhr Sommerzeit bis Montag 0 Uhr Winterzeit
        self.assertEqual(self.call("/cup", now=at("2026-10-24T11:00"))["left"], 37*3600)

    def test_best_five_ties_and_medals(self):
        for day, points in zip(range(21, 28), (100, 900, 900, 900, 900, 900, 200)):
            self.score("Fox", f"2026-12-{day}", points)
        for day in range(21, 26):
            self.score("Bear", f"2026-12-{day}", 900)
        self.score("Owl", "2026-12-21", 1000)
        self.score("Owl", "2026-12-20", 1000)
        page = self.call("/cup", name="Owl", now=at("2026-12-27T12:00"))
        self.assertEqual(page["table"], [[1, "Bear", 4500, 0], [1, "Fox", 4500, 0], [3, "Owl", 1000, 0]])
        self.assertEqual((page["name"], page["rank"], page["week"]), ("Owl", 3, 1000))
        self.assertEqual(page["weeks"], [["2026-12-14", 1000, 0], ["2026-12-21", 1000, 0]])
        monday = self.call("/cup", name="Fox", now=at("2026-12-28T00:05"))
        self.assertEqual(monday["weeks"], [["2026-12-21", 4500, 3], ["2026-12-28", 0, 0]])
        self.assertEqual(page["medals"], ((2500, 500), (3500, 500), (4300, 1000)))

    def test_table_shows_levels(self):
        self.score("Fox", "2026-12-21", 900)
        self.score("Bear", "2026-12-21", 800)
        self.db.execute("INSERT INTO messages(name,level,text) VALUES('Fox',7,'a'),('Fox',8,'b')")

        def levels():
            return [row[3] for row in self.call("/cup")["table"]]
        self.assertEqual(levels(), [8, 0])
        self.call("/cup/start", {"level": 50})
        self.assertEqual(levels(), [50, 0])
        for bad in (0, 51, -1, True, "9", None, 9.0, [9]):
            self.call("/cup/start", {"level": bad})
        self.assertEqual(levels(), [50, 0])
        self.call("/cup/start", {"level": 12}, name="Bear")
        self.assertEqual(levels(), [50, 12])

    def test_champion_needs_bronze_and_no_ban(self):
        now = at("2026-12-28T12:00")
        self.score("Owl", "2026-12-21", 1000)
        self.assertEqual(self.call("/cup", now=now)["champions"], [])
        for day in (21, 22, 23):
            self.score("Fox", f"2026-12-{day}", 900)
            self.score("Bear", f"2026-12-{day}", 850)
        self.assertEqual(self.call("/cup", now=now)["champions"], [["2026-W52", 2700, ["Fox"]]])
        self.assertEqual(cup.crowned(self.db, now), {"Fox"})
        self.assertEqual(cup.crowned(self.db, now+7*86400), set())
        chat.ban_account(self.db, "Fox")
        self.assertEqual(self.call("/cup", now=now)["champions"], [["2026-W52", 2550, ["Bear"]]])
        self.assertEqual(cup.crowned(self.db, now), {"Bear"})

    def test_year_change(self):
        self.score("Fox", "2026-12-31", 700)
        self.score("Fox", "2027-01-01", 600)
        self.assertEqual(self.call("/cup", now=at("2027-01-03T12:00"))["week"], 1300)
        page = self.call("/cup", now=at("2027-01-04T00:01"))
        self.assertEqual((page["week"], page["rank"], page["round"]), (0, 0, -1))
        self.assertEqual(len(page["days"]), 2)

    def test_songs_rest_fourteen_days(self):
        days = []
        for i in range(40):
            day = self.call("/cup/start", now=WED+i*86400)["day"]
            paths = self.paths(day)
            self.assertEqual(len(paths), 10)
            for old in days[-14:]:
                self.assertFalse(paths & old)
            days.append(paths)


class CupHttpTest(test_chat_server.ServerCase):
    def test_round_over_http(self):
        self.call("/cup", status=401)
        self.call("/cup/start", {}, status=401)
        self.call("/cup/start", token=self.token, status=400)
        self.assertEqual(self.call("/cup", token=self.token)["round"], -1)
        start = self.call("/cup/start", {}, self.token)
        reply = self.call("/cup/answer", {"day": start["day"], "seq": 1, "round": 0, "pick": -1}, self.token)
        self.assertEqual(reply["result"], "long")
        self.assertEqual(self.admin("--cup-reviews"), "")
        self.admin("--cup-reject", "Fox", start["day"])
        self.assertIn("zaehlt nicht", self.admin("--cup-reviews"))
        self.assertEqual(self.call("/cup", token=self.token)["review"], 2)
        self.admin("--ban", "Fox")
        self.call("/cup", token=self.token, status=423)

    def test_app_key_hides_songs(self):
        pathlib.Path(self.path).with_name("app_key.txt").write_text("geheim\n")
        start = self.call("/cup/start", {}, self.token, headers={"X-JuiceBox-App": "geheim"})
        day = datetime.fromisoformat(start["day"]).date()
        self.assertIn(start["question"][0], [cup.song_code(b"geheim", day, "Fox", 0, path) for path, _ in cup.SONGS])

    def test_fast_round_notifies(self):
        with patch.object(self.server, "announce") as announce:
            for i in range(10):
                start = self.call("/cup/start", {}, self.token)
                day = datetime.fromisoformat(start["day"]).date()
                with closing(sqlite3.connect(self.path)) as db:
                    pick = cup.shown(db, day, cup.load(db, day, "Fox")[0], i)[2]
                reply = self.call("/cup/answer", {"day": start["day"], "seq": i+1, "round": i, "pick": pick}, self.token)
                self.assertNotIn("_notify", reply)
            announce.assert_called_once()
        self.assertIn("offen", self.admin("--cup-reviews"))

    def test_crown_only_for_new_apps(self):
        self.send()
        with closing(sqlite3.connect(self.path)) as db, db:
            monday = cup.monday(cup.berlin(chat.time.time()).date()) - timedelta(days=7)
            for i in range(3):
                db.execute("INSERT INTO cup_plays VALUES(?,?,?,?)",
                           ((monday+timedelta(days=i)).isoformat(), "Fox", "{}", 900))
        fields = ["id", "name", "level", "text"]
        for version, extra in ((None, []), ("1.03", ["stamp"]), ("1.04", ["stamp", "crown"])):
            headers = {"X-JuiceBox-Version": version} if version else {}
            message = self.call("/messages?after=0", token=self.token, headers=headers)["messages"][0]
            self.assertEqual(sorted(message), sorted(fields+extra))
            if version == "1.04":   # der App-Parser erwartet genau diese Reihenfolge
                self.assertEqual(list(message), ["id", "name", "level", "stamp", "text", "crown"])
                self.assertEqual(message["crown"], 1)

    def test_admin_call_creates_tables(self):
        with patch("sys.argv", ["chat", "--db", self.path, "--reports"]):
            chat.main()
        with closing(sqlite3.connect(self.path)) as db:
            self.assertEqual(db.execute("SELECT count(*) FROM cup_plays").fetchone()[0], 0)


if __name__ == "__main__":
    unittest.main()
