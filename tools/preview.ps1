param([string]$SdlRoot = $env:SDL2_ROOT)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
if (!$env:OO_PS4_TOOLCHAIN) { $env:OO_PS4_TOOLCHAIN = 'C:/OpenOrbis/PS4Toolchain' }
if (!$SdlRoot) {
    $SdlRoot = Join-Path $env:TEMP 'juicebox-sdl2/SDL2-2.32.10'
    if (!(Test-Path -LiteralPath "$SdlRoot/include/SDL.h")) {
        $folder = Split-Path -Parent $SdlRoot
        $null = New-Item -ItemType Directory -Force $folder
        $zip = Join-Path $folder 'SDL2-devel-2.32.10-VC.zip'
        Invoke-WebRequest 'https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/SDL2-devel-2.32.10-VC.zip' -OutFile $zip
        Expand-Archive -LiteralPath $zip -DestinationPath $folder -Force
    }
}
$clang = (Get-Command clang.exe -ErrorAction SilentlyContinue).Source
if (!$clang) { $clang = 'C:/Program Files/LLVM/bin/clang.exe' }
Push-Location $root
try {
    $null = New-Item -ItemType Directory -Force dist,build/preview
    $units = @('tools/preview_host.c','src/ui.c','src/i18n.c','src/browse.c','src/json_scan.c',
               'src/radio.c','src/cloud.c','src/sha256.c','src/update.c','src/tracker.c','src/charts.c','src/lyrics.c','src/extras.c','src/emoji.c','src/qr.c','src/discover.c','src/cover.c','src/vault.c','src/profile.c','src/music_api.c')
    $objects = foreach ($source in $units) {
        $object = 'build/preview/' + [IO.Path]::GetFileNameWithoutExtension($source) + '.obj'
        $argsForC = @('-O2','-D_CRT_SECURE_NO_WARNINGS','-DKZ_PREVIEW',
                      '-include','tools/preview/home_alloc.h','-Itools/preview-stubs','-Iinclude','-idirafter',"$env:OO_PS4_TOOLCHAIN/include",
                      '-c',$source,'-o',$object)
        & $clang @argsForC
        if ($LASTEXITCODE) { throw "Preview compile failed for $source" }
        $object
    }
    $argsForCpp = @('-O2','-fno-exceptions','-fno-rtti','-D_CRT_SECURE_NO_WARNINGS',
                    "-I$SdlRoot/include",'-idirafter',"$env:OO_PS4_TOOLCHAIN/include",'tools/shot.cpp')
    & $clang @argsForCpp @objects "$SdlRoot/lib/x64/SDL2.lib" -o build/preview/shot.exe
    if ($LASTEXITCODE) { throw 'Preview link failed' }
    Copy-Item -LiteralPath "$SdlRoot/lib/x64/SDL2.dll" -Destination build/preview -Force
    & $clang -O1 -w -D_CRT_SECURE_NO_WARNINGS -DKZ_PREVIEW -Itools/preview-stubs -Iinclude -idirafter "$env:OO_PS4_TOOLCHAIN/include" tools/clip_ipc_test.c -o build/preview/clip_ipc.exe
    if ($LASTEXITCODE) { throw 'Clip test compile failed' }
    & ./build/preview/clip_ipc.exe
    if ($LASTEXITCODE) { throw 'Clip test failed' }
    & ./build/preview/shot.exe dist/preview_home.png
    if ($LASTEXITCODE) { throw 'Preview render failed' }
    if (!$env:JB_HOME_LAYOUT_ONLY -or $env:JB_NP_LAYOUT_ONLY) { & "$PSScriptRoot/preview/now_playing.ps1" }
    & "$PSScriptRoot/preview/home.ps1"
    if ($env:JB_HOME_LAYOUT_ONLY) { return }
    & ./build/preview/shot.exe dist/preview_profile.png profile
    if ($LASTEXITCODE) { throw 'Profile preview render failed' }
    & ./build/preview/shot.exe dist/preview_lyrics.png lyrics
    if ($LASTEXITCODE) { throw 'Lyrics preview render failed' }
    foreach ($mode in 'extras','quiz','level','universe','party','result','chat','stress','radio','radio_on','radio_off','radio_empty','radio_queue','radio_motion','radio_lyrics','radio_chat','favorites','chat_panel','chat_keys','settings','cup','cup_quiz','cards','cards_pack','cards_reveal') {
        & ./build/preview/shot.exe "dist/preview_$mode.png" $mode
        if ($LASTEXITCODE) { throw "$mode preview render failed" }
    }
    $env:JB_SHELL = '1'
    try {
        foreach ($mode in 'universe','party','quiz','radio','radio_on','radio_off','cup','cards') {
            & ./build/preview/shot.exe "build/preview/shell_$mode.png" $mode
            if ($LASTEXITCODE) { throw "$mode with background playback failed" }
        }
    } finally { Remove-Item Env:JB_SHELL }
} finally {
    Pop-Location
}
