"""Chat-Aufpasser: prueft jede Nachricht, bevor sie jemand sieht.

Eigene Woerter in words.txt neben der Datenbank, eines pro Zeile:
    wort     nur als ganzes Wort
    *wort    auch als Teil eines Wortes
    !wort    Eintrag aus der eingebauten Liste wieder erlauben
"""
import re
import unicodedata

# Deutsch und Englisch. Mit * auch innerhalb zusammengesetzter Woerter.
DEFAULT = """
*arschloch *wichser *hurensohn *huhrensohn *hurenkind *fotze *missgeburt *mistgeburt *schlampe *nutte
*spast *spasti *mongo *behindert *schwuchtel *kanake *neger *nigger *nigga *faggot *retard
*motherfucker *bitchass *kys *bastard *drecksau *dreckssau *penner *vollidiot
hure huren arsch fick ficken fickt idiot depp opfer spacko lappen hundesohn bitch whore slut
cunt cunts fuck fucker fucking asshole dickhead pussy dick shithead scumbag moron stfu gtfo
""".split()
PHRASES = ("kill yourself", "bring dich um", "haengt euch", "haeng dich", "geh sterben", "go die",
           "fick dich", "fuck you", "fuck off")

LOOKALIKE = str.maketrans({"0": "o", "1": "i", "3": "e", "4": "a", "5": "s", "7": "t", "@": "a", "$": "s",
                           "!": "i", "|": "i", "ä": "ae", "ö": "oe", "ü": "ue", "ß": "ss",
                           "а": "a", "е": "e", "о": "o", "р": "p", "с": "c", "х": "x", "і": "i", "у": "y"})
LINK = re.compile(r"(https?|hxxps?)\s*:|\bwww\.|discord\.gg|\b[a-z0-9-]{2,}\s*(\.|\[\.\]|\(\.\))\s*(com|net|org|de|gg|io|ru|xyz|tv|me|ly)\b")
PHONE = re.compile(r"(\+|00)?\d([ /-]?\d){8,}")


def normalize(text):
    text = unicodedata.normalize("NFKC", text).casefold()
    text = "".join(c for c in text if unicodedata.category(c) not in ("Cf", "Mn"))
    text = re.sub(r":[a-z]+:", " ", text)            # Sticker-Codes
    # "!" am Wortende ist ein Satzzeichen, kein i.
    text = re.sub(r"[!|]+(?![a-z0-9])", " ", text)
    return text.translate(LOOKALIKE)


def pattern(word):
    """'ass' trifft 'aaasss', aber nicht 'as': jede Buchstabenfolge mindestens so lang."""
    return "".join(f"{re.escape(run.group(1))}{{{len(run.group(0))},}}" for run in re.finditer(r"(.)\1*", word))


def targeted_abuse(text):
    """Standalone abusive slogan, including spellings allowed in account names."""
    return re.fullmatch(r"\W*(?:fk|fuck)[\W_]*juice(?:[\W_]*wrld)?\W*", normalize(text)) is not None


def build(extra=""):
    words: list[str] = list(DEFAULT)
    for line in extra.splitlines():
        line = line.strip().casefold()
        allow, part = line.startswith("!"), line.startswith("*")
        word = (line[1:] if allow or part else line).translate(LOOKALIKE)
        if allow:
            words = [w for w in words if w.lstrip("*") != word]
        elif word:
            words.append("*" + word if part else word)
    whole = [pattern(w) for w in words if not w.startswith("*")]
    part = [pattern(w.lstrip("*")) for w in words if w.startswith("*")]
    parts = []
    if whole:
        parts.append(r"(?<![a-z])(?:" + "|".join(whole) + r")(?![a-z])")
    if part:
        parts.append("|".join(part))
    parts.append("|".join(r"(?<![a-z])" + r"[^a-z]+".join(map(pattern, p.split())) for p in PHRASES))
    return re.compile("|".join(parts))


def check(text, rules):
    """Liefert den Grund, warum die Nachricht nicht erscheinen darf, sonst None."""
    plain = unicodedata.normalize("NFKC", text).casefold()
    if LINK.search(plain):
        return "Link"
    if PHONE.search(plain):
        return "Telefonnummer"
    clean = normalize(text)
    # "a r s c h" und "a.r.s.c.h" wieder zusammensetzen
    joined = re.sub(r"(?<![a-z])(?:[a-z][ ._*-]+){2,}[a-z](?![a-z])",
                    lambda m: re.sub(r"[^a-z]", "", m.group(0)), clean)
    if rules.search(clean) or rules.search(joined):
        return "Beleidigung"
    return None
