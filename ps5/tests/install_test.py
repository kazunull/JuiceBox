"""Prueft tools/install.py gegen einen nachgebauten FTP-Server im Temp-Ordner: python tests/install_test.py"""
import ftplib
import pathlib
import sys
import tempfile

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent.parent / "tools"))
import install


class FakeFtp:
    def __init__(self, root, cut=None, error="550 No such file or directory", self_mode=True):
        self.root, self.cut, self.modes, self.renames = root, cut, [], 0
        self.error, self.self_mode, self.order = error, self_mode, []

    def path(self, name):
        return self.root / name.lstrip("/")

    def cwd(self, name):
        if not self.path(name).is_dir():
            raise ftplib.error_perm(self.error)

    def mkd(self, name):
        if self.path(name).exists():
            raise ftplib.error_perm("550")
        self.path(name).mkdir()

    def storbinary(self, command, f, _block):
        name = command.split(" ", 1)[1]
        assert not name.startswith("/data/homebrew"), "schreibt direkt in den ueberwachten Ordner"
        data = f.read()
        self.path(name).write_bytes(data[:-1] if name.endswith(str(self.cut)) else data)

    def size(self, name):         # wie ftpsrv: signierte Programme mit der Groesse des entpackten ELF
        return self.path(name).stat().st_size - (7 if self.self_mode and name.endswith("eboot.bin") else 0)

    def sendcmd(self, command):
        assert command == "SITE SELF"
        self.self_mode = not self.self_mode
        return f"200 SELF transfer mode {'enabled' if self.self_mode else 'disabled'}"

    def voidcmd(self, command):
        if command.startswith("SITE"):
            assert command.startswith("SITE CHMOD 755 /data/juicebox_neu_")
            self.modes.append(command.rsplit("/", 1)[1])

    def rename(self, old, new):
        assert self.path(old).is_file() or not self.path(new).exists()     # nur einzelne Dateien ersetzen
        self.renames += 1
        self.order.append(new.rsplit("/", 1)[1])
        self.path(old).replace(self.path(new))

    def retrbinary(self, command, write, _block):
        path = self.path(command.split(" ", 1)[1])
        if not path.is_file():
            raise ftplib.error_perm(self.error)
        assert not self.self_mode
        write(path.read_bytes())


def fails(ftp, app):
    try:
        install.upload(ftp, app)
    except SystemExit:
        return True
    return False


with tempfile.TemporaryDirectory() as tmp:
    base = pathlib.Path(tmp)
    app = base / "PPSA99151"
    for name in ("eboot.bin", "sce_module/libc.prx", "sce_sys/param.json", "assets/fonts/a.ttf"):
        (app / name).parent.mkdir(parents=True, exist_ok=True)
        (app / name).write_bytes(name.encode() * 50)
    for case in ("gut", "abbruch", "gesperrt", "umgeschaltet"):
        (base / case / "data").mkdir(parents=True)

    good = FakeFtp(base / "gut")
    assert install.upload(good, app)[0] == 4
    done = base / "gut/data/homebrew/PPSA99151"
    assert (done / "sce_module/libc.prx").read_bytes() == (app / "sce_module/libc.prx").read_bytes()
    assert sorted(good.modes) == ["eboot.bin", "libc.prx"] and good.renames == 1
    assert not (base / "gut/data/juicebox_neu_PPSA99151").exists()
    assert fails(good, app) and good.renames == 1            # schon da: nichts anfassen

    bad = FakeFtp(base / "abbruch", cut="a.ttf")
    assert fails(bad, app) and not (base / "abbruch/data/homebrew/PPSA99151").exists()
    locked = FakeFtp(base / "gesperrt", error="550 Permission denied")
    assert fails(locked, app) and not any((base / "gesperrt/data").iterdir())    # unklar heisst: nichts anfassen
    assert install.upload(FakeFtp(base / "umgeschaltet", self_mode=False), app)[0] == 4
    new = base / "neu/PPSA99151"                                  # Aktualisieren: neue, geaenderte und gleiche Dateien
    for name, data in (("eboot.bin", b"neu" * 99), ("sce_module/libc.prx", (app / "sce_module/libc.prx").read_bytes()),
                       ("sce_sys/param.json", b"2.0"), ("assets/fonts/a.ttf", b"x"), ("assets/fonts/b.ttf", b"y")):
        (new / name).parent.mkdir(parents=True, exist_ok=True)
        (new / name).write_bytes(data)
    param = (done / "sce_sys/param.json").read_bytes()
    broken = FakeFtp(base / "gut", cut=".datei")
    try:
        install.update(broken, new, base / "sicherung0")
        raise AssertionError("kaputte Uebertragung nicht bemerkt")
    except SystemExit:
        assert (done / "eboot.bin").read_bytes() == (app / "eboot.bin").read_bytes() and not broken.order
    again = FakeFtp(base / "gut")
    assert install.update(again, new, base / "sicherung") == ["assets/fonts/a.ttf", "assets/fonts/b.ttf", "eboot.bin"]
    assert again.order[-1] == "eboot.bin" and again.modes == ["juicebox_neu_PPSA99151.datei"]
    assert (done / "eboot.bin").read_bytes() == b"neu" * 99 and (done / "sce_sys/param.json").read_bytes() == param
    assert (base / "sicherung/eboot.bin").read_bytes() == (app / "eboot.bin").read_bytes()
    assert not install.update(FakeFtp(base / "gut"), new, base / "sicherung2")
    try:
        install.update(FakeFtp(base / "abbruch"), new, base / "sicherung3")
        raise AssertionError("fehlende App nicht bemerkt")
    except SystemExit:
        pass
print("install: OK")
