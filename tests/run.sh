#!/bin/sh
# PC-Tests der PS4-Fassung mit Speicherfehler-Erkennung: sh tests/run.sh [Dateien] [Startwert]
set -e
cd "$(dirname "$0")/.."
export PATH="/c/Program Files/LLVM/bin:$PATH"
o=build/audio; mkdir -p $o/music $o/queue
[ -f $o/tone.mp3 ] || ffmpeg -v error -f lavfi -i "sine=frequency=440:duration=20" -ac 2 -ar 44100 -b:a 128k $o/tone.mp3
[ -f $o/tone.wav ] || ffmpeg -v error -f lavfi -i "sine=frequency=440:duration=6" -ac 2 -ar 48000 $o/tone.wav
[ -f $o/high.wav ] || ffmpeg -v error -f lavfi -i "sine=frequency=3000:duration=6" -ac 2 -ar 48000 $o/high.wav
cp $o/tone.mp3 $o/tone.wav $o/high.wav $o/music/
cp "/c/Program Files/LLVM/lib/clang/"*/lib/windows/clang_rt.asan_dynamic-x86_64.dll $o/
clang -O1 -g -fsanitize=address -fno-omit-frame-pointer -D_CRT_SECURE_NO_WARNINGS -Wno-deprecated-declarations \
    '-DKZ_VERSION="host"' -DJB_TRACE_LEVEL=0 '-DKZ_MUSIC_DIR="music"' -Itests/host -Iinclude \
    tests/audio_host.c src/engine.c src/remote.c src/player.c src/log.c src/json_scan.c src/music_api.c -o $o/audio_host.exe
ffmpeg -v error -y -f lavfi -i "mandelbrot=size=160x160" -frames:v 1 $o/a.jpg
ffmpeg -v error -y -f lavfi -i "mandelbrot=size=120x96" -frames:v 1 -pix_fmt yuvj444p $o/b.jpg
ffmpeg -v error -y -f lavfi -i "mandelbrot=size=64x64" -frames:v 1 $o/c.png
clang -O1 -g -fsanitize=address -fno-omit-frame-pointer -D_CRT_SECURE_NO_WARNINGS -Itests/host -Iinclude \
    tests/parse_host.c src/json_scan.c src/catalog.c src/radio.c -o $o/parse_host.exe
$o/parse_host.exe 1500 "${2:-1}" assets/images/vault-home.json assets/images/music-index.json $o/a.jpg $o/b.jpg $o/c.png
clang -O1 -g -fsanitize=address -fno-omit-frame-pointer -D_CRT_SECURE_NO_WARNINGS '-DKZ_VERSION="2.00"' '-DUPDATE_DIR="pkg"' '-DUPDATE_AS="as.txt"' -Itests/host -Iinclude \
    -include stdio.h -include ps5.h tests/update_host.c src/update.c src/sha256.c src/json_scan.c -o $o/update_host.exe
mkdir -p $o/teil6; (cd $o/teil6 && ../update_host.exe)
# Vier unabhaengige Teile nebeneinander, jeder im eigenen Ordner; die kaputten Dateien auf zwei Startwerte verteilt.
n=${1:-1500}; seed=${2:-1}; pids=
part() {
    rm -rf "$o/$1"; mkdir -p "$o/$1/music" "$o/$1/queue"
    cp $o/tone.mp3 $o/tone.wav $o/high.wav "$o/$1/"; cp $o/tone.mp3 $o/tone.wav $o/high.wav "$o/$1/music/"
    (cd "$o/$1" && ../audio_host.exe "$2" "$3" "$4" > out.txt 2>&1) & pids="$pids $!"
}
clang -O1 -g -fsanitize=address -fno-omit-frame-pointer -D_CRT_SECURE_NO_WARNINGS -Wno-deprecated-declarations '-DKZ_VERSION="host"' -DKZ_BGM_MODULE -DKZ_CUSTOM_CORE '-DKZ_MUSIC_DIR="music"' -Itests/host -Iinclude -include stdio.h -include ps5.h tests/companion_host.c src/engine.c src/remote.c src/player.c src/log.c src/json_scan.c src/music_api.c -o build/audio/companion_host.exe
rm -rf $o/teil5; mkdir -p $o/teil5/music $o/teil5/queue; cp $o/tone.mp3 $o/tone.wav $o/high.wav $o/teil5/; cp $o/tone.mp3 $o/tone.wav $o/teil5/music/
(cd $o/teil5 && ../companion_host.exe > out.txt 2>&1) & pids=$!
part teil1 0 $seed a; part teil2 0 $seed b; part teil3 $((n-n/2)) $seed c; part teil4 $((n/2)) $((seed+1000)) c
bad=0; for p in $pids; do wait $p || bad=1; done
for t in 1 2 3 4 5; do echo "-- Teil $t"; tail -12 $o/teil$t/out.txt; done
exit $bad
