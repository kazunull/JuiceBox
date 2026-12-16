param([Parameter(Mandatory=$true)][string]$Path, [string]$ExpectedHash)
$ErrorActionPreference = 'Stop'
$file = Get-Item -LiteralPath $Path
$stream = $file.OpenRead()
try {
    $header = New-Object byte[] 1080
    if ($stream.Read($header,0,$header.Length) -ne $header.Length -or
        [BitConverter]::ToString($header,0,4) -ne '7F-43-4E-54') { throw 'Invalid PKG header' }
    function Read-JuiceBoxLength([int]$offset) {
        $bytes = [byte[]]$header[$offset..($offset+7)]
        if ([BitConverter]::IsLittleEndian) { [Array]::Reverse($bytes) }
        [BitConverter]::ToUInt64($bytes,0)
    }
    $size = Read-JuiceBoxLength 0x430
    $end = (Read-JuiceBoxLength 0x410) + (Read-JuiceBoxLength 0x418)
    if ($size -ne $stream.Length -or $end -ne $size -or (Read-JuiceBoxLength 0x428) -ne $size) {
        throw "PKG length mismatch: actual=$($stream.Length), header=$size, PFS end=$end"
    }
    $stream.Position = 0
    $actual = (Get-FileHash -InputStream $stream -Algorithm SHA256).Hash
    if (!$ExpectedHash -and (Test-Path -LiteralPath "$Path.sha256")) {
        $ExpectedHash = ((Get-Content -LiteralPath "$Path.sha256" -First 1) -split ' ')[0]
    }
    if ($ExpectedHash -and $ExpectedHash -ne $actual) { throw 'PKG SHA256 mismatch' }
    Write-Output "PKG bytes=$size SHA256=$actual"
} finally { $stream.Dispose() }
