# JuiceBox 2.01 for PS5

Native PS5 app for the normal app sandbox (`x86_64-sie-ps5`), built with [ps5-payload-dev/sdk](https://github.com/ps5-payload-dev/sdk). No PS4 mode, no OpenOrbis libraries, no kernel access.

## Build

Requires Windows, LLVM, MSYS2 `make`, Python 3.10 or newer, ffmpeg (tests only) and the SDK in `C:/ps5-payload-sdk` (revision `dfcd88c5`).

1. Get [ps5-native-app-boilerplate](https://github.com/BlackBearRevived/ps5-native-app-boilerplate) at revision `1b8dc01` and put its source into `third_party/ps5-native-tool/src`, zlib 1.3.2 into `third_party/ps5-native-tool/zlib`. Compile `ps5-native-tool.exe` and `libc-builder.exe` from it with LLVM. Do not use the older revision `470695e`.
2. Run `powershell -ExecutionPolicy Bypass -File build.ps1`. It builds `dist/JuiceBox-PS5-2.01/` with `PPSA99150` (JuiceBox) and `PPSA99151` (a small test app) and checks every `eboot.bin`.
3. Run `python tools/release.py` to pack the ZIP with its checksum. With [ps5-pkgkit](https://github.com/BlackBearRevived/ps5-pkgkit) 0.3.0 in `third_party/ps5-pkgkit/ps5-pkgkit.pyz` it also builds a PKG, which takes several minutes.

The official chat server only accepts official builds. Everything else works in your own build.

## Copy to the console

`python tools/install.py <PS5 IP> PPSA99150` copies the app over FTP, starts nothing and overwrites nothing. With `update` at the end it backs up the old version first and replaces the start file last. Close JuiceBox before you update.

## Storage and log

Images come from `/app0`, own data is in `/download0`. The log is in the kernel log with the tag `[JuiceBox]`; record it with `python tools/klog.py <PS5 IP>`.

## Tests

- `sh tests/run.sh`: sound, network, images and memory (AddressSanitizer)
- `tools/preview.ps1`: renders every page on the PC
- `python tools/checks.py`, `python tests/eboot_test.py`, `python tests/install_test.py`
- `python tools/i18n_check.py`: all five languages
