$ErrorActionPreference = 'Stop'
foreach ($view in 'default','paused','long','empty','loading') {
    & magick -size 1920x1080 -depth 8 "bgra:build/preview/np_$view.bgra" -alpha off "dist/np_$view.png"
    if ($LASTEXITCODE) { throw "Now Playing screenshot failed ($view)" }
}
# Preserve the reference layout, redact its real lyrics before composing the comparison.
& magick refs/np_overlay_reference.png '(' +clone -crop 565x716+946+102 +repage -scale '24x90!' -scale '565x716!' ')' -geometry +946+102 -composite +repage -background black -gravity North -extent 1920x1080 dist/np_default.png +append dist/nowplaying_vs_reference.png
if ($LASTEXITCODE) { throw 'Now Playing comparison failed' }
$frames = foreach ($i in 0..23) {
    '-delay'
    if ($i % 4 -eq 3) { '2' } else { '1' }
    'bgra:build/preview/np_open_{0:D2}.bgra' -f $i
}
& magick -size 1920x1080 -depth 8 @frames -alpha off -resize '960x540!' -loop 0 dist/np_open.gif
if ($LASTEXITCODE) { throw 'Now Playing animation failed' }
foreach ($view in 'home_default','np_library','np_999') {
    $file = "$view.bgra"
    if (Test-Path -LiteralPath "build/preview/np_before/$file") {
        $same = (Get-FileHash "build/preview/np_before/$file").Hash -eq (Get-FileHash "build/preview/$file").Hash
        Write-Host "[np] $view byte-identical=$same"
    }
}
