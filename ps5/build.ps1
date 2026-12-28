# Baut JuiceBox nativ fuer PS5 und stellt den App-Ordner zusammen. Baut und prueft danach eboot.bin und libc.prx.
param([string]$Sdk = 'C:/ps5-payload-sdk')
$ErrorActionPreference = 'Stop'
if (!(Test-Path "$Sdk/target/lib/libkernel.so")) { throw "PS5-SDK fehlt: $Sdk (ps5-payload-dev/sdk)" }
$make = 'C:/msys64/usr/bin/make.exe'
$env:PATH = 'C:/Program Files/LLVM/bin;C:/msys64/usr/bin;' + $env:PATH
Push-Location $PSScriptRoot
try {
    & python tools/server_secret.py
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
    & $make clean | Out-Null            # Auslieferung immer aus frischen Objekten
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
    & $make -j8 "SDK=$Sdk" all
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
    $version = (Select-String -Path Makefile -Pattern '^VERSION\s*:=\s*(\S+)').Matches[0].Groups[1].Value
    $out = "dist/JuiceBox-PS5-$version"
    if (Test-Path $out) { Remove-Item -Recurse -Force $out }
    $app = "$out/PPSA99150"
    $null = New-Item -ItemType Directory -Force "$app/sce_sys","$app/assets"
    Copy-Item sce_sys/icon0.png,sce_sys/param.json "$app/sce_sys"
    Copy-Item -Recurse assets/fonts,assets/images "$app/assets"
    Copy-Item build/ps5/app-pie.elf,build/ps5/probe-pie.elf $out
    $probe = "$out/PPSA99151"           # Test-App: eigene Kennung, damit sie neben JuiceBox liegen kann
    $null = New-Item -ItemType Directory -Force "$probe/sce_sys","$probe/assets/fonts"
    Copy-Item sce_sys/icon0.png "$probe/sce_sys"
    Copy-Item assets/fonts/figtree-600.ttf "$probe/assets/fonts"
    $json = (Get-Content sce_sys/param.json -Raw).Replace('99150','99151').Replace('"JuiceBox"','"JuiceBox Test"').Replace('JUICEBOX00000001','JUICEBOXTEST0001')
    [IO.File]::WriteAllText("$PSScriptRoot/$probe/sce_sys/param.json", $json)
    # Startdateien: geprueftes Signier-Werkzeug, siehe README. Fehlt es, bleiben die Ordner ohne eboot.bin.
    $tool = "third_party/ps5-native-tool"
    if (!(Test-Path "$tool/ps5-native-tool.exe")) { "Signier-Werkzeug fehlt ($tool): Ordner sind NICHT startbar"; exit 2 }
    $native = "$tool/src/tooling/native"
    & "$tool/libc-builder.exe" "$native/runtime/api-surface.txt" "$native/runtime/imports.txt" build/ps5/libc.elf | Out-Null
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
    & "$tool/ps5-native-tool.exe" self --sign --in build/ps5/libc.elf --out build/ps5/libc.prx | Out-Null
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
    $want = 'e6ff45d16adf687855cc3b33b0c8a4132b6504360b221e0a34c7e99fb3ba0036'
    if ((Get-FileHash build/ps5/libc.prx).Hash -ne $want) { throw 'libc.prx weicht von der Vorgabe des Projekts ab' }
    $stubs = 'kernel','SceLibcInternal','SceSystemService','SceUserService','ScePad','SceVideoOut','SceAudioOut',
             'SceNet','SceSsl','SceHttp','SceSysmodule','SceImeDialog' | ForEach-Object { '--stub'; "$Sdk/target/lib/lib$_.so" }
    $stubs += '--stub','build/ps5/libSceCommonDialog.so'
    foreach ($pair in @(@('app', $app), @('probe', $probe))) {
        $name, $folder = $pair
        & "$tool/ps5-native-tool.exe" link --in "$out/$name-pie.elf" --out "build/ps5/$name.elf" @stubs --file-name eboot.elf | Out-Null
        if ($LASTEXITCODE) { exit $LASTEXITCODE }
        & "$tool/ps5-native-tool.exe" self --sign --in "build/ps5/$name.elf" --out "build/ps5/$name.bin" --magic 0x1D3D154F | Out-Null
        if ($LASTEXITCODE) { exit $LASTEXITCODE }
        & python tools/check_eboot.py "$out/$name-pie.elf" "build/ps5/$name.bin" $Sdk
        if ($LASTEXITCODE) { exit $LASTEXITCODE }
        $null = New-Item -ItemType Directory -Force "$folder/sce_module"
        Copy-Item build/ps5/libc.prx "$folder/sce_module/libc.prx"
        Copy-Item "build/ps5/$name.bin" "$folder/eboot.bin"      # zuletzt: nur ein gepruefter Ordner bekommt sie
    }
    "Fertig und geprueft: $app und $probe"
} finally { Pop-Location }
