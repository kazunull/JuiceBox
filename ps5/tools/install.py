"""Kopiert einen fertigen App-Ordner per FTP nach /data/homebrew. Startet nichts, ueberschreibt nichts.
Aufruf: python tools/install.py <PS5-IP> PPSA99151   (Test-App)
        python tools/install.py <PS5-IP> PPSA99150   (JuiceBox)
        python tools/install.py <PS5-IP> PPSA99150 update   (vorhandene App erneuern, sie muss geschlossen sein)
Eine Verbindung, keine Wiederholungen. Erst ein Ablageordner ausserhalb von /data/homebrew, dann ein
einziges Umbenennen: So sieht ShadowMountPlus nie eine halb kopierte App."""
import ftplib
import io
import pathlib
import re
import sys
import time

EXECUTABLE = {".bin", ".prx", ".sprx"}


def originals(ftp):
    """Der FTP-Dienst liefert signierte Programme sonst als entpacktes ELF. SITE SELF schaltet nur um."""
    if "disabled" not in ftp.sendcmd("SITE SELF").lower() and "disabled" not in ftp.sendcmd("SITE SELF").lower():
        raise SystemExit("FTP-Dienst laesst sich nicht auf Originalgroessen stellen. Nichts geaendert.")


def fetch(ftp, name):
    data = io.BytesIO()
    ftp.retrbinary(f"RETR {name}", data.write, 256 * 1024)
    return data.getvalue()


def update(ftp, app, backup):
    """Erneuert die vorhandene App Datei fuer Datei: sichern, Ablage pruefen, umbenennen. eboot.bin kommt zuletzt,
    ein Abbruch davor laesst die alte Fassung lauffaehig. Eigene Daten liegen in /download0 und bleiben.
    param.json bleibt auf der Konsole wie registriert. Liefert die Namen der erneuerten Dateien."""
    target, stage = f"/data/homebrew/{app.name}", f"/data/juicebox_neu_{app.name}.datei"
    try:
        ftp.cwd(target)
    except ftplib.error_perm as e:
        raise SystemExit(f"{target} nicht gefunden ({e}). Nichts geaendert.")
    originals(ftp)
    ftp.cwd("/")
    names = [p.relative_to(app).as_posix() for p in sorted(app.rglob("*")) if p.is_file()]
    names = sorted((n for n in names if n != "sce_sys/param.json"), key=lambda n: n == "eboot.bin")
    changed = []
    for name in names:
        try:
            old = fetch(ftp, f"{target}/{name}")
        except ftplib.error_perm as e:
            if "no such file" not in str(e).lower():
                raise SystemExit(f"{name} nicht lesbar ({e}). Nichts geaendert.")
            old = None
        if old == (app / name).read_bytes():
            continue
        if old is not None:
            (backup / name).parent.mkdir(parents=True, exist_ok=True)
            (backup / name).write_bytes(old)
        changed.append(name)
    for name in changed:
        with (app / name).open("rb") as f:
            ftp.storbinary(f"STOR {stage}", f, 256 * 1024)
        if fetch(ftp, stage) != (app / name).read_bytes():
            raise SystemExit(f"{name} kam falsch an. Die alte Startdatei ist noch da, bitte nichts starten und melden.")
        if pathlib.Path(name).suffix in EXECUTABLE:
            ftp.voidcmd(f"SITE CHMOD 755 {stage}")
        ftp.rename(stage, f"{target}/{name}")
    wrong = [n for n in names if fetch(ftp, f"{target}/{n}") != (app / n).read_bytes()]
    if wrong:
        raise SystemExit(f"Unterschied nach dem Kopieren: {wrong}. Sicherung: {backup}")
    return changed


def upload(ftp, app):
    """Kopiert `app`, prueft jede Groesse und benennt am Ende um. Liefert Anzahl und Bytes."""
    stage, target = f"/data/juicebox_neu_{app.name}", f"/data/homebrew/{app.name}"
    for folder in (stage, target):
        try:
            ftp.cwd(folder)
        except ftplib.error_perm as e:
            if "no such file" in str(e).lower():
                continue
            raise SystemExit(f"{folder} nicht pruefbar ({e}). Nichts geaendert.")
        raise SystemExit(f"{folder} gibt es schon. Nichts geaendert.")
    originals(ftp)
    ftp.cwd("/")
    try:
        ftp.mkd("/data/homebrew")
    except ftplib.error_perm:
        pass                          # gibt es schon; ein echter Fehler zeigt sich beim Umbenennen
    ftp.mkd(stage)
    entries = sorted(app.rglob("*"))
    for p in entries:
        if p.is_dir():
            ftp.mkd(f"{stage}/{p.relative_to(app).as_posix()}")
    files = [p for p in entries if p.is_file()]
    total = sum(p.stat().st_size for p in files)
    for p in files:
        name = f"{stage}/{p.relative_to(app).as_posix()}"
        with p.open("rb") as f:
            ftp.storbinary(f"STOR {name}", f, 256 * 1024)
        ftp.voidcmd("TYPE I")
        if ftp.size(name) != p.stat().st_size:
            raise SystemExit(f"Groesse falsch: {name}. Der Ordner bleibt in {stage} und wird nicht gestartet.")
        if p.suffix in EXECUTABLE:    # ShadowMountPlus vor 1.7beta13a setzt das Ausfuehrungsrecht nicht selbst
            ftp.voidcmd(f"SITE CHMOD 755 {name}")
    ftp.rename(stage, target)
    return len(files), total


def main():
    if len(sys.argv) not in (3, 4) or sys.argv[3:] not in ([], ["update"]) or not re.fullmatch(r"PPSA9915[01]", sys.argv[2]):
        sys.exit(__doc__)
    root = pathlib.Path(__file__).resolve().parent.parent
    version = re.search(r"^VERSION\s*:=\s*(\S+)", (root / "Makefile").read_text(encoding="utf-8"), re.MULTILINE).group(1)
    app = root / "dist" / f"JuiceBox-PS5-{version}" / sys.argv[2]
    for name in ("eboot.bin", "sce_module/libc.prx", "sce_sys/param.json", "sce_sys/icon0.png"):
        if not (app / name).is_file():
            sys.exit(f"{name} fehlt: Der Ordner ist noch nicht startbar.")
    with ftplib.FTP() as ftp:
        ftp.connect(sys.argv[1], 2121, timeout=20)
        ftp.login()
        if sys.argv[3:]:
            backup = root / "backups" / time.strftime("konsole-vor-update-%Y-%m-%d-%H%M")
            print("Erneuert und verglichen:", ", ".join(update(ftp, app, backup)) or "nichts, war schon gleich")
            return
        count, size = upload(ftp, app)
    print(f"{count} Dateien, {size / 1e6:.1f} MB nach /data/homebrew/{app.name} kopiert und Groesse geprueft")


if __name__ == "__main__":
    main()
