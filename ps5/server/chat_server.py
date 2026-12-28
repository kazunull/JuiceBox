"""JuiceBox private chat. Terminate public TLS at a trusted reverse proxy."""
import argparse
import hashlib
import ipaddress
import json
import os
import re
import secrets
import socket
import sqlite3
import threading
import time
import unicodedata
import urllib.request
from contextlib import closing
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

import cards
import cup
import moderation

RULES = moderation.build()

LEVELS = dict(zip("world juice think angel heartbreak headphones hoodie mask peace crown cups smile mic mood ascended cassette lowkey max".split(),
                  (1, 3, 5, 7, 10, 16, 18, 18, 20, 20, 20, 22, 25, 25, 30, 35, 40, 50)))
MAX_ID = 2**63 - 1
# Namen, mit denen sich niemand als Betreiber ausgeben darf.
RESERVED = ("admin", "moderator", "system", "server", "support", "owner", "juicebox", "kazunull")
# Gruende einer Song-Meldung. Apps bis 1.04 schicken keinen.
REASONS = {"": "kein Original", "remix": "Remix", "ai": "KI", "artist": "anderer Künstler", "info": "falsche Angaben", "sound": "schlechter Ton"}
MAX_SIGNUPS = 60        # neue Konten je Stunde insgesamt
CUP_VERSION = "1.04"    # aeltere Apps lehnen das Feld crown ab
MAX_REQUESTS = 300      # Anfragen je Minute und Adresse (ein Geraet braucht etwa 30)
# Alte Sticker-Namen (bis 2.47). Nach einer Version entfernen.
ALIASES = (("welt", "world"), ("saft", "juice"), ("denk", "think"), ("engel", "angel"), ("herz", "heartbreak"), ("kopfhoerer", "headphones"), ("maske", "mask"), ("krone", "crown"), ("becher", "cups"), ("mikro", "mic"), ("vibe", "mood"), ("legende", "ascended"), ("kassette", "cassette"), ("chill", "lowkey"))


def subnet(ip):
    """Bei IPv6 zaehlt das /64-Netz: ein Anschluss hat beliebig viele Einzeladressen."""
    if ":" not in ip:
        return ip
    try:
        return str(ipaddress.ip_network(ip + "/64", strict=False).network_address)
    except ValueError:
        return ip


def modern(text):
    for old, new in ALIASES:
        text = text.replace(":" + old + ":", ":" + new + ":")
    return text


def parse_version(text):
    """"1.02.1b" -> [(1,'~'),(2,'~'),(1,'b')]; '~' sorts a final release after its betas. None if implausible."""
    if not isinstance(text, str) or not text:
        return None
    parts = []
    for chunk in text.split("."):
        match = re.fullmatch(r"(\d*)([a-zA-Z]*)", chunk)
        if not match or not (match.group(1) or match.group(2)):
            return None
        parts.append((int(match.group(1) or 0), match.group(2).lower() or "~"))
    return parts


def version_at_least(version, minimum):
    """True unless version is older than minimum. Missing/unparseable version counts as too old."""
    have, need = parse_version(version), parse_version(minimum)
    if need is None:
        return True
    if have is None:
        return False
    for i in range(max(len(have), len(need))):
        a = have[i] if i < len(have) else (0, "~")
        b = need[i] if i < len(need) else (0, "~")
        if a != b:
            return a > b
    return True


def allowed_versions(text):
    """"1.04, 2.0" -> ["1.04", "2.0"], aufsteigend."""
    return sorted((v for v in re.split(r"[\s,;]+", text) if parse_version(v)), key=parse_version)


def version_allowed(version, allowed):
    """Erlaubt ist alles ab dem hoechsten Eintrag; ein kleinerer erlaubt nur seine eigene Reihe (1.04 auch 1.04.1, nicht 1.50)."""
    if not allowed:
        return True
    have = parse_version(version)
    if not have:
        return False
    return any(version_at_least(version, entry) and (entry == allowed[-1] or [n for n, _ in have[:2]] == [n for n, _ in parse_version(entry)[:2]])
               for entry in allowed)


def initialize(db):
    db.executescript("""
        CREATE TABLE IF NOT EXISTS accounts(
            name TEXT PRIMARY KEY COLLATE NOCASE, digest BLOB UNIQUE, banned INTEGER DEFAULT 0);
        CREATE TABLE IF NOT EXISTS installations(name TEXT PRIMARY KEY COLLATE NOCASE REFERENCES accounts(name), installation BLOB NOT NULL);
        CREATE INDEX IF NOT EXISTS installation_lookup ON installations(installation);
        CREATE TABLE IF NOT EXISTS registrations(ip TEXT, stamp REAL);
        CREATE INDEX IF NOT EXISTS reg_time ON registrations(stamp);
        CREATE TABLE IF NOT EXISTS sends(name TEXT, stamp REAL);
        CREATE INDEX IF NOT EXISTS send_time ON sends(stamp);
        CREATE TABLE IF NOT EXISTS messages(
            id INTEGER PRIMARY KEY AUTOINCREMENT, name TEXT, level INTEGER, text TEXT, stamp REAL DEFAULT 0);
        CREATE TABLE IF NOT EXISTS reports(
            id INTEGER REFERENCES messages ON DELETE CASCADE, name TEXT, PRIMARY KEY(id,name));
        CREATE TABLE IF NOT EXISTS report_origins(
            id INTEGER REFERENCES messages ON DELETE CASCADE, ip TEXT, PRIMARY KEY(id,ip));
        CREATE TABLE IF NOT EXISTS song_reports(
            key TEXT, title TEXT, artist TEXT, ip TEXT, stamp REAL, PRIMARY KEY(key,ip));
        CREATE TABLE IF NOT EXISTS blocked(key TEXT PRIMARY KEY, title TEXT);
        CREATE TABLE IF NOT EXISTS bugs(
            id INTEGER PRIMARY KEY AUTOINCREMENT, stamp REAL, version TEXT, kind TEXT, text TEXT, ip TEXT);
        CREATE TABLE IF NOT EXISTS strikes(name TEXT COLLATE NOCASE, stamp REAL, reason TEXT, text TEXT);
    """)
    cup.initialize(db)
    cards.initialize(db, time.time())
    # Aeltere Datenbanken (vor Zeitstempeln bei Chat-Nachrichten) nachruesten.
    columns = [row[1] for row in db.execute("PRAGMA table_info(messages)")]
    if "stamp" not in columns:
        db.execute("ALTER TABLE messages ADD COLUMN stamp REAL DEFAULT 0")
    if "reason" not in [row[1] for row in db.execute("PRAGMA table_info(song_reports)")]:
        db.execute("ALTER TABLE song_reports ADD COLUMN reason TEXT DEFAULT ''")


def digest(token):
    return hashlib.sha256(token.encode("ascii")).digest()


def clean(text, level):
    # Recheck after deletion so joining fragments cannot create a locked code.
    while True:
        old = text
        text = modern(text)  # auch neu zusammengesetzte alte Namen
        for code, required in LEVELS.items():
            if required > level:
                text = text.replace(f":{code}:", "")
        if text == old:
            return text.strip()


def song_key(title):
    # Wie in der App: nur Buchstaben und Ziffern, klein.
    return "".join(c.lower() for c in title if c.isalnum())


def printable(value, limit):
    return (isinstance(value, str) and len(value) <= limit
            and not any(unicodedata.category(c) in ("Cc", "Cf", "Cs", "Zl", "Zp") for c in value))


def song_report(db, data, ip, now):
    """Anonyme Song-Meldung. Sie sperrt nichts. Liefert (Status, neu gemeldeter Titel oder None)."""
    title, artist, reason = data.get("title"), data.get("artist", ""), data.get("reason", "")
    if not isinstance(reason, str) or reason not in REASONS:
        return 400, None
    if not printable(title, 200) or not printable(artist, 200) or not song_key(title):
        return 400, None
    key = song_key(title)
    db.execute("DELETE FROM song_reports WHERE stamp<?", (now-30*86400,))   # IPs nicht ewig halten
    recent = db.execute("SELECT count(*) FROM song_reports WHERE ip=? AND stamp>?", (ip, now-3600)).fetchone()[0]
    if recent >= 20:
        return 429, None
    first = not db.execute("SELECT 1 FROM song_reports WHERE key=?", (key,)).fetchone()
    if db.execute("SELECT count(*) FROM song_reports").fetchone()[0] >= 5000:
        return 429, None
    db.execute("INSERT INTO song_reports VALUES(?,?,?,?,?,?) ON CONFLICT(key, ip) DO UPDATE SET reason=excluded.reason "
               "WHERE excluded.reason!=''", (key, title, artist, ip, now, reason))
    return 200, f"Song gemeldet ({REASONS[reason]}): " + (f"{artist} - {title}" if artist else title) if first else None


def bug_report(db, data, ip, now, version):
    """Fehlermeldung aus den Optionen. Liefert (Status, Text fuer die Benachrichtigung oder None)."""
    kind, text = data.get("kind"), data.get("text")
    if isinstance(text, str):
        text = " ".join(text.split())
    if not isinstance(kind, str) or not re.fullmatch("[a-z]{1,16}", kind) or not printable(text, 500) or not text:
        return 400, None
    db.execute("UPDATE bugs SET ip='' WHERE stamp<?", (now-3600,))          # nur fuer das Limit gebraucht
    db.execute("DELETE FROM bugs WHERE stamp<?", (now-180*86400,))
    if (db.execute("SELECT count(*) FROM bugs WHERE ip=?", (ip,)).fetchone()[0] >= 5
            or db.execute("SELECT count(*) FROM bugs").fetchone()[0] >= 5000):
        return 429, None
    version = version if parse_version(version) and len(version) <= 16 else "?"
    db.execute("INSERT INTO bugs(stamp,version,kind,text,ip) VALUES(?,?,?,?,?)", (now, version, kind, text, ip))
    return 200, f"Fehler gemeldet ({kind}, {version}): {text}"


def ban_account(db, name):
    row = db.execute("SELECT name,banned FROM accounts WHERE name=?", (name,)).fetchone()
    if not row:
        return
    if row[1]:
        return
    notice = f"{row[0]}: banned perma by mod"
    db.execute("UPDATE accounts SET banned=1 WHERE name=?", (name,))
    mid = db.execute("INSERT INTO messages(name,level,text,stamp) VALUES('Moderator',1,?,?)", (notice, time.time())).lastrowid
    db.execute("DELETE FROM messages WHERE id<=?", (mid-500,))


def strike(db, name, reason, text, now):
    """Ein Verstoss je Nachricht. 3 in 24 Stunden: 1 Stunde stumm. 8: Zugang gesperrt."""
    db.execute("DELETE FROM strikes WHERE stamp<=?", (now-7*86400,))
    db.execute("INSERT INTO strikes VALUES(?,?,?,?)", (name, now, reason, text))
    count = db.execute("SELECT count(*) FROM strikes WHERE name=? AND stamp>?", (name, now-86400)).fetchone()[0]
    if count >= 8:
        ban_account(db, name)
        return f"{name} gesperrt ({count} Verstoesse)"
    return f"{name} 1 Stunde stumm ({reason})" if count == 3 else None


def muted(db, name, now):
    rows = db.execute("SELECT stamp FROM strikes WHERE name=? AND stamp>? ORDER BY stamp", (name, now-86400)).fetchall()
    return len(rows) >= 3 and now - rows[-1][0] < 3600


def process(db, route, data, token, ip, rules=RULES, installation=None, key=b"", version=""):
    db.execute("PRAGMA foreign_keys=ON")
    db.execute("BEGIN IMMEDIATE")
    now = time.time()
    if installation is not None:
        if not re.fullmatch("[0-9a-f]{32}", installation):
            return 400, {}
        installation = digest(installation)
        if db.execute("SELECT 1 FROM installations JOIN accounts USING(name) WHERE installation=? AND banned=1 LIMIT 1", (installation,)).fetchone():
            return 423, {}
    if route == "/blocked":
        return 200, {"blocked": [row[0] for row in db.execute("SELECT key FROM blocked ORDER BY key LIMIT 2000")]}
    if route == "/songreport":
        status, news = song_report(db, data, ip, now)
        return status, {"_notify": news} if news else {}
    if route == "/bugreport":
        status, news = bug_report(db, data, ip, now, version)
        return status, {"_notify": news} if news else {}
    if route == "/register":
        if installation is None:
            return 426, {}
        name = data.get("name")
        if not isinstance(name, str) or not re.fullmatch(r"[a-zA-Z0-9_-]{3,16}", name):
            return 400, {}
        if not re.search(r"[a-zA-Z]", name):   # nur Ziffern/Sonderzeichen ist kein vernuenftiger Name
            return 400, {}
        if moderation.targeted_abuse(name) or moderation.check(name.replace("_", " ").replace("-", " "), rules):
            return 400, {}
        plain = re.sub("[^a-z]", "", moderation.normalize(name))
        if plain == "mod" or any(word in plain for word in RESERVED):
            return 409, {}
        db.execute("DELETE FROM registrations WHERE stamp<=?", (now-3600,))
        if db.execute("SELECT count(*) FROM registrations WHERE ip=?", (ip,)).fetchone()[0] >= 3:
            return 429, {}
        # Deckel ueber alle Adressen: viele IPs koennten sonst beliebig viele Konten anlegen.
        if db.execute("SELECT count(*) FROM registrations").fetchone()[0] >= MAX_SIGNUPS:
            return 429, {}
        token = secrets.token_hex(32)
        try:
            db.execute("INSERT INTO accounts(name,digest) VALUES(?,?)", (name, digest(token)))
        except sqlite3.IntegrityError:
            return 409, {}
        db.execute("INSERT INTO installations VALUES(?,?)", (name, installation))
        db.execute("INSERT INTO registrations VALUES(?,?)", (ip, now))
        return 200, {"token": token}

    if not isinstance(token, str) or not re.fullmatch("[0-9a-f]{64}", token):
        return 401, {}
    account = db.execute("SELECT name,banned FROM accounts WHERE digest=?",
                         (digest(token),)).fetchone()
    if not account:
        return 401, {}
    name, banned = account
    linked = db.execute("SELECT installation FROM installations WHERE name=?", (name,)).fetchone()
    if linked and linked[0] != installation:
        return 401, {}
    if not banned and moderation.targeted_abuse(name):
        ban_account(db, name)
        banned = True
    if route == "/access":
        return (423 if banned else 200), {}
    if banned:
        return 423, {}
    if route.startswith("/cup"):
        status, result = cup.handle(db, route, data, name, now, key)
        if route == "/cup":
            result["favorite"] = cards.favorite(db, name)
        return status, result
    if route.startswith("/cards"):
        return cards.handle(db, route, data, name, now)
    if route == "/send":
        level, text = data.get("level"), data.get("text")
        if (type(level) is not int or not 1 <= level <= 50 or not isinstance(text, str)
                or not 1 <= len(text) <= 160
                or any(unicodedata.category(c) in ("Cc", "Cf", "Cs", "Zl", "Zp") for c in text)):
            return 400, {}
        text = clean(text, level)
        if not text:
            return 400, {}
        if moderation.targeted_abuse(text):
            db.execute("INSERT INTO strikes VALUES(?,?,?,?)", (name, now, "Gezielte Beleidigung", text))
            ban_account(db, name)
            return 423, {"_notify": f"{name} gesperrt (gezielte Beleidigung)"}
        db.execute("DELETE FROM sends WHERE stamp<=?", (now-60,))
        count, last = db.execute("SELECT count(*), max(stamp) FROM sends WHERE name=?", (name,)).fetchone()
        if count >= 20 or (last is not None and now-last < 2):
            return 429, {}
        db.execute("INSERT INTO sends VALUES(?,?)", (name, now))
        if muted(db, name, now):
            return 429, {}
        reason = moderation.check(text, rules)
        if reason:
            news = strike(db, name, reason, text, now)
            return 400, {"_notify": news} if news else {}
        last_text = db.execute("SELECT text FROM messages WHERE name=? ORDER BY id DESC LIMIT 1", (name,)).fetchone()
        if last_text and last_text[0] == text and db.execute(
                "SELECT count(*) FROM sends WHERE name=?", (name,)).fetchone()[0] > 1:
            return 429, {}
        mid = db.execute("INSERT INTO messages(name,level,text,stamp) VALUES(?,?,?,?)",
                         (name, level, text, now)).lastrowid
        db.execute("DELETE FROM messages WHERE id<=?", (mid-500,))
        return 200, {"id": mid}
    if route == "/report":
        mid = data.get("id")
        if type(mid) is not int or not 1 <= mid <= MAX_ID:
            return 400, {}
        if not db.execute("SELECT 1 FROM messages WHERE id=?", (mid,)).fetchone():
            return 404, {}
        db.execute("INSERT OR IGNORE INTO reports VALUES(?,?)", (mid, name))
        db.execute("INSERT OR IGNORE INTO report_origins VALUES(?,?)", (mid, ip))
        return 200, {}
    after = data["after"]
    order = "DESC" if data.get("latest") else "ASC"
    rows = db.execute("""SELECT id,name,level,text,stamp FROM messages WHERE id>?
        AND (SELECT count(*) FROM report_origins o WHERE o.id=messages.id)<3
        ORDER BY id """ + order + " LIMIT 50", (after,)).fetchall()
    if data.get("latest"):
        rows.reverse()
    # shortcut: literal 0 would break the client's positive-int parser, so pre-migration
    # rows without a real timestamp show as epoch 1 instead of 0; upgrade if that matters.
    crowned = cup.crowned(db, now)
    return 200, {"messages": [dict(zip(("id","name","level","stamp","text","crown"),
                (row[0], row[1], row[2], int(row[4]) or 1, modern(row[3]), int(row[1] in crowned)))) for row in rows]}


class RequestBudget:
    """One HTTP/1.0 request per socket, including request line and headers."""
    remaining = 2048

    def __init__(self, stream):
        self.stream = stream

    def readline(self, limit):
        line = self.stream.readline(min(limit, self.remaining + 1))
        self.remaining -= len(line)
        if self.remaining < 0:
            raise OverflowError
        return line


class Handler(BaseHTTPRequestHandler):
    timeout = 5

    def handle(self):
        stream = self.rfile
        self.rfile = self.budget = RequestBudget(stream)
        self.request_version = "HTTP/1.0"
        self.requestline = ""
        self.command = None
        try:
            super().handle()
        except OverflowError:
            self.send_error(413)
        except (OSError, TimeoutError):
            pass
        finally:
            self.rfile = stream

    def log_message(self, *args):
        pass  # Never log requests, headers or credentials.

    def dispatch(self):
        lengths = self.headers.get_all("Content-Length", [])
        if ("Transfer-Encoding" in self.headers or len(lengths) > 1
                or (lengths and not re.fullmatch("[0-9]{1,10}", lengths[0]))):
            return 400, {}
        size = int(lengths[0]) if lengths else 0
        if size > self.budget.remaining:
            return 413, {}
        if not self.server.allow(self.client_ip()):
            return 429, {}
        route = self.path
        # Only the chat is gated. Older apps also wait for /access at startup.
        if route.split("?", 1)[0] not in ("/blocked", "/access", "/songreport", "/bugreport"):
            allowed = self.server.min_version()
            if not version_allowed(self.headers.get("X-JuiceBox-Version", ""), allowed):
                wanted = {"1": " (PS4)", "2": " (PS5)"} if len(allowed) > 1 else {}
                names = [(v + wanted.get(v.split(".")[0], ""))[:24] for v in allowed[-2:]]
                # Apps up to 1.01 send no version and cannot explain 480: show the hint as a chat message.
                if self.command == "GET" and route.startswith("/messages?") and "X-JuiceBox-Version" not in self.headers:
                    # They do not send their language either, so one message for each.
                    return 200, {"messages": [
                        {"id": 1, "name": "JuiceBox", "level": 1, "text":
                         f"Update verfügbar! Bitte installiere JuiceBox {' oder '.join(names)}, um am Live-Chat teilzunehmen."},
                        {"id": 2, "name": "JuiceBox", "level": 1, "text":
                         f"Update available! Please install JuiceBox {' or '.join(names)} to join the live chat."}]}
                return 480, {}
        key = self.server.app_key()
        if key and self.command != "GET" and not secrets.compare_digest(
                self.headers.get("X-JuiceBox-App", "").encode("latin-1", "replace"), key):
            return 403, {}
        if self.command == "GET" and route in ("/blocked", "/access", "/cup") and not size:
            data = {}
        elif self.command == "GET":
            match = re.fullmatch(r"/messages\?after=([0-9]{1,19})(&latest=1)?", route)
            if size or not match or int(match[1]) > MAX_ID:
                return 400, {}
            data = {"after": int(match[1]), "latest": bool(match[2])}
        else:
            if route not in ("/register", "/send", "/report", "/songreport", "/bugreport", "/cup/start", "/cup/answer",
                             "/cards", "/cards/open", "/cards/craft", "/cards/favorite"):
                return 404, {}
            raw = self.budget.stream.read(size)
            if len(raw) != size:
                return 400, {}
            try:
                data = json.loads(raw.decode("utf-8"))
            except (ValueError, RecursionError):
                return 400, {}
            if not isinstance(data, dict):
                return 400, {}
        auth = self.headers.get("Authorization", "")
        token = auth[7:] if auth.startswith("Bearer ") else data.get("token")
        with closing(sqlite3.connect(self.server.path, timeout=2)) as db, db:
            status, result = process(db, route, data, token, self.client_ip(), self.server.rules(),
                                     self.headers.get("X-JuiceBox-Installation"), key,
                                     self.headers.get("X-JuiceBox-Version", ""))
        if "X-JuiceBox-Version" not in self.headers:   # clients up to 1.01 reject unknown fields
            for message in result.get("messages", ()):
                message.pop("stamp")
        if not version_at_least(self.headers.get("X-JuiceBox-Version", ""), CUP_VERSION):
            for message in result.get("messages", ()):
                message.pop("crown")
        news = result.pop("_notify", None)
        if news:
            self.server.announce(news)
        return status, result

    def client_ip(self):
        ip = self.client_address[0]
        # Only the local reverse proxy may name the real client (for the signup limit).
        if self.server.trust_proxy and ip == "127.0.0.1":
            forwarded = self.headers.get("X-Forwarded-For", "").split(",")[-1].strip()
            if forwarded:
                return subnet(forwarded[:64])
        return subnet(ip)

    def do_GET(self):
        try:
            status, result = self.dispatch()
        except sqlite3.Error:
            status, result = 503, {}
        body = json.dumps(result, ensure_ascii=False, separators=(",", ":")).encode()
        self.send_response(status)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    do_POST = do_GET


class Server(ThreadingHTTPServer):
    def __init__(self, address, path, trust_proxy=False, notify=None):
        self.path = path
        self.notify = notify
        self.words = (None, RULES)
        self.min_ver = (None, [])
        self.trust_proxy = trust_proxy
        self.hits = {}
        self.hits_lock = threading.Lock()
        self.slots = threading.BoundedSemaphore(16)
        with closing(sqlite3.connect(path)) as db:
            initialize(db)
        super().__init__(address, Handler)

    def announce(self, title):
        print(title, flush=True)
        if not self.notify:
            return

        def push():
            try:
                body = f"JuiceBox: {title}"
                if "discord.com/api/webhooks/" in self.notify:
                    request = urllib.request.Request(self.notify, json.dumps({"content": body}).encode(),
                                                     {"Content-Type": "application/json", "User-Agent": "JuiceBox"})
                else:
                    request = urllib.request.Request(self.notify, body.encode(), {"User-Agent": "JuiceBox"})
                urllib.request.urlopen(request, timeout=10).close()
            except OSError:
                print("Benachrichtigung fehlgeschlagen", flush=True)
        threading.Thread(target=push, daemon=True).start()

    def allow(self, ip):
        now = time.monotonic()
        with self.hits_lock:
            if len(self.hits) > 10000:           # Speicher bleibt begrenzt
                self.hits = {k: v for k, v in self.hits.items() if now - v[0] < 60}
                if len(self.hits) > 10000:
                    self.hits.clear()
            start, count = self.hits.get(ip, (now, 0))
            if now - start >= 60:
                start, count = now, 0
            self.hits[ip] = (start, count + 1)
            return count < MAX_REQUESTS

    def app_key(self):
        """app_key.txt neben der Datenbank: dann duerfen nur Apps mit diesem Schluessel schreiben."""
        try:
            with open(os.path.join(os.path.dirname(os.path.abspath(self.path)), "app_key.txt"), "rb") as file:
                return file.read(200).strip()
        except FileNotFoundError:
            return b""

    def rules(self):
        """words.txt neben der Datenbank wirkt ohne Neustart."""
        path = os.path.join(os.path.dirname(os.path.abspath(self.path)), "words.txt")
        try:
            stamp = os.path.getmtime(path)
            if stamp != self.words[0]:
                with open(path, encoding="utf-8") as file:
                    self.words = (stamp, moderation.build(file.read()))
        except (OSError, UnicodeError):
            self.words = (None, RULES)
        return self.words[1]

    def min_version(self):
        """min_version.txt neben der Datenbank: erlaubte Versionen fuer den Chat, z. B. "1.04, 2.0"."""
        path = os.path.join(os.path.dirname(os.path.abspath(self.path)), "min_version.txt")
        try:
            stamp = os.path.getmtime(path)
            if stamp != self.min_ver[0]:
                with open(path, encoding="utf-8-sig") as file:        # Editor schreibt oft ein BOM davor
                    self.min_ver = (stamp, allowed_versions(file.read()))
        except (OSError, UnicodeError):
            self.min_ver = (None, [])
        return self.min_ver[1]

    def process_request(self, request, address):
        if self.slots.acquire(False):
            super().process_request(request, address)
        else:
            self.shutdown_request(request)

    def process_request_thread(self, request, address):
        def expire():
            try:
                request.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
        timer = threading.Timer(10, expire)
        timer.start()
        try:
            super().process_request_thread(request, address)
        finally:
            timer.cancel()
            self.slots.release()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--db", default="chat.sqlite3")
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=8765)
    parser.add_argument("--trust-proxy", action="store_true")
    parser.add_argument("--notify", help="ntfy-Adresse oder Discord-Webhook fuer neue Song-Meldungen")
    admin = parser.add_mutually_exclusive_group()
    admin.add_argument("--ban")
    admin.add_argument("--delete", type=int)
    admin.add_argument("--reports", action="store_true")
    admin.add_argument("--strikes", action="store_true", help="abgefangene Nachrichten zeigen")
    admin.add_argument("--pardon", metavar="NAME", help="Stummschaltung und Sperre aufheben")
    admin.add_argument("--songs", action="store_true", help="gemeldete Songs zeigen")
    admin.add_argument("--bugs", action="store_true", help="Fehlermeldungen zeigen")
    admin.add_argument("--block", metavar="TITEL", help="Song fuer alle sperren")
    admin.add_argument("--unblock", metavar="TITEL")
    admin.add_argument("--dismiss", metavar="TITEL", help="Meldung verwerfen (ist ein Original)")
    admin.add_argument("--cup-reviews", action="store_true", help="auffaellige Turnierrunden zeigen")
    admin.add_argument("--cup-accept", nargs=2, metavar=("NAME", "TAG"), help="Runde zaehlt, TAG wie 2026-12-24")
    admin.add_argument("--cup-reject", nargs=2, metavar=("NAME", "TAG"), help="Runde zaehlt nicht")
    args = parser.parse_args()
    with closing(sqlite3.connect(args.db)) as db, db:
        initialize(db)
        db.execute("PRAGMA foreign_keys=ON")
        if args.ban is not None:
            ban_account(db, args.ban)
            return
        if args.delete is not None:
            if not 1 <= args.delete <= MAX_ID:
                parser.error("invalid id")
            db.execute("DELETE FROM messages WHERE id=?", (args.delete,))
            return
        if args.strikes:
            for when, name, reason, text in db.execute("""SELECT datetime(stamp,'unixepoch','localtime'),
                    name,reason,text FROM strikes ORDER BY stamp DESC LIMIT 50"""):
                print(f"{when}  {name}  [{reason}]  {json.dumps(text, ensure_ascii=False)}")
            return
        if args.pardon is not None:
            db.execute("DELETE FROM strikes WHERE name=?", (args.pardon,))
            db.execute("UPDATE accounts SET banned=0 WHERE name=?", (args.pardon,))
            return
        if args.cup_reviews:
            for row in db.execute("""SELECT r.day,r.name,p.score,r.reason,
                    CASE r.verdict WHEN 0 THEN 'offen' WHEN 1 THEN 'zaehlt' ELSE 'zaehlt nicht' END
                    FROM cup_reviews r JOIN cup_plays p ON p.day=r.day AND p.name=r.name ORDER BY r.day DESC LIMIT 50"""):
                print("  ".join(map(str, row)))
            return
        if args.cup_accept or args.cup_reject:
            name, day = args.cup_accept or args.cup_reject
            if not cup.judge(db, name, day, bool(args.cup_accept)):
                parser.error("Keine Runde mit diesem Namen und Tag")
            return
        if args.songs:
            for row in db.execute("""SELECT min(title),min(artist),count(*),
                    EXISTS(SELECT 1 FROM blocked b WHERE b.key=r.key),group_concat(DISTINCT reason)
                    FROM song_reports r GROUP BY key ORDER BY count(*) DESC"""):
                why = ", ".join(REASONS[r] for r in (row[4] or "").split(",") if r)
                print(f"{'[gesperrt] ' if row[3] else ''}{row[2]}x  {row[1]} - {row[0]}{f'  ({why})' if why else ''}")
            return
        if args.bugs:
            for when, version, kind, text in db.execute("""SELECT datetime(stamp,'unixepoch','localtime'),version,kind,text
                    FROM bugs ORDER BY id DESC LIMIT 100"""):
                print(f"{when}  {version}  [{kind}]  {json.dumps(text, ensure_ascii=False)}")
            return
        for title in (args.block, args.unblock, args.dismiss):
            if title is not None and not song_key(title):
                parser.error("Titel fehlt")
        if args.block is not None:
            db.execute("INSERT OR REPLACE INTO blocked VALUES(?,?)", (song_key(args.block), args.block))
            return
        if args.unblock is not None:
            db.execute("DELETE FROM blocked WHERE key=?", (song_key(args.unblock),))
            return
        if args.dismiss is not None:
            db.execute("DELETE FROM song_reports WHERE key=?", (song_key(args.dismiss),))
            return
        if args.reports:
            for row in db.execute("""SELECT id,m.name,count(*),text FROM messages m
                                     JOIN reports USING(id) GROUP BY id ORDER BY id"""):
                print(json.dumps(row))
            return
    with Server((args.host, args.port), args.db, args.trust_proxy, args.notify) as server:
        server.serve_forever()


if __name__ == "__main__":
    main()
