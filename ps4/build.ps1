$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
if (!$env:OO_PS4_TOOLCHAIN) { $env:OO_PS4_TOOLCHAIN = 'C:/OpenOrbis/PS4Toolchain' }
$make = (Get-Command make.exe -ErrorAction SilentlyContinue).Source
if (!$make) { $make = 'C:/msys64/usr/bin/make.exe' }
$env:PATH = 'C:/Program Files/LLVM/bin;C:/msys64/usr/bin;' + $env:PATH
Push-Location $root
try {
    & python "$root/tools/server_secret.py"
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
    & powershell -NoProfile -ExecutionPolicy Bypass -File "$root/ps4/build_companion.ps1"
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
    & $make -j4 all
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
    $pkg = 'IV0000-KZMU00001_00-KAZUMUSIC0000000.pkg'
    $tool = Join-Path $env:OO_PS4_TOOLCHAIN 'bin/windows/PkgTool.Core.exe'
    $report = & $tool pkg_validate $pkg
    if ($LASTEXITCODE -or ($report -match '^\[(?!OK\])') -or @($report -match '^\[OK\]').Count -lt 28) {
        throw "Package validation failed: $report"
    }
    $report
    & "$PSScriptRoot/verify.ps1" $pkg
    $hash = (Get-FileHash -LiteralPath $pkg).Hash
    $version = (Select-String -Path Makefile -Pattern '^VERSION\s*:=\s*([0-9.A-Za-z]+)').Matches[0].Groups[1].Value
    $null = New-Item -ItemType Directory -Force dist
    foreach ($name in @("JuiceBox-$version.pkg", 'JuiceBox.pkg')) {
        $dest = Join-Path (Join-Path $root 'dist') $name
        $temp = "$dest.$([guid]::NewGuid()).part"
        Copy-Item -LiteralPath $pkg -Destination $temp
        & "$PSScriptRoot/verify.ps1" $temp $hash
        if (Test-Path -LiteralPath $dest) {
            [IO.File]::Replace($temp, $dest, "$temp.bak")
            Remove-Item -LiteralPath "$temp.bak"
        } else { [IO.File]::Move($temp, $dest) }
        "$hash  $name" | Set-Content -Encoding ASCII -LiteralPath "$dest.sha256"
        Get-Item -LiteralPath $dest | Select-Object FullName,Length
    }
} finally {
    Pop-Location
}
