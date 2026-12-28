"""Beschaedigt eine gueltige eboot.bin gezielt; tools/check_eboot.py muss jede Fassung ablehnen: python tests/eboot_test.py"""
import pathlib
import struct
import subprocess
import sys

root = pathlib.Path(__file__).resolve().parent.parent
good = (root / "build/ps5/probe.bin").read_bytes()
bad = root / "build/ps5/probe-bad.bin"


def accepted(data):
    bad.write_bytes(data)
    run = subprocess.run([sys.executable, root / "tools/check_eboot.py", root / "build/ps5/probe-pie.elf", bad, "C:/ps5-payload-sdk"], capture_output=True)
    assert run.returncode in (0, 3), run.stderr.decode()   # 3 = abgelehnt, alles andere ist ein Fehler im Pruefer
    return run.returncode == 0


def flipped(at):
    return good[:at] + bytes([good[at] ^ 1]) + good[at + 1:]


assert accepted(good)
count = struct.unpack_from("<H", good, 24)[0]
base = 32 + 32 * count
tried = 0
for i in range(count):
    flags, offset, size, _ = struct.unpack_from("<QQQQ", good, 32 + 32 * i)
    if flags & 0x800:                       # Inhalt eines Programmkopfs
        head = struct.unpack_from("<IIQQQQQQ", good, base + 64 + 56 * (flags >> 20 & 0xFFF))
        if head[1] in (1, 4):               # Code und Konstanten: hier zaehlt jedes Byte
            for at in {offset + 0x40, offset + size // 3}:
                tried += 1
                assert not accepted(flipped(at)), f"nicht bemerkt: Byte {at - offset:#x} von {size:#x}"
assert not accepted(flipped(base + 24)), "falsche Startadresse"
assert not accepted(flipped(0)), "falsche Kennung"
assert not accepted(flipped(base + 18)), "falscher Prozessor"
assert not accepted(flipped(base + 16)), "falscher Dateityp"
assert not accepted(good[:len(good) // 2]), "halbe Datei"
bad.unlink()
print(f"eboot: OK, {tried} beschaedigte Stellen und 5 falsche Koepfe abgelehnt")
