"""Texte der App: Jeder braucht Franzoesisch, Spanisch und Russisch in src/i18n_table.inc.
python tools/i18n_check.py                 prueft
python tools/i18n_check.py --missing F     schreibt fehlende Texte als JSON [[en, de], ...] nach F
python tools/i18n_check.py --add F         uebernimmt {en: [fr, es, ru]} aus F und sortiert die Tabelle
"""
import json, pathlib, re, sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
TABLE = ROOT/'src'/'i18n_table.inc'
STR = re.compile(r'"((?:[^"\\]|\\.)*)"')
PAGE = re.search(r'#define UPDATE_PAGE +"([^"]+)', (ROOT/'include'/'update.h').read_text(encoding='utf-8')).group(1)
FORMAT = re.compile(r'%(?:%|[-+ #0]*[\d*]*(?:\.[\d*]+)?(?:hh|ll|[hlzjt])?[a-zA-Z])')
KEYS = re.compile(r'\b(?:L[123]|R[123]|OPTIONS)\b')
# Woerter, an denen die Fussleiste ihre Tastenbilder erkennt; sie bleiben englisch.
KEY = r'(?:Left|Right|Up|Down|D-pad|Stick|Triangle|Square|Circle|Touchpad|OPTIONS|[XO]|[LR][123])'
HINT = re.compile(rf'(?:^| {{3,}}|: )({KEY}(?: ?[/+] ?{KEY})*)(?=  )')


def keys(text): return HINT.findall(text)


def literal(s, i):
    """Zusammengesetztes Literal ab i bis Komma oder Klammer. None: kein fester Text."""
    out = ''
    while i < len(s):
        if s[i].isspace(): i += 1; continue
        if s[i] == '\\' and s[i+1] in '\r\n': i += 1; continue
        if s[i] in ',)': return out, i
        if s.startswith('UPDATE_PAGE', i): out += PAGE; i += 11; continue
        m = STR.match(s, i)
        if not m: return None, i
        out += m.group(1)
        i = m.end()
    return None, i


def collect():
    texts, bad = {}, []
    for f in [*sorted((ROOT/'src').glob('*.c')), *sorted((ROOT/'src').glob('*.inc')), *sorted((ROOT/'include').glob('*.h'))]:
        s = f.read_text(encoding='utf-8')
        for m in re.finditer(r'\b(KZ_TR|CT|loc|X)\(\s*(S_\w+\s*,)?', s):
            if (m.group(1) == 'X') != bool(m.group(2)) or s[s.rfind('\n', 0, m.start())+1:m.start()].lstrip().startswith('#define'): continue
            where = f'{f.name}:{s.count(chr(10), 0, m.start())+1}'
            de, i = literal(s, m.end())
            en, j = literal(s, i+1) if de is not None and s[i] == ',' else (None, i)
            if 'features[i].de' in s[m.end():m.end()+20]: continue              # Tabelle, siehe unten
            if en is None or s[j] != ')': bad.append((where, s[m.start():m.start()+90].split('\n')[0])); continue
            texts.setdefault(en, []).append((de, where))
    for m in re.finditer(r'^    \[\w+\]\s*= \{"([^"]*)",\s*"([^"]*)",\s*"/', (ROOT/'src'/'discover.c').read_text(encoding='utf-8'), re.M):
        texts.setdefault(m.group(2), []).append((m.group(1), 'discover.c'))
    return texts, bad


def table():
    rows = {}
    if TABLE.exists():
        for line in TABLE.read_text(encoding='utf-8').splitlines():
            words = STR.findall(line)
            if len(words) == 4: rows[words[0]] = words[1:]
    return rows


def raw(text):
    """Bytes, wie strcmp sie sieht."""
    return re.sub(r'\\(.)', lambda m: {'n': '\n', 't': '\t'}.get(m.group(1), m.group(1)), re.sub(r'\\u([0-9A-Fa-f]{4})', lambda m: chr(int(m.group(1), 16)), text)).encode()


def faults(en, rows):
    out = []
    for lang, text in zip(('fr', 'es', 'ru'), rows):
        if not text: out.append(f'{lang}: leer')
        order = sorted if '%H' in en else list                     # Datum: Tag und Monat duerfen tauschen
        if order(FORMAT.findall(text)) != order(FORMAT.findall(en)): out.append(f'{lang}: Platzhalter {FORMAT.findall(text)} statt {FORMAT.findall(en)}')
        if keys(en) != keys(text): out.append(f'{lang}: Tasten {keys(text)} statt {keys(en)}')
        if sorted(KEYS.findall(en)) != sorted(KEYS.findall(text)): out.append(f'{lang}: Tastennamen fehlen')
        if text.count('\\n') != en.count('\\n'): out.append(f'{lang}: Zeilenumbrueche')
        if en[:1] == ' ' and text[:1] != ' ' or en[-1:] == ' ' and text[-1:] != ' ': out.append(f'{lang}: Leerzeichen am Rand')
    return out


def main():
    sys.stdout.reconfigure(encoding='utf-8')
    texts, bad = collect()
    rows = table()
    if '--add' in sys.argv:
        rows.update(json.loads(pathlib.Path(sys.argv[-1]).read_text(encoding='utf-8')))
        rows = {en: rows[en] for en in sorted(rows, key=raw) if en in texts}
        TABLE.write_text('/* Englisch, Franzoesisch, Spanisch, Russisch. Sortiert, siehe tools/i18n_check.py. */\n' +
            ''.join('{' + ', '.join(f'"{t}"' for t in (en, *v)) + '},\n' for en, v in rows.items()), encoding='utf-8', newline='\n')
    missing = [en for en in texts if en and en not in rows]
    if '--missing' in sys.argv:
        pathlib.Path(sys.argv[-1]).write_text(json.dumps([[en, texts[en][0][0]] for en in missing], ensure_ascii=False, indent=0), encoding='utf-8')
        print(len(missing), 'fehlen von', len(texts))
        for b in bad: print('kein fester Text:', *b)
        return 0
    errors = [f'kein fester Text {w}: {t}' for w, t in bad] + [f'fehlt: {en!r} ({texts[en][0][1]})' for en in missing]
    errors += [f'{en!r} {x}' for en, v in rows.items() for x in faults(en, v)]
    if list(rows) != sorted(rows, key=raw): errors.append('Tabelle ist nicht sortiert')
    for e in errors[:60]: print(e)
    print(f'{len(texts)} Texte in 5 Sprachen, {len(errors)} Fehler')
    return bool(errors)


if __name__ == '__main__': sys.exit(main())
