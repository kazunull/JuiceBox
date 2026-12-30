"""Packt den fertigen App-Ordner zum Veroeffentlichen: python tools/release.py -> dist/JuiceBox-PS5-<Version>.zip und .pkg, je mit .sha256
PKG: third_party/ps5-pkgkit/ps5-pkgkit.pyz 0.3.0 von BlackBearRevived (GPL-3.0), nicht im Repository."""
import hashlib, pathlib, re, shutil, subprocess, sys, zipfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
version = re.search(r'^VERSION\s*:=\s*(\S+)', (ROOT/'Makefile').read_text(encoding='utf-8'), re.M).group(1)
name = f'JuiceBox-PS5-{version}'            # so sucht src/update.c danach
app = ROOT/'dist'/name/'PPSA99150'
files = {f'PPSA99150/{p.relative_to(app).as_posix()}': p for p in sorted(app.rglob('*')) if p.is_file()}
for need in ('eboot.bin', 'sce_module/libc.prx', 'sce_sys/param.json', 'sce_sys/icon0.png'):
    if f'PPSA99150/{need}' not in files: sys.exit(f'Es fehlt {need}: zuerst build.ps1')
files |= {'INSTALL.txt': ROOT/'release/INSTALL.txt', 'NOTICES.txt': ROOT/'release/NOTICES.txt', 'LICENSE.txt': ROOT/'LICENSE'}
out = ROOT/'dist'/f'{name}.zip'
with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for path, source in files.items():
        z.writestr(zipfile.ZipInfo(path, (2026, 1, 1, 0, 0, 0)), source.read_bytes(), zipfile.ZIP_DEFLATED)
with zipfile.ZipFile(out) as z:
    if z.testzip() or any(z.read(path) != source.read_bytes() for path, source in files.items()): sys.exit('ZIP weicht vom Ordner ab')


def seal(path):
    digest = hashlib.sha256(path.read_bytes()).hexdigest()
    path.with_name(path.name + '.sha256').write_text(f'{digest}  {path.name}\n', encoding='ascii', newline='\n')
    print(f'{path.name}: {path.stat().st_size} Bytes, SHA-256 {digest}')


seal(out)
kit, want = ROOT/'third_party/ps5-pkgkit/ps5-pkgkit.pyz', '52f84d0b9b9e2a21abc00a0032a8de371296173d0d6a4563a4535118025df925'
if not kit.exists() or hashlib.sha256(kit.read_bytes()).hexdigest() != want: sys.exit('PKG-Werkzeug fehlt oder ist nicht 0.3.0: nur die ZIP ist fertig')
stage, pkg = ROOT/'build/pkg/PPSA99150', ROOT/'dist'/f'{name}.pkg'
if stage.exists(): shutil.rmtree(stage)
shutil.copytree(app, stage)
(stage/'assets/licenses').mkdir()                # die PKG hat keine Dateien neben der App
for text in ('NOTICES.txt', 'LICENSE.txt'): shutil.copy(files[text], stage/'assets/licenses'/text)
run = [sys.executable, '-I', str(kit)]
subprocess.run([*run, 'build', str(stage), '-o', str(pkg), '--jobs', '6', '--level', 'fast'], check=True)
subprocess.run([*run, 'verify', str(pkg)], check=True)
seal(pkg)
