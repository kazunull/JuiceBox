param([string]$SdlRoot = $env:SDL2_ROOT)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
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
    $units = @('tools/preview_host.c','src/ui.c','src/theme.c','src/i18n.c','src/browse.c','src/json_scan.c',
               'src/radio.c','src/cloud.c','src/update.c','src/explore.c','src/stats.c','src/backup.c','src/sha256.c','src/tracker.c','src/charts.c','src/lyrics.c','src/extras.c','src/grid_rules.c','src/emoji.c','src/qr.c','src/discover.c','src/cover.c','src/vault.c','src/catalog.c','src/profile.c','src/music_api.c')
    $objects = foreach ($source in $units) {
        $object = 'build/preview/' + [IO.Path]::GetFileNameWithoutExtension($source) + '.obj'
        $argsForC = @('-O2','-D_CRT_SECURE_NO_WARNINGS','-DKZ_PREVIEW','-DJB_TRACE_LEVEL=0',
                      '-include','tools/preview/home_alloc.h','-Itools/preview-stubs','-Iinclude',
                      '-c',$source,'-o',$object)
        & $clang @argsForC
        if ($LASTEXITCODE) { throw "Preview compile failed for $source" }
        $object
    }
    $argsForCpp = @('-O2','-fno-exceptions','-fno-rtti','-D_CRT_SECURE_NO_WARNINGS',
                    "-I$SdlRoot/include",'-Iinclude','tools/shot.cpp')
    & $clang @argsForCpp @objects "$SdlRoot/lib/x64/SDL2.lib" -o build/preview/shot.exe
    if ($LASTEXITCODE) { throw 'Preview link failed' }
    Copy-Item -LiteralPath "$SdlRoot/lib/x64/SDL2.dll" -Destination build/preview -Force
    & ./build/preview/shot.exe dist/preview_home.png
    if ($LASTEXITCODE) { throw 'Preview render failed' }
    if (!$env:JB_HOME_LAYOUT_ONLY -or $env:JB_NP_LAYOUT_ONLY) { & "$PSScriptRoot/preview/now_playing.ps1" }
    & "$PSScriptRoot/preview/home.ps1"
    if ($env:JB_HOME_LAYOUT_ONLY) { return }
    & ./build/preview/shot.exe dist/preview_profile.png profile
    if ($LASTEXITCODE) { throw 'Profile preview render failed' }
    & ./build/preview/shot.exe dist/preview_lyrics.png lyrics
    if ($LASTEXITCODE) { throw 'Lyrics preview render failed' }
    foreach ($mode in 'extras','quiz','level','universe','party','result','chat','stress','radio','radio_on','radio_off','radio_empty','radio_queue','radio_motion','radio_lyrics','radio_chat','favorites','chat_panel','chat_keys','settings','cup','cup_quiz','cards','cards_pack','cards_reveal','grid','grid_fx','grid_over','library','albums','album','tracker','charts','discover','search','downloads','opt_play','opt_look','opt_view','opt_data','opt_sys','nav','mini','radio_report','explore','update_load','update','update_fail') {
        & ./build/preview/shot.exe "dist/preview_$mode.png" $mode
        if ($LASTEXITCODE) { throw "$mode preview render failed" }
    }
} finally {
    Pop-Location
}
