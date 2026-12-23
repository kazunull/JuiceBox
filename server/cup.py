"""Wochen-Turnier: eine Quizrunde pro Tag, die besten 5 Tage der Woche zaehlen."""
import hashlib
import hmac
import json
import secrets
from datetime import date, datetime, timedelta
from pathlib import Path

SONGS = [(path, title) for path, title in json.loads(
    Path(__file__).with_name("cup_songs.json").read_text(encoding="utf-8"))]
ROUNDS = 10
BEST_DAYS = 5
MEDALS = ((2500, 500), (3500, 500), (4300, 1000))   # Wochenpunkte, Bonus-XP
GRACE = timedelta(minutes=15)                       # nach Mitternacht zu Ende spielen
REST_DAYS = 14                                      # so lange pausiert ein Song als Loesung
LIMIT = 60                                          # Sekunden je Frage, Laden eingerechnet
SLACK = 5                                           # Leitungsweg der Antwort
TOO_FAST, FAST_ANSWERS = 1.5, 5                     # so viele richtige Blitzantworten: Runde wird geprueft
RNG = secrets.SystemRandom()


def initialize(db):
    db.executescript("""
        CREATE TABLE IF NOT EXISTS cup_days(day TEXT PRIMARY KEY, questions TEXT NOT NULL);
        CREATE TABLE IF NOT EXISTS cup_plays(
            day TEXT, name TEXT COLLATE NOCASE, state TEXT NOT NULL, score INTEGER NOT NULL, PRIMARY KEY(day,name));
        CREATE TABLE IF NOT EXISTS cup_levels(name TEXT PRIMARY KEY COLLATE NOCASE, level INTEGER NOT NULL);
        CREATE TABLE IF NOT EXISTS cup_reviews(
            day TEXT, name TEXT COLLATE NOCASE, reason TEXT NOT NULL, verdict INTEGER NOT NULL DEFAULT 0, PRIMARY KEY(day,name));
    """)


def utc_time(now):
    return datetime(1970, 1, 1) + timedelta(seconds=now)


def offset(now):
    """EU-Sommerzeit direkt berechnet: zoneinfo braucht unter Windows ein Zusatzpaket."""
    utc = utc_time(now)

    def last_sunday(month):
        end = datetime(utc.year, month, 31, 1)
        return end - timedelta(days=(end.weekday()+1) % 7)
    return timedelta(hours=2 if last_sunday(3) <= utc < last_sunday(10) else 1)


def berlin(now):
    return utc_time(now) + offset(now)


def monday(day):
    return day - timedelta(days=day.weekday())


def base(title):
    """Titel ohne Klammerzusatz: Remix und Live-Fassung gelten als derselbe Song."""
    def plain(text):
        return "".join(c for c in text.casefold() if c.isalnum())
    return plain(title.split("(")[0].split("[")[0]) or plain(title)


def questions(db, day):
    row = db.execute("SELECT questions FROM cup_days WHERE day=?", (day.isoformat(),)).fetchone()
    if row:
        return json.loads(row[0])
    resting = {q["path"] for (old,) in db.execute(
        "SELECT questions FROM cup_days WHERE day>=? AND day<?",
        ((day-timedelta(days=REST_DAYS)).isoformat(), day.isoformat())) for q in json.loads(old)}
    result, used = [], set()
    for path, title in RNG.sample(SONGS, len(SONGS)):
        if path in resting or base(title) in used:
            continue
        used.add(base(title))
        answers, bases = [title], {base(title)}
        for _, other in RNG.sample(SONGS, len(SONGS)):
            if base(other) not in bases:
                answers.append(other)
                bases.add(base(other))
                if len(answers) == 4:
                    break
        RNG.shuffle(answers)
        result.append({"path": path, "answers": answers, "correct": answers.index(title)})
        if len(result) == ROUNDS:
            break
    db.execute("INSERT INTO cup_days VALUES(?,?)", (day.isoformat(), json.dumps(result, ensure_ascii=False)))
    return result


def load(db, day, name):
    row = db.execute("SELECT state,score FROM cup_plays WHERE day=? AND name=?", (day.isoformat(), name)).fetchone()
    return (json.loads(row[0]), row[1]) if row else (None, 0)


def play_day(db, name, now):
    """Heute, oder kurz nach Mitternacht noch die offene Runde von gestern."""
    local = berlin(now)
    yesterday = (local-GRACE).date()
    if yesterday != local.date():
        state, _ = load(db, yesterday, name)
        if state and state["round"] < ROUNDS:
            return yesterday
    return local.date()


def standings(db, start):
    """[(Punkte, Name)] einer Woche, bester zuerst."""
    days = {}
    for name, score in db.execute("""SELECT a.name,p.score FROM cup_plays p JOIN accounts a ON a.name=p.name
            WHERE p.day>=? AND p.day<? AND a.banned=0 AND p.score>0
            AND NOT EXISTS(SELECT 1 FROM cup_reviews r WHERE r.day=p.day AND r.name=p.name AND r.verdict<>1)""",
            (start.isoformat(), (start+timedelta(days=7)).isoformat())):
        days.setdefault(name, []).append(score)
    totals = [(sum(sorted(scores)[-BEST_DAYS:]), name) for name, scores in days.items()]
    return sorted(totals, key=lambda row: (-row[0], row[1].lower()))


def champions(db, start):
    table = standings(db, start)
    if not table or table[0][0] < MEDALS[0][0]:
        return 0, []
    return table[0][0], [name for points, name in table if points == table[0][0]]


def crowned(db, now):
    return set(champions(db, monday(berlin(now).date())-timedelta(days=7))[1])


def shown_level(db, name):
    """Angabe der App, nur Anzeige: vom letzten Rundenstart, sonst aus dem Chat. 0 = unbekannt."""
    row = (db.execute("SELECT level FROM cup_levels WHERE name=?", (name,)).fetchone()
           or db.execute("SELECT level FROM messages WHERE name=? ORDER BY id DESC LIMIT 1", (name,)).fetchone())
    return row[0] if row else 0


def overview(db, name, now):
    local = berlin(now)
    start = monday(local.date())
    end = datetime.combine(start+timedelta(days=7), datetime.min.time())
    left = end - local
    left += offset(now) - offset(now+left.total_seconds())   # Zeitumstellung am Sonntag
    day = play_day(db, name, now)
    state, score = load(db, day, name)
    table = standings(db, start)
    ranked = [[1+sum(p > points for p, _ in table), who, points] for points, who in table]
    own = next((row for row in ranked if row[1] == name), [0, name, 0])
    closed = (local-GRACE).date().isoformat()
    days = [[when, points, int(when < closed or json.loads(raw)["round"] == ROUNDS)]
            for when, raw, points in db.execute(
                "SELECT day,state,score FROM cup_plays WHERE name=? AND day>=? ORDER BY day",
                (name, (start-timedelta(days=7)).isoformat()))]
    winners = []
    for weeks in range(1, 11):
        week = start-timedelta(days=7*weeks)
        points, names = champions(db, week)
        if names:
            year, number, _ = week.isocalendar()
            winners.append([f"{year}-W{number:02}", points, names])
    earned = []   # auch die Vorwoche: Medaillen von Sonntagabend gehen sonst verloren
    for week in (start-timedelta(days=7), start):
        points = next((p for p, who in standings(db, week) if who == name), 0)
        earned.append([week.isoformat(), points, sum(points >= need for need, _ in MEDALS)])
    review = db.execute("SELECT verdict FROM cup_reviews WHERE name=? AND day>=? AND verdict<>1 ORDER BY day DESC LIMIT 1",
                        (name, start.isoformat())).fetchone()
    return {"name": name, "day": day.isoformat(), "left": int(left.total_seconds()), "round": state["round"] if state else -1,
            "score": score, "week": own[2], "rank": own[0], "medals": MEDALS, "weeks": earned, "days": days,
            "table": [[*row, shown_level(db, row[1])] for row in ranked[:10]], "champions": winners,
            "review": 0 if not review else 1 if review[0] == 0 else 2}


def second_account(db, name, day):
    """Hat diese Woche schon ein anderes Konto derselben PS4 gespielt?"""
    return db.execute("""SELECT 1 FROM cup_plays p JOIN installations i ON i.name=p.name
        WHERE i.installation=(SELECT installation FROM installations WHERE name=?) AND p.name<>? AND p.day>=? LIMIT 1""",
        (name, name, monday(day).isoformat())).fetchone() is not None


def shown(db, day, state, number):
    """Frage in der Reihenfolge dieses Spielers: (Pfad, Antworten, richtige Antwort)."""
    q = questions(db, day)[state["order"][number] if "order" in state else number]
    mix = state["mix"][number] if "mix" in state else range(4)
    answers = [q["answers"][i] for i in mix]
    return q["path"], answers, answers.index(q["answers"][q["correct"]])


def song_code(key, day, name, number, path):
    """Der Pfad verraet den Titel. Die App findet den Song, indem sie den Code fuer ihren Katalog nachrechnet."""
    text = f"{day.isoformat()}\n{name}\n{number}\n{path}"
    return hmac.new(key, text.encode(), hashlib.sha256).hexdigest()[:32]


def store(db, day, name, state, score):
    db.execute("UPDATE cup_plays SET state=?,score=? WHERE day=? AND name=?",
               (json.dumps(state), score, day.isoformat(), name))


def begin(db, data, name, now, key):
    """Startet die Runde und gibt nur die aktuelle Frage heraus. Ab dann laeuft ihre Zeit, auch bei erneutem Abruf."""
    level = data.get("level")
    if type(level) is int and 1 <= level <= 50:
        db.execute("INSERT OR REPLACE INTO cup_levels VALUES(?,?)", (name, level))
    day = play_day(db, name, now)
    state, score = load(db, day, name)
    if not state:
        if second_account(db, name, day):
            return 409, {}
        state = {"seq": 0, "round": 0, "long": 0, "missed": -1, "last": None, "times": [],
                 "order": RNG.sample(range(ROUNDS), ROUNDS), "mix": [RNG.sample(range(4), 4) for _ in range(ROUNDS)]}
        db.execute("INSERT INTO cup_plays VALUES(?,?,?,0)", (day.isoformat(), name, json.dumps(state)))
    if state.get("since") is not None and now-state["since"] > LIMIT+SLACK:   # App war zu: diese Frage ist verloren
        state.update(round=state["round"]+1, long=0, missed=-1, since=None)
    question, left = [], 0
    if state["round"] < ROUNDS:
        if state.get("since") is None:
            state["since"] = now
        path, answers, _ = shown(db, day, state, state["round"])
        question = [song_code(key, day, name, state["round"], path), answers]
        left = max(0, min(LIMIT, int(LIMIT-(now-state["since"]))))
    store(db, day, name, state, score)
    return 200, {"day": day.isoformat(), **{field: state[field] for field in ("seq", "round", "long", "missed")},
                 "score": score, "left": left, "question": question}


def answer(db, data, name, now):
    seq, number, pick = (data.get(key) for key in ("seq", "round", "pick"))
    if (not isinstance(data.get("day"), str) or type(seq) is not int or type(number) is not int
            or type(pick) is not int or not -2 <= pick <= 3):
        return 400, {}
    try:
        day = date.fromisoformat(data["day"])
    except ValueError:
        return 400, {}
    state, score = load(db, day, name)
    if not state or day not in (berlin(now).date(), (berlin(now)-GRACE).date()):
        return 409, {}
    if state["last"] and seq == state["seq"]:   # Antwort ging verloren: gleiches Ergebnis noch einmal
        action, reply = state["last"]
        return (200, reply) if action == [number, pick] else (409, {})
    if seq != state["seq"]+1 or number != state["round"] or number >= ROUNDS:
        return 409, {}
    if (pick == -1 and state["long"]) or (pick >= 0 and pick == state["missed"]):
        return 400, {}
    if state.get("since") is None:   # Frage wurde nie abgerufen
        return 409, {}
    correct = shown(db, day, state, number)[2]
    spent = now-state["since"]
    if pick == -2 or spent > LIMIT+SLACK:
        result = "late"
        state.update(round=number+1, long=0, missed=-1)
    elif pick == -1:
        result = "long"
        state["long"] = 1
    elif pick != correct and not state["long"]:
        result = "retry"
        state.update(long=1, missed=pick)
    else:
        result = "right" if pick == correct else "wrong"
        score += (50 if state["long"] else 100) if pick == correct else 0
        state.update(round=number+1, long=0, missed=-1)
    if state["round"] > number:
        state["since"] = None
        state.setdefault("times", []).append([round(spent, 1), int(result == "right")])
    reply = {"seq": seq, "result": result, "correct": correct if state["round"] > number else -1,
             "score": score, "round": state["round"]}
    state.update(seq=seq, last=[[number, pick], reply])
    store(db, day, name, state, score)
    fast = sum(right and seconds < TOO_FAST for seconds, right in state.get("times", ()))
    if state["round"] == ROUNDS and fast >= FAST_ANSWERS:
        db.execute("INSERT OR IGNORE INTO cup_reviews(day,name,reason) VALUES(?,?,?)",
                   (day.isoformat(), name, f"{fast} richtige Antworten unter {TOO_FAST} s"))
        return 200, {**reply, "_notify": f"Turnier: Runde von {name} am {day.isoformat()} pruefen ({fast} Blitzantworten)"}
    return 200, reply


def judge(db, name, day, counts):
    """Entscheidung des Betreibers, auch fuer Runden, die nicht von selbst aufgefallen sind."""
    if not db.execute("SELECT 1 FROM cup_plays WHERE day=? AND name=?", (day, name)).fetchone():
        return False
    db.execute("""INSERT INTO cup_reviews VALUES(?,?,'von Hand',?)
        ON CONFLICT(day,name) DO UPDATE SET verdict=excluded.verdict""", (day, name, 1 if counts else 2))
    return True


def handle(db, route, data, name, now, key=b""):
    if route == "/cup":
        return 200, overview(db, name, now)
    if route == "/cup/start":
        return begin(db, data, name, now, key)
    return answer(db, data, name, now)
