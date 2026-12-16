$ErrorActionPreference = 'Stop'
foreach ($view in 'default','hero','rail','charts','library','fallback') {
    & magick -size 1920x1080 -depth 8 "bgra:build/preview/home_$view.bgra" -alpha off "dist/home_$view.png"
    if ($LASTEXITCODE) { throw "Home screenshot failed ($view)" }
}
$frames = 0..23 | ForEach-Object { 'bgra:build/preview/home_motion_{0:D2}.bgra' -f $_ }
& magick -size 1920x1080 -depth 8 -delay 3 @frames -crop '1552x332+350+192' +repage -alpha off -loop 0 -layers Optimize dist/home_anim.gif
if ($LASTEXITCODE) { throw 'Hero animation failed' }
