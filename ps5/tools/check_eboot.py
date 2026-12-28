"""Prueft eine eboot.bin gegen das PIE, aus dem sie entstand. Eigener Leser, nutzt das Signier-Werkzeug nicht.
Aufruf: python tools/check_eboot.py <pie.elf> <eboot.bin> <SDK>
       python tools/check_eboot.py <pie.elf> --platz <Zahl>   (Name zur Meldung "Funktion fehlt, Platz <Zahl>")
Vergleicht nach dem Anwenden der Relocations das ganze Speicherbild und jede importierte Funktion."""
import base64
import hashlib
import pathlib
import struct
import sys
import zlib

LOAD, DYNAMIC, PROCPARAM = 1, 2, 0x61000001
ABS64, GLOB_DAT, JUMP_SLOT, RELATIVE = 1, 6, 7, 8
# Diese Module hat die PS5 (14.42) in JuiceBox geladen, laut Modulliste im Kernel-Log. Funktionen aus anderen sind leer.
LOADED = {"libkernel", "libSceLibcInternal", "libSceSysmodule", "libSceSystemService", "libSceUserService", "libScePad", "libSceVideoOut",
          "libSceAudioOut", "libSceNet", "libSceSsl", "libSceHttp", "libSceCommonDialog"}
LATE = {"libSceImeDialog": {"sceImeDialogInit", "sceImeDialogGetStatus", "sceImeDialogGetResult", "sceImeDialogTerm"}}   # laedt text_input.c
LINK_DATA = {".dynamic", ".dynsym", ".dynstr", ".hash", ".gnu.hash", ".rela.dyn", ".rela.plt", ".gnu.version", ".gnu.version_r"}


def nid(name):
    digest = hashlib.sha1(name.encode() + bytes.fromhex("518D64A635DED8C1E6B039B1C3E55230")).digest()
    return base64.b64encode(digest[:8][::-1], b"+-").decode().rstrip("=")


def text(data, at):
    return data[at:data.index(b"\0", at)].decode()


def headers(elf, base=0):
    assert elf[base:base + 6] == b"\x7fELF\x02\x01", "kein 64-Bit-ELF"
    at, size, count = struct.unpack_from("<Q", elf, base + 32)[0], *struct.unpack_from("<HH", elf, base + 54)
    assert size == 56 and struct.unpack_from("<H", elf, base + 18)[0] == 62, "nicht x86-64"
    keys = "type flags offset address physical filesz memsz align".split()
    return [dict(zip(keys, struct.unpack_from("<IIQQQQQQ", elf, base + at + i * 56))) for i in range(count)]


def sections(elf):
    at, size, count, names = struct.unpack_from("<Q", elf, 40)[0], *struct.unpack_from("<HHH", elf, 58)
    raw = [struct.unpack_from("<IIQQQQIIQQ", elf, at + i * size) for i in range(count)]
    return {text(elf, raw[names][4] + s[0]): dict(type=s[1], flags=s[2], address=s[3], offset=s[4], size=s[5]) for s in raw}


def unwrap(data):
    """Liefert Programmkoepfe und den Inhalt je Programmkopf aus dem signierten Behaelter."""
    assert struct.unpack_from("<I", data)[0] == 0x1D3D154F, "falsche Kennung"
    assert struct.unpack_from("<Q", data, 16)[0] <= len(data), "Groessenangabe zu gross"
    count = struct.unpack_from("<H", data, 24)[0]
    base = 32 + 32 * count
    assert data[base + 7] == 9 and struct.unpack_from("<H", data, base + 16)[0] == 0xFE10, "kein PS5-Programm"
    program, content, end = headers(data, base), {}, 0
    for i in range(count):
        flags, offset, stored, plain = struct.unpack_from("<QQQQ", data, 32 + 32 * i)
        assert offset + stored <= len(data), "Abschnitt ragt ueber das Dateiende"
        assert not flags & 2, "Abschnitt verschluesselt"
        assert offset >= end, "Abschnitte ueberlappen"
        end = offset + stored
        if flags & 0x800:
            piece = data[offset:offset + stored]
            if flags & 8:
                unpack, out = zlib.decompressobj(), b""
                while piece:
                    out += unpack.decompress(piece)
                    piece = unpack.unused_data.lstrip(b"\0") if unpack.eof else b""
                    unpack = zlib.decompressobj()
                piece = out
            content[flags >> 20 & 0xFFF] = piece[:program[flags >> 20 & 0xFFF]["filesz"]]
    return program, content, struct.unpack_from("<Q", data, base + 24)[0]


def memory(program, content):
    loads = [(p, content[i]) for i, p in enumerate(program) if p["type"] == LOAD]
    image = bytearray(max(p["address"] + p["memsz"] for p, _ in loads))
    last = 0
    for p, body in loads:
        assert p["address"] >= last and p["memsz"] >= p["filesz"] == len(body), "Speicherbereiche ueberlappen oder unvollstaendig"
        assert p["address"] % 0x4000 == p["offset"] % 0x4000, "Bereich nicht seitengleich"
        last = p["address"] + p["memsz"]
        image[p["address"]:p["address"] + len(body)] = body
    return image


def relocate(image, blob, names):
    """Traegt RELATIVE ein und liefert Adresse -> (Art, Name, Zusatz) fuer Importe."""
    imports, seen = {}, set()
    for at in range(0, len(blob), 24):
        where, info, addend = struct.unpack_from("<QQq", blob, at)
        assert where + 8 <= len(image) and where not in seen, "Relocation ausserhalb oder doppelt"
        seen.add(where)
        if info & 0xFFFFFFFF == RELATIVE:
            assert 0 <= addend <= len(image)
            struct.pack_into("<Q", image, where, addend)
        else:
            assert info & 0xFFFFFFFF in (ABS64, GLOB_DAT, JUMP_SLOT), f"unbekannte Relocation {info & 0xFFFFFFFF}"
            imports[where] = (info & 0xFFFFFFFF, names[info >> 32], addend)
    return imports


def slot_name(path, slot):
    pie = pathlib.Path(path).read_bytes()
    sec = sections(pie)
    body = lambda n: pie[sec[n]["offset"]:sec[n]["offset"] + sec[n]["size"]]
    for where, info, _ in struct.iter_unpack("<QQq", body(".rela.dyn")):
        if where == sec[".got"]["address"] + 8 * slot and info >> 32:
            return text(body(".dynstr"), struct.unpack_from("<I", body(".dynsym"), 24 * (info >> 32))[0])
    return "kein Import"


def main():
    if sys.argv[2] == "--platz":
        return print(slot_name(sys.argv[1], int(sys.argv[3])))
    pie, eboot, sdk = pathlib.Path(sys.argv[1]).read_bytes(), pathlib.Path(sys.argv[2]).read_bytes(), pathlib.Path(sys.argv[3])
    # Seite 1: das PIE von ld.lld
    old = headers(pie)
    sec = sections(pie)
    source = memory(old, {i: pie[p["offset"]:p["offset"] + p["filesz"]] for i, p in enumerate(old)})
    body = lambda n: pie[sec[n]["offset"]:sec[n]["offset"] + sec[n]["size"]] if n in sec else b""
    names = [text(body(".dynstr"), struct.unpack_from("<I", body(".dynsym"), i)[0]) for i in range(0, len(body(".dynsym")), 24)]
    wanted = relocate(source, body(".rela.dyn") + body(".rela.plt"), names)

    got_table = sec[".got"]
    for where in range(got_table["address"], got_table["address"] + got_table["size"], 8):   # sonst meldet die Startpruefung falsch
        assert where in wanted or source[where:where + 8] != bytes(8), f"leerer Platz {where:#x} ohne Import"

    for where, (_, name, _) in wanted.items():      # nur dort sieht die Startpruefung nach
        assert 0 <= where - got_table["address"] < got_table["size"], f"{name}: Adresse steht ausserhalb von .got"

    # Seite 2: die eboot.bin
    program, content, entry = unwrap(eboot)
    result = memory(program, content)
    assert entry == struct.unpack_from("<Q", pie, 24)[0], "Startadresse anders"
    dyn = next(p for p in program if p["type"] == DYNAMIC)
    tags, libraries, modules = {}, {}, {}
    for at in range(dyn["address"], dyn["address"] + dyn["memsz"], 16):
        tag, value = struct.unpack_from("<QQ", result, at)
        if tag == 0:
            break
        tags.setdefault(tag, []).append(value)
    one = lambda *t: next(tags[x][0] for x in t if x in tags)
    strings = one(5, 0x61000035)
    for value in tags.get(0x61000045, []) + tags.get(0x6100000F, []):
        modules[value >> 48] = text(result, strings + (value & 0xFFFFFFFF))
    for value in tags.get(0x61000049, []) + tags.get(0x61000015, []):
        libraries[value >> 48] = text(result, strings + (value & 0xFFFFFFFF))
    symbols = one(6, 0x61000039)
    found = [text(result, strings + struct.unpack_from("<I", result, symbols + 24 * i)[0]) for i in range(len(names))]
    rela = result[one(7, 0x6100002F):][:one(8, 0x61000031)]
    plt = bytes(result[one(23, 0x61000029):][:one(2, 0x6100002D)]) if (23 in tags or 0x61000029 in tags) else b""
    got = relocate(result, bytes(rela) + plt, found)

    # Importe: gleiche Stelle, gleiche Art, richtige Kennung, Funktion wirklich in genau dieser Bibliothek
    assert got.keys() == wanted.keys(), "Importstellen verschieden"
    exports = {}
    for path in [*(sdk / "target/lib").glob("*.so"), *pathlib.Path("build/ps5").glob("libSce*.so")]:
        raw = path.read_bytes()
        s = sections(raw)
        for i in range(24, s[".dynsym"]["size"], 24):
            name, _, _, index = struct.unpack_from("<IBBH", raw, s[".dynsym"]["offset"] + i)
            if index:
                exports.setdefault(path.stem.removeprefix("lib"), set()).add(text(raw, s[".dynstr"]["offset"] + name))
    code = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+-"
    used = {}
    for where, (kind, name, addend) in wanted.items():
        new_kind, mangled, new_addend = got[where]
        ident, library, module = mangled.split("#")
        assert (kind, nid(name), addend) == (new_kind, ident, new_addend), f"{name}: {mangled}"
        library = libraries[code.index(library)]
        assert library.removeprefix("lib") == modules[code.index(module)].removeprefix("lib"), (name, library)
        assert name in exports[library.removeprefix("lib")], f"{name} nicht in {library}"
        plain = "lib" + library.removeprefix("lib")
        assert plain in LOADED or name in LATE.get(plain, ()), f"{name}: {library} laedt die PS5 nicht in eine App"
        used.setdefault(library, set()).add(name)

    # Speicherbild: jeder Abschnitt des Programms muss gleich ankommen
    compared = 0
    for name, s in sec.items():
        if s["flags"] & 2 and name not in LINK_DATA:
            assert source[s["address"]:s["address"] + s["size"]] == result[s["address"]:s["address"] + s["size"]], f"{name} verschieden"
            compared += s["size"]
            home = next(p for p in program if p["type"] == LOAD and p["address"] <= s["address"] and s["address"] + s["size"] <= p["address"] + p["memsz"])
            assert home["flags"] == (1 if s["flags"] & 4 else 6 if s["flags"] & 1 else 4), f"{name}: falsche Rechte {home['flags']}"
    param = next(p for p in program if p["type"] == PROCPARAM)["address"]
    assert result[param + 8:param + 12] == b"ORBI"
    assert not any(s["flags"] & 2 and s["address"] < param + 96 and param < s["address"] + s["size"] for n, s in sec.items() if n not in LINK_DATA), "Prozessdaten ueberdecken das Programm"
    print(f"{sys.argv[2]}: OK, {compared} Bytes gleich, {len(wanted)} Importe richtig: " + ", ".join(f"{k} {len(v)}" for k, v in sorted(used.items())))


if __name__ == "__main__":
    try:
        main()
    except (AssertionError, KeyError, IndexError, StopIteration, ValueError, struct.error, zlib.error) as e:
        print(f"{sys.argv[2]}: ABGELEHNT, {type(e).__name__}: {e}")
        sys.exit(3)
