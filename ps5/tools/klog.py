"""Schreibt das Kernel-Log der PS5 am PC mit, nur lesend: python tools/klog.py <PS5-IP>
Eine Verbindung, kein Neuversuch. Strg+C beendet. Datei: build/klog-<Zeit>.txt"""
import pathlib
import socket
import sys
import time

if len(sys.argv) != 2:
    sys.exit(__doc__)
path = pathlib.Path(__file__).resolve().parent.parent / "build" / time.strftime("klog-%Y%m%d-%H%M%S.txt")
path.parent.mkdir(exist_ok=True)
try:
    with socket.create_connection((sys.argv[1], 3232), timeout=10) as s, path.open("wb") as f:
        s.settimeout(1)                 # kurz, damit Strg+C unter Windows ankommt
        print(f"schreibt nach {path}")
        while True:
            try:
                data = s.recv(65536)
            except TimeoutError:
                continue
            if not data:
                print("PS5 hat die Verbindung beendet")
                break
            f.write(data)
            f.flush()
            for line in data.decode("utf-8", "replace").splitlines():
                if "[JuiceBox]" in line:
                    print(line)
except KeyboardInterrupt:
    print("beendet")
except OSError as e:
    sys.exit(f"keine Verbindung: {e}")
