"""Baut die Serveradresse aus server_address.txt verschleiert in include/server_secret.h ein."""
import pathlib
import re
import sys

root = pathlib.Path(__file__).resolve().parent.parent
source = root / "server_address.txt"
address = source.read_text(encoding="utf-8-sig").strip().rstrip("/") if source.exists() else ""
if address and not re.fullmatch(r"(https://[A-Za-z0-9.-]+|http://(10|172|192)\.[0-9.]+)(:[0-9]{1,5})?", address):
    sys.exit("server_address.txt: nur https://name oder http://<Heimnetz-IP>, optional mit :Port")
key_file = root / "app_key.txt"
key = key_file.read_text(encoding="utf-8-sig").strip() if key_file.exists() else ""
if key and not re.fullmatch("[0-9a-f]{64}", key):
    sys.exit("app_key.txt: 64 Zeichen 0-9a-f")
key_data = ",".join(str((b ^ (0xC3 + i * 11)) & 255) for i, b in enumerate(key.encode("ascii"))) or "0"
data = ",".join(str((b ^ (0x5A + i * 7)) & 255) for i, b in enumerate(address.encode("ascii"))) or "0"
text = f"/* Erzeugt von tools/server_secret.py, nicht weitergeben. */\n#define KZ_SERVER_LEN {len(address)}\n#define KZ_SERVER_BYTES {data}\n#define KZ_APPKEY_LEN {len(key)}\n#define KZ_APPKEY_BYTES {key_data}\n"
target = root / "include" / "server_secret.h"
if not target.exists() or target.read_text(encoding="utf-8") != text:
    target.write_text(text, encoding="utf-8")
print("Server eingebaut" if address else "Keine server_address.txt: Adresse kommt aus /data/juicebox/chat_server.txt")
