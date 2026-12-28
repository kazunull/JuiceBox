import http.client
import io
import json
import pathlib
import sqlite3
import tempfile
import threading
import unittest
from contextlib import closing, redirect_stdout
from typing import Any
from unittest.mock import patch

import chat_server as chat


class ServerCase(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.path = tmp.name + "/chat.db"
        self.server = chat.Server(("127.0.0.1", 0), self.path)
        threading.Thread(target=self.server.serve_forever, args=(.02,), daemon=True).start()
        self.addCleanup(self.server.server_close)
        self.addCleanup(self.server.shutdown)
        self.token = self.register("Fox")

    def call(self, route, data=None, token=None, status=200, headers=None) -> Any:
        conn = http.client.HTTPConnection(*self.server.server_address, timeout=3)
        with closing(conn):
            headers = dict(headers or {})
            headers.setdefault("X-JuiceBox-Installation", "a"*32)
            if token:
                headers["Authorization"] = "Bearer " + token
            body = json.dumps(data) if isinstance(data, dict) else data
            conn.request("GET" if data is None else "POST", route, body, headers)
            reply = conn.getresponse()
            self.assertEqual(reply.status, status)
            return json.loads(reply.read()) if status == 200 else None

    def register(self, name, status=200):
        result = self.call("/register", {"name": name}, status=status)
        return result and result["token"]

    def send(self, text="Hello", level=1, status=200):
        return self.call("/send", {"token": self.token, "level": level, "text": text}, status=status)

    def messages(self, after="0"):
        return self.call("/messages?after="+after, token=self.token)["messages"]

    def admin(self, *args):
        with patch("sys.argv", ["chat", "--db", self.path, *args]), redirect_stdout(io.StringIO()) as out:
            chat.main()
            return out.getvalue()


class ChatTest(ServerCase):
    def test_local_default_and_timeout(self):
        with patch("sys.argv", ["chat", "--db", self.path]), patch.object(chat, "Server") as server:
            chat.main()
            server.assert_called_once_with(("127.0.0.1", 8765), self.path, False, None)
        with patch.object(chat.Handler, "timeout", .15), \
             chat.socket.create_connection(self.server.server_address, timeout=2) as sock:
            sock.sendall(b"POST /register HTTP/1.0\r\nContent-Length: 20\r\n\r\n{")
            self.assertEqual(sock.recv(1), b"")

    def test_proxy_address(self):
        handler = chat.Handler.__new__(chat.Handler)
        handler.headers = {"X-Forwarded-For": "1.2.3.4, 5.6.7.8"}
        handler.server = type("S", (), {"trust_proxy": True})()
        handler.client_address = ("127.0.0.1", 1)
        self.assertEqual(handler.client_ip(), "5.6.7.8")
        handler.client_address = ("192.168.0.9", 1)  # not the local proxy
        self.assertEqual(handler.client_ip(), "192.168.0.9")
        handler.client_address = ("127.0.0.1", 1)
        handler.server.trust_proxy = False
        self.assertEqual(handler.client_ip(), "127.0.0.1")

    def test_old_sticker_names(self):
        self.assertEqual(len(chat.ALIASES), 14)
        for old, new in chat.ALIASES:
            self.assertEqual(chat.modern(f"a :{old}: b"), f"a :{new}: b")
            self.assertIn(new, chat.LEVELS)

    def test_registration(self):
        for name in ("xy", "x"*17, "ø_x", "x'y", "bad\n", 12, "123456", "___---", "0"):
            self.register(name, 400)
        self.register("FOX", 409)
        self.assertRegex(self.token, "^[a-f0-9]{64}$")
        with closing(sqlite3.connect(self.path)) as db:
            self.assertNotIn(self.token, "".join(db.iterdump()))
            self.assertEqual(db.execute("SELECT digest FROM accounts").fetchone()[0], chat.digest(self.token))
            with db:
                self.assertEqual(chat.process(db, "/register", {"name":"abc"}, None, "other", installation="b"*32)[0], 200)
        self.assertNotEqual(self.register("_-0"+"a"*13), self.token)
        self.register("xyz")
        self.register("four", 429)
        with patch("chat_server.time.time", return_value=9e9):
            self.register("four")

    def test_targeted_abuse(self):
        self.call("/access", token=self.token)
        self.call("/access", status=401)
        self.register("Fk_Juice", 400)
        self.send("Ich mag Juice", status=200)
        self.send("FK Juice!", status=423)
        self.call("/access", token=self.token, status=423)
        self.call("/access", status=423)
        self.register("NewName", 423)
        self.call("/register", {"name":"Independent"}, headers={"X-JuiceBox-Installation":"b"*32})
        self.call("/messages?after=0", token=self.token, status=423)
        with closing(sqlite3.connect(self.path)) as db:
            self.assertEqual(db.execute("SELECT name,text FROM messages ORDER BY id").fetchall(),
                             [("Fox","Ich mag Juice"), ("Moderator","Fox: banned perma by mod")])
            self.assertGreater(db.execute("SELECT min(stamp) FROM messages").fetchone()[0], 0)

    def test_auth_input_limits(self):
        self.call("/messages?after=0", status=401)
        self.call("/messages?after=-1", token=self.token, status=400)
        self.call("/report", {"id":1}, status=401)
        self.call("/send", {}, "0"*64, 401)
        self.call("/send", b"x"*2049, status=413)
        self.call("/send", b"{}", status=413, headers={"X-Test":"a"*2048})
        self.call("/send", b"{}", status=400, headers={"Transfer-Encoding":"chunked"})
        for raw in (b"{", b"[]", b"\xff", b"["*1100):
            self.call("/send", raw, status=400)
        self.assertTrue(0 < chat.Handler.timeout <= 10)
        for text in ("", " ", "x"*161, "a\nb", "x\x7f", "\x00", "\u202e", "\ud800", ":juice:", 42):
            self.send(text, status=400)
        for level in (True, 0, 51, "1", 1.1):
            self.send(level=level, status=400)
        self.send("ü"*160)
        self.assertEqual(self.messages()[0]["text"], "ü"*160)

    def test_emoji_and_rates(self):
        for code, level in chat.LEVELS.items():
            value = f":{code}:"
            self.assertEqual(chat.clean(value, level), value)
            self.assertEqual(chat.clean(value, level-1), "")
        with patch("chat_server.time.time", return_value=1000) as clock:
            self.send("100% ' :world: :crown: :sa:juice:ft:")
            self.assertEqual(self.messages()[0]["text"], "100% ' :world:")
            clock.return_value += 1.99
            self.send(status=429)
            for i in range(1,20):
                clock.return_value = 1000+i*2
                self.send(f"Hi {i}")
            clock.return_value = 1040
            self.send("noch eins", status=429)
            clock.return_value = 1060
            self.send("wieder da")

    def test_moderation(self):
        self.send()
        self.server.trust_proxy = True
        def report(token, origin):
            self.call("/report", {"id":1}, token, headers={"X-Forwarded-For": origin})
        two = self.register("Two")
        for token, origin in ((self.token, "10.0.0.1"), (self.token, "10.0.0.1"), (two, "10.0.0.2")):
            report(token, origin)
        self.assertEqual(len(self.messages()), 1)
        report(self.register("Three"), "10.0.0.3")
        self.assertFalse(self.messages())
        self.assertIn('[1, "Fox", 3', self.admin("--reports"))
        self.admin("--delete","1")
        self.assertFalse(self.admin("--reports"))
        self.call("/report", {"id":1}, self.token, 404)
        self.call("/report", {"id":True}, self.token, 400)
        self.admin("--ban", "FOX")
        self.send(status=423)
        self.call("/messages?after=0", token=self.token, status=423)

    def test_song_reports(self):
        with redirect_stdout(io.StringIO()) as out:
            self.call("/songreport", {"title": "Lost (Remix)", "artist": "Juice WRLD"})
            self.call("/songreport", {"title": "lost remix", "artist": "Juice WRLD"})
        self.assertEqual(out.getvalue().count("gemeldet"), 1)
        self.assertEqual(self.call("/blocked"), {"blocked": []})
        self.assertIn("1x", self.admin("--songs"))
        self.admin("--block", "Lost (Remix)")
        self.assertEqual(self.call("/blocked"), {"blocked": ["lostremix"]})
        self.admin("--unblock", "Lost (Remix)")
        self.admin("--dismiss", "Lost (Remix)")
        self.assertEqual(self.admin("--songs"), "")
        self.call("/songreport", {"title": "!!"}, status=400)
        self.call("/songreport", {"title": 5}, status=400)
        with redirect_stdout(io.StringIO()):
            for n in range(20):
                self.call("/songreport", {"title": f"Song {n}"})
        self.call("/songreport", {"title": "One more"}, status=429)

    def test_song_reasons(self):
        with redirect_stdout(io.StringIO()) as out:
            self.call("/songreport", {"title": "Fan Mix", "artist": "X", "reason": "ai"})
            self.call("/songreport", {"title": "Old App", "artist": "Y"})
        self.assertIn("Song gemeldet (KI): X - Fan Mix", out.getvalue())
        self.assertIn("(KI)", self.admin("--songs"))
        self.call("/songreport", {"title": "Fan Mix", "artist": "X", "reason": "remix"})     # Grund berichtigt
        self.call("/songreport", {"title": "Fan Mix", "artist": "X"})                        # alte App ohne Grund aendert nichts
        self.assertNotIn("(KI)", self.admin("--songs"))
        self.assertIn("(Remix", self.admin("--songs"))
        self.assertEqual(self.call("/blocked"), {"blocked": []})
        self.call("/songreport", {"title": "Bad", "reason": "nope"}, status=400)
        self.call("/songreport", {"title": "Bad", "reason": []}, status=400)

    def test_old_database_gets_reason(self):
        with closing(sqlite3.connect(self.path)) as db, db:
            db.executescript("DROP TABLE song_reports; CREATE TABLE song_reports(key TEXT, title TEXT, artist TEXT, ip TEXT, stamp REAL, PRIMARY KEY(key,ip));"
                             "INSERT INTO song_reports VALUES('a','A','B','1.1.1.1',1e12)")
            chat.initialize(db)
        self.assertIn("1x  B - A\n", self.admin("--songs"))

    def test_bug_reports(self):
        with redirect_stdout(io.StringIO()) as out:
            self.call("/bugreport", {"kind": "sound", "text": "Knackt \u00e4b und zu"}, headers={"X-JuiceBox-Version": "2.0"})
        self.assertIn("Fehler gemeldet (sound, 2.0): Knackt", out.getvalue())
        self.assertIn("2.0  [sound]", self.admin("--bugs"))
        for bad in ({}, {"kind": "sound", "text": " "}, {"kind": "SOUND!", "text": "x"}, {"kind": "a", "text": "x"*501},
                    {"kind": "a", "text": "x\x07"}, {"kind": 1, "text": "x"}, {"kind": "a", "text": None}):
            self.call("/bugreport", bad, status=400)
        with redirect_stdout(io.StringIO()):
            for n in range(4):
                self.call("/bugreport", {"kind": "other", "text": str(n)})
        self.call("/bugreport", {"kind": "other", "text": "zu viel"}, status=429)

    def test_moderation_bot(self):
        rules = chat.moderation.build("*badword\n!idiot")
        for text in ("du arschloch", "A R S C H L O C H", "4rschl0ch!!", "fiiick dich", "kys",
                     "geh sterben", "check www.evil.de", "discord.gg/abc", "0171 2345678", "xbadwordx"):
            self.assertTrue(chat.moderation.check(text, rules), text)
        for text in ("as you wish", "Scunthorpe class", "Marschmusik", "idiot", "Lucid Dreams ist top!!!",
                     "999 forever :juice:", "2019 bis 2026", "I saw him die in the video game", "Arsenal"):
            self.assertIsNone(chat.moderation.check(text, rules), text)
        now = [1000.0]
        with patch.object(chat.time, "time", lambda: now[0]), redirect_stdout(io.StringIO()):
            for n in range(3):
                now[0] += 5
                self.send("du arschloch", status=400)
            now[0] += 5
            self.send("sorry", status=429)
            now[0] += 3601
            self.send("sorry")
        self.assertIn("Beleidigung", self.admin("--strikes"))
        self.admin("--pardon", "Fox")
        self.assertEqual(self.admin("--strikes"), "")
        self.register("Arschloch", status=400)

    def test_flood_limits(self):
        self.server.hits.clear()
        with patch.object(chat, "MAX_REQUESTS", 3):
            for _ in range(3):
                self.messages()
            self.call("/messages?after=0", token=self.token, status=429)
        self.server.hits.clear()
        with patch.object(chat, "MAX_SIGNUPS", 1):
            self.register("Another", status=429)

    def test_takeover_protection(self):
        for name in ("Admin", "xAdm1n", "MOD", "Kazu_Null", "System-1"):
            self.register(name, status=409)
        with patch.object(chat, "MAX_SIGNUPS", 99):
            mid = self.send("Hallo zusammen")["id"]
            self.server.trust_proxy = True
            tokens = []
            for n, name in enumerate(("Uno", "Duo", "Tre")):
                tokens.append(self.call("/register", {"name": name},
                                        headers={"X-Forwarded-For": "10.0.0.1"})["token"])
            for token in tokens:                     # ein Anschluss, drei Konten
                self.call("/report", {"id": mid}, token, headers={"X-Forwarded-For": "10.0.0.1"})
            self.assertEqual(len(self.messages()), 1)
            for n, token in enumerate(tokens[:2]):   # zwei weitere Anschluesse
                self.call("/report", {"id": mid}, token, headers={"X-Forwarded-For": f"10.0.1.{n}"})
            self.assertEqual(self.messages(), [])

    def test_app_key(self):
        key = pathlib.Path(self.path).with_name("app_key.txt")
        key.write_text("geheim\n")
        self.call("/register", {"name": "Intruder"}, status=403)
        self.send(status=403)
        self.call("/register", {"name": "Player"}, headers={"X-JuiceBox-App": "geheim"})
        self.messages()

    def test_message_stamp(self):
        with patch("chat_server.time.time", return_value=12345):
            self.send("Hallo")
        self.assertEqual(list(self.messages()[0]), ["id", "name", "level", "text"])   # App 1.01
        row = self.call("/messages?after=0", token=self.token, headers={"X-JuiceBox-Version": "1.02"})["messages"][0]
        self.assertEqual(row["stamp"], 12345)
        self.assertEqual(list(row.keys()), ["id", "name", "level", "stamp", "text"])

    def test_version_compare(self):
        self.assertTrue(chat.version_at_least("1.02.1b", "1.02.1b"))
        self.assertTrue(chat.version_at_least("1.03", "1.02.1b"))
        self.assertTrue(chat.version_at_least("1.02.2b", "1.02.1b"))
        self.assertFalse(chat.version_at_least("1.02.1a", "1.02.1b"))
        self.assertTrue(chat.version_at_least("1.02.1", "1.02.1b"))   # fertig ist neuer als Beta
        self.assertFalse(chat.version_at_least("1.02.1b", "1.02.1"))
        self.assertTrue(chat.version_at_least("1.02", "1.02.0"))
        self.assertFalse(chat.version_at_least("1.01", "1.02"))
        self.assertTrue(chat.version_at_least("2.28", "1.02.1b"))
        self.assertFalse(chat.version_at_least("", "1.0"))
        self.assertFalse(chat.version_at_least("garbage", "1.0"))
        self.assertTrue(chat.version_at_least("1.0", ""))   # keine Mindestversion gesetzt
        self.assertTrue(chat.version_at_least("1.0", None))

    def test_version_gate(self):
        key = pathlib.Path(self.path).with_name("min_version.txt")
        key.write_text("1.02.1b\n")
        self.call("/messages?after=0", token=self.token, status=480, headers={"X-JuiceBox-Version": "1.02.1a"})
        hints = self.messages()                      # App 1.01: Hinweis als Nachricht, altes Format
        self.assertEqual([hint["text"].split("!")[0] for hint in hints], ["Update verfügbar", "Update available"])
        for hint in hints:
            self.assertEqual(list(hint), ["id", "name", "level", "text"])
            self.assertIn("1.02.1b", hint["text"])
            self.assertLessEqual(len(hint["text"]), 160)
        self.call("/register", {"name": "Newcomer"}, status=480)
        self.assertEqual(self.call("/blocked"), {"blocked": []})   # /blocked bleibt ausgenommen
        self.call("/access", token=self.token)
        with redirect_stdout(io.StringIO()):
            self.call("/songreport", {"title": "Alter Client", "artist": "Test"})
        self.call("/send", {"token": self.token, "level": 1, "text": "Hi"}, status=480,
                  headers={"X-JuiceBox-Version": "1.01"})
        self.call("/send", {"token": self.token, "level": 1, "text": "Hi"}, status=200,
                  headers={"X-JuiceBox-Version": "1.02.1b"})
        key.unlink()
        self.call("/messages?after=0", token=self.token, status=200)

    def test_two_allowed_versions(self):
        allowed = chat.allowed_versions("2.0, 1.04\n")
        self.assertEqual(allowed, ["1.04", "2.0"])
        for version, good in (("1.04", 1), ("1.04.2", 1), ("2.0", 1), ("2.1", 1), ("3.0", 1), ("1.03", 0), ("1.05", 0),
                              ("1.50", 0), ("1.04.1b", 1), ("1.04b", 0), ("2.0b", 0), ("", 0), ("x!", 0), ("0.9", 0)):
            self.assertEqual(chat.version_allowed(version, allowed), bool(good), version)
        self.assertTrue(chat.version_allowed("", chat.allowed_versions("")))
        pathlib.Path(self.path).with_name("min_version.txt").write_text("1.04, 2.0", encoding="utf-8-sig")
        text = self.messages()[0]["text"]
        self.assertIn("JuiceBox 1.04 (PS4) oder 2.0 (PS5)", text)
        self.assertLessEqual(len(text), 160)
        self.call("/messages?after=0", token=self.token, status=480, headers={"X-JuiceBox-Version": "1.50"})
        self.call("/messages?after=0", token=self.token, headers={"X-JuiceBox-Version": "2.0"})
        with redirect_stdout(io.StringIO()):
            self.call("/bugreport", {"kind": "crash", "text": "alte App"}, headers={"X-JuiceBox-Version": "1.50"})

    def test_history(self):
        with closing(sqlite3.connect(self.path)) as db, db:
            db.executemany("INSERT INTO messages(name,level,text) VALUES('Fox',1,?)",
                           [(str(i),) for i in range(500)])
        self.send()
        self.assertEqual([m["id"] for m in self.messages()], list(range(2,52)))
        self.assertEqual(self.messages("500")[0]["id"], 501)
        self.assertEqual(self.messages("0&latest=1")[0]["id"], 452)
        self.assertFalse(self.messages("501"))


if __name__ == "__main__":
    unittest.main()
