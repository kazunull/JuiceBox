param([string]$Mp3Sample, [string]$RadioSample, [string]$OnlineFixture, [switch]$LegacyWorker)
$ErrorActionPreference = 'Stop'
if ($Mp3Sample) { $Mp3Sample = (Resolve-Path -LiteralPath $Mp3Sample).Path }
if ($RadioSample) { $RadioSample = (Resolve-Path -LiteralPath $RadioSample).Path }
if ($OnlineFixture) { $OnlineFixture = (Resolve-Path -LiteralPath $OnlineFixture).Path }
$root = Split-Path $PSScriptRoot
$run = Join-Path ([IO.Path]::GetTempPath()) ("kazumusic-test-" + [guid]::NewGuid())
$null = New-Item -ItemType Directory -Path "$run/orbis" -Force
Set-Content "$run/pthread.h" @'
#pragma once
#include <windows.h>
typedef HANDLE pthread_t;
typedef SRWLOCK pthread_mutex_t;
typedef CONDITION_VARIABLE pthread_cond_t;
#define pthread_mutex_init(m,a) InitializeSRWLock(m)
#define PTHREAD_MUTEX_INITIALIZER SRWLOCK_INIT
#define pthread_mutex_lock(m) AcquireSRWLockExclusive(m)
#define pthread_mutex_unlock(m) ReleaseSRWLockExclusive(m)
#define pthread_mutex_destroy(m) ((void)0)
#define pthread_cond_init(c,a) InitializeConditionVariable(c)
#define pthread_cond_broadcast(c) WakeAllConditionVariable(c)
#define pthread_cond_wait(c,m) SleepConditionVariableSRW(c,m,INFINITE,0)
#define pthread_cond_destroy(c) ((void)0)
int pthread_join(pthread_t, void **);
typedef size_t pthread_attr_t;
#define pthread_attr_init(a) (*(a)=0)
#define pthread_attr_setstacksize(a,n) (*(a)=(n))
#define pthread_attr_destroy(a) ((void)0)
#define pthread_detach(t) CloseHandle(t)
int pthread_create(pthread_t *, const pthread_attr_t *, void *(*)(void *), void *);
'@
Set-Content "$run/strings.h" '#pragma once'
$buttons = @('UP','DOWN','LEFT','RIGHT','CROSS','CIRCLE','SQUARE','TRIANGLE','L2','R2')
$definitions = for ($i = 0; $i -lt $buttons.Count; $i++) {
    "#define ORBIS_PAD_BUTTON_$($buttons[$i]) (1u << $i)"
}
Set-Content "$run/orbis/Pad.h" $definitions
Set-Content "$run/orbis/AudioOut.h" @'
#pragma once
#include <stdint.h>
enum OrbisAudioOutPort { ORBIS_AUDIO_OUT_PORT_TYPE_MAIN };
#define ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_STEREO 1
int sceAudioOutInit(void);
int sceAudioOutOpen(int, int, int, int, int, int);
int sceAudioOutClose(int);
typedef struct { uint16_t output; uint8_t channel, pad; int16_t volume; uint16_t counter; uint64_t flag, reserved[2]; } OrbisAudioOutPostState;
int sceAudioOutGetPortState(int, void *);
int sceAudioOutOutput(int, const int16_t *);
'@
Set-Content "$run/orbis/libkernel.h" @'
#pragma once
#include <stdint.h>
#include <sys/types.h>
uint64_t sceKernelGetProcessTime(void);
void sceKernelUsleep(unsigned);
uint32_t sceKernelLoadStartModule(const char *, size_t, const void *, uint32_t, void *, void *);
int sceKernelDlsym(int, const char *, void **);
int32_t sceKernelOpen(const char *, int32_t, unsigned);
int32_t sceKernelGetdirentries(int32_t, char *, int, int32_t *);
int32_t sceKernelClose(int32_t);
off_t sceKernelLseek(int32_t, off_t, int);
'@
Set-Content "$run/orbis/UserService.h" @'
#pragma once
#define ORBIS_USER_SERVICE_USER_ID_SYSTEM 255
void sceUserServiceGetInitialUser(int *);
'@
$compiler = (Get-Command clang -ErrorAction SilentlyContinue).Source
if (!$compiler) { $compiler = 'C:/Program Files/LLVM/bin/clang.exe' }
$worker = $null
$client = $null
Push-Location $run
try {
    $net = Get-Content "$root/src/net.c" -Raw
    $encoder = [regex]::Match($net, '(?s)void net_url_encode\(.*?\r?\n\}').Value
    if (!$encoder) { throw 'URL encoder missing' }
    Set-Content "$run/encoder.c" "#include <stddef.h>`n$encoder"
    Set-Content "$run/media-path.h" '#define KZ_MUSIC_DIR "saved"'
    & $compiler -O2 -D_CRT_SECURE_NO_WARNINGS -include "$run/media-path.h" "-I$run" "-I$root/include" "$PSScriptRoot/download_host.c" -o download-host.exe
    if ($LASTEXITCODE) { throw 'Directory scan host build failed' }
    & ./download-host.exe
    if ($LASTEXITCODE) { throw 'PS4 directory scan regression' }
    Write-Output 'PASS: PS4 directory records scanned with nested folders, unknown types, empty and malformed records'
    & $compiler -O2 -D_CRT_SECURE_NO_WARNINGS -include "$run/media-path.h" "-I$run" "-I$root/include" "$PSScriptRoot/playback_host.c" "$root/src/player.c" "$root/src/music_api.c" "$root/src/json_scan.c" "$run/encoder.c" -o playback.exe
    if ($LASTEXITCODE) { throw 'Host build failed' }
    & $compiler -O2 -D_CRT_SECURE_NO_WARNINGS "-I$run" "-I$root/include" "$PSScriptRoot/ui_host.c" "$root/src/vault.c" "$root/src/json_scan.c" "$run/encoder.c" -o ui-host.exe
    if ($LASTEXITCODE) { throw 'UI host build failed' }
    & ./ui-host.exe "$root/assets/images/cover-index.tsv" "$root/assets/images/cover-thumbs.bin" "$root/assets/images/vault-home.json"
    if ($LASTEXITCODE) { throw 'Artwork lookup or Discover navigation regression' }
    Write-Output 'PASS: Player, Tracker and Radio artwork resolution and Discover controller routing'
    & ./playback.exe app-log
    if ($LASTEXITCODE) { throw 'Automatic log path or fallback failed' }
    if ($LegacyWorker) {
        & ./playback.exe update
        if ($LASTEXITCODE) { throw 'Plugin migration failed' }
    }
    $null = New-Item -ItemType Directory -Path "$run/saved"
    foreach ($song in @('one','two','fallback')) {
        $frames = if ($song -eq 'two') { 480000 } else { 48000 }
        $wave = [IO.BinaryWriter]::new([IO.File]::Create("$run/saved/$song.wav"))
        try {
            $wave.Write([char[]]'RIFF'); $wave.Write([int](36 + 2 * $frames))
            $wave.Write([char[]]'WAVEfmt '); $wave.Write([int]16)
            $wave.Write([int16]1); $wave.Write([int16]1)
            $wave.Write([int]48000); $wave.Write([int]96000)
            $wave.Write([int16]2); $wave.Write([int16]16)
            $wave.Write([char[]]'data'); $wave.Write([int](2 * $frames))
            $signal = if ($song -eq 'two') { [int16]2000 } else { [int16]1000 }
            for ($i = 0; $i -lt $frames; $i++) { $wave.Write($signal) }
        } finally { $wave.Dispose() }
    }
    if ($Mp3Sample) { Copy-Item -LiteralPath $Mp3Sample -Destination "$run/saved/sample.mp3" }
    if ($OnlineFixture) {
        Copy-Item -LiteralPath "$OnlineFixture/catalog.json","$OnlineFixture/online.mp3" -Destination $run
        & ./playback.exe online
        if ($LASTEXITCODE) { throw 'Online playback regression' }
        Write-Output 'PASS: live catalog parsed and selected on-demand track decoded'
    }
    if ($RadioSample) {
        Copy-Item -LiteralPath $RadioSample -Destination "$run/radio-sample.mp3"
        & ./playback.exe jitter
        if ($LASTEXITCODE) { throw '999 FM jitter regression' }
        & ./playback.exe radio
        if ($LASTEXITCODE) { throw '999 FM playback regression' }
        Write-Output 'PASS: 999 FM decoded, stopped, reconnected and switched to local audio'
    }
    if (!$LegacyWorker) {
        & ./playback.exe media
        if ($LASTEXITCODE) { throw 'Local playback regression' }
        Write-Output 'PASS: local audio decoded, paused, sought and resumed'
        return
    }
    & ./playback.exe fallback
    if ($LASTEXITCODE) { throw 'Fallback failed' }
    Remove-Item -LiteralPath status.txt
    foreach ($case in @('output-failure', 'output-recover', 'port-fallback', 'xmb-route', 'app-module', 'module-rejected', 'late-handoff', 'report')) {
        & ./playback.exe $case
        if ($LASTEXITCODE) { throw "Playback regression: $case" }
    }
    $null = New-Item -ItemType Directory -Path "$run/worker-data"
    foreach ($failure in @('thread-failure', 'network-failure', 'audio-failure')) {
        & ./playback.exe $failure
        if ($LASTEXITCODE) { throw "Worker error was not reported ($failure)" }
        Remove-Item -LiteralPath "$run/worker-data/status.txt"
    }
    $worker = Start-Process ./playback.exe worker -WorkingDirectory $run -WindowStyle Hidden -PassThru
    $deadline = [DateTime]::UtcNow.AddSeconds(5)
    while (!(Test-Path worker-data/status.txt) -and [DateTime]::UtcNow -lt $deadline) { Start-Sleep -Milliseconds 20 }
    & ./playback.exe start
    if ($LASTEXITCODE) { throw 'Pending commands or playback failed' }
    # No UI process runs while the worker advances to the second song.
    $deadline = [DateTime]::UtcNow.AddSeconds(12)
    do {
        Start-Sleep -Milliseconds 100
        $status = [IO.File]::ReadAllText("$run/worker-data/status.txt")
    } until ($status -match '(?m)^index=1$' -or [DateTime]::UtcNow -gt $deadline)
    & ./playback.exe reopen
    if ($LASTEXITCODE) { throw 'Reconnecting after track change failed' }
    if (!$worker.WaitForExit(3000) -or $worker.ExitCode -ne 0) { throw 'Worker shutdown failed' }
    $client = Start-Process ./playback.exe late-live -WorkingDirectory $run -WindowStyle Hidden -PassThru -RedirectStandardError "$run/client-error.txt"
    $deadline = [DateTime]::UtcNow.AddSeconds(5)
    while (!(Test-Path late-ready) -and [DateTime]::UtcNow -lt $deadline) { Start-Sleep -Milliseconds 25 }
    if (!(Test-Path late-ready)) { throw 'Local audio did not start before worker launch' }
    $worker = Start-Process ./playback.exe worker -WorkingDirectory $run -WindowStyle Hidden -PassThru
    if (!$client.WaitForExit(20000) -or $client.ExitCode -ne 0) { throw (Get-Content "$run/client-error.txt" -Raw) }
    $deadline = [DateTime]::UtcNow.AddSeconds(20)
    do {
        Start-Sleep -Milliseconds 40
        $status = [IO.File]::ReadAllText("$run/worker-data/status.txt")
    } until ($status -match '(?m)^index=0$' -or [DateTime]::UtcNow -gt $deadline)
    & ./playback.exe reopen-first
    if ($LASTEXITCODE -or !$worker.WaitForExit(3000) -or $worker.ExitCode -ne 0) { throw 'Audio after live handoff failed' }
    Write-Output 'PASS: audio port fallback and recovery, reported output error, log across restarts, live handoff with pause and position, PCM and track change with UI closed, reconnect, worker loss and startup errors'
} finally {
    if ($client -and !$client.HasExited) { $client.Kill(); $client.WaitForExit() }
    if ($worker -and !$worker.HasExited) { $worker.Kill(); $worker.WaitForExit() }
    Pop-Location
}

