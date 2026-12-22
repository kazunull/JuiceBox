$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$tc = 'C:/OpenOrbis/PS4Toolchain'
$bin = "$tc/bin/windows"
$env:PATH = 'C:/Program Files/LLVM/bin;C:/msys64/usr/bin;' + $env:PATH
$out = "$root/build/companion"
New-Item -ItemType Directory -Force -Path $out | Out-Null

$cflags = @('--target=x86_64-pc-freebsd12-elf','-fPIC','-funwind-tables','-c','-std=gnu11','-O2','-Wall',
            '-Wno-unused-function','-Wno-deprecated-non-prototype',
            '-isysroot',$tc,'-isystem',"$tc/include",
            '-I',"$root/include",'-I',"$root/third_party/GoldHEN_Plugins_SDK/include",
            '-DKZ_TITLE_ID=\"KZMU00001\"','-DKZ_VERSION=\"1.02\"','-DKZ_CUSTOM_CORE','-DKZ_BGM_MODULE','-DKZ_THREAD_STACK=(512 * 1024)')

$srcs = @('src/bgm/bgm_main.c','src/engine.c','src/player.c','src/net.c','src/log.c','src/music_api.c','src/json_scan.c','src/bgm/companion_main.c')
$objs = @()
foreach ($s in $srcs) {
    $name = ($s -replace '[\\/]', '_') -replace '\.c$', '.o'
    $obj = Join-Path $out $name
    & clang @cflags -o $obj (Join-Path $root $s)
    if ($LASTEXITCODE) { throw "compile failed: $s" }
    $objs += $obj
}

# Stub-Lib fuer libSceCustomMusicCore (Kopie des Toolchain-lib + unser .so)
$stubtc = Join-Path $out 'stubtc'
New-Item -ItemType Directory -Force -Path "$stubtc/lib" | Out-Null
Copy-Item -Recurse "$tc/lib/*" "$stubtc/lib/"
& clang -target x86_64-pc-linux-gnu -fuse-ld=lld -fPIC -shared -nostdlib -o "$stubtc/lib/libSceCustomMusicCore.so" "$root/src/bgm/musiccore_stub.c"
if ($LASTEXITCODE) { throw 'stub build failed' }

$ld = @('-m','elf_x86_64','-pie','--script',"$tc/link.x",'--eh-frame-hdr')
& ld.lld @objs -o "$out/companion.elf" @ld "-L$stubtc/lib" -lc -lkernel -lSceSysmodule -lSceAudioOut -lSceUserService -lSceNet -lSceSsl -lSceHttp -lSceCustomMusicCore "$tc/lib/crt1.o"
if ($LASTEXITCODE) { throw 'link failed' }

$env:OO_PS4_TOOLCHAIN = $stubtc
Push-Location $out
try {
    & "$bin/create-fself.exe" "-in=companion.elf" "-out=companion.oelf" "--eboot" "eboot2.bin" "--paid" "0x3800000000000011"
    if ($LASTEXITCODE) { throw 'fself failed' }
} finally { Pop-Location }

Copy-Item -Force "$out/eboot2.bin" "$root/eboot2.bin"
Get-FileHash "$root/eboot2.bin" -Algorithm SHA256 | Format-List Hash, Path
"Companion eboot2.bin gebaut."
