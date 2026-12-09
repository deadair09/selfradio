param(
    [ValidateSet('install', 'uninstall')]
    [string]$Action = 'install',
    [string]$Larp
)

$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
$patchDir = Join-Path $repo 'patch'

function Say([string]$text) { Write-Host $text }
function Stop-With([string]$text) {
    Write-Host ''
    Write-Host $text -ForegroundColor Red
    exit 1
}

function Test-Larp([string]$path) {
    $path -and (Test-Path -LiteralPath (Join-Path $path 'bin\larp.exe')) -and (Test-Path -LiteralPath (Join-Path $path 'game-dir.txt'))
}

function Find-Larp {
    if (Test-Larp $Larp) { return (Resolve-Path -LiteralPath $Larp).Path }
    $guesses = @(
        (Split-Path -Parent $repo),
        (Split-Path -Parent (Split-Path -Parent $repo)),
        'C:\victory-data\larpcity\Larp'
    )
    foreach ($g in $guesses) {
        if (Test-Larp $g) { return (Resolve-Path -LiteralPath $g).Path }
    }
    while ($true) {
        $typed = (Read-Host 'Where is your Larp folder? (the one with bin\larp.exe and game-dir.txt in it)').Trim('" ')
        if (Test-Larp $typed) { return (Resolve-Path -LiteralPath $typed).Path }
        Say "That folder doesn't have bin\larp.exe and game-dir.txt in it. Try again."
    }
}

function Get-FileSha([string]$path) {
    (Get-FileHash -Algorithm SHA256 -LiteralPath $path).Hash.ToLower()
}

function Read-Region([string]$path, [long]$offset, [int]$length) {
    $fs = [IO.File]::Open($path, 'Open', 'Read', 'ReadWrite')
    try {
        [void]$fs.Seek($offset, 'Begin')
        $buf = New-Object byte[] $length
        $got = 0
        while ($got -lt $length) {
            $n = $fs.Read($buf, $got, $length - $got)
            if ($n -le 0) { break }
            $got += $n
        }
        if ($got -ne $length) { Stop-With "$path is shorter than expected." }
        , $buf
    } finally { $fs.Close() }
}

function Get-BytesSha([byte[]]$bytes) {
    $sha = [Security.Cryptography.SHA256]::Create()
    ([BitConverter]::ToString($sha.ComputeHash($bytes)) -replace '-', '').ToLower()
}

function Write-Region([string]$path, [long]$offset, [byte[]]$bytes) {
    $fs = [IO.File]::Open($path, 'Open', 'ReadWrite', 'None')
    try {
        [void]$fs.Seek($offset, 'Begin')
        $fs.Write($bytes, 0, $bytes.Length)
        $fs.Flush()
    } finally { $fs.Close() }
}

function Read-Blob([string]$name) {
    $in = [IO.File]::OpenRead((Join-Path $patchDir $name))
    try {
        $gz = New-Object IO.Compression.GZipStream($in, [IO.Compression.CompressionMode]::Decompress)
        $ms = New-Object IO.MemoryStream
        $gz.CopyTo($ms)
        $gz.Close()
        , $ms.ToArray()
    } finally { $in.Close() }
}

function Copy-Range($from, $to, [long]$start, [long]$count, [byte[]]$buf) {
    [void]$from.Seek($start, 'Begin')
    while ($count -gt 0) {
        $want = [int][Math]::Min([long]$buf.Length, $count)
        $n = $from.Read($buf, 0, $want)
        if ($n -le 0) { Stop-With 'A game file ended early while patching it.' }
        $to.Write($buf, 0, $n)
        $count -= $n
    }
}

if (Get-Process -Name 'larp', 'game_scarlett_master' -ErrorAction SilentlyContinue) {
    Stop-With 'Close the game first, then run this again.'
}

$larpDir = Find-Larp
$gameDir = (Get-Content -LiteralPath (Join-Path $larpDir 'game-dir.txt') -TotalCount 1).Trim()
if (-not (Test-Path -LiteralPath (Join-Path $gameDir 'audio.rpf'))) {
    Stop-With "game-dir.txt points at $gameDir, but there's no audio.rpf there."
}
$mods = Join-Path $larpDir 'mods'
$backup = Join-Path $mods 'SelfRadio\backup'
$manifest = Get-Content -Raw -LiteralPath (Join-Path $patchDir 'patch.json') | ConvertFrom-Json

Say "Larp folder: $larpDir"
Say "Game folder: $gameDir"
Say ''

if ($Action -eq 'install') {
    New-Item -ItemType Directory -Force -Path $backup | Out-Null
    foreach ($f in $manifest.files) {
        $target = Join-Path $gameDir $f.path
        if (-not (Test-Path -LiteralPath $target)) { Stop-With "Can't find $target." }
        Say "Checking $($f.path)..."

        if ($f.mode -eq 'rebuild') {
            $now = Get-FileSha $target
            if ($now -eq $f.after) { Say '  already done'; continue }
            if ($now -ne $f.before) { Stop-With "$($f.path) isn't the version this was made for (game build $($manifest.build)). Nothing was changed." }
            $lit = Read-Blob $f.blob
            $temp = "$target.selfradio-new"
            $src = [IO.File]::OpenRead($target)
            $dst = [IO.File]::Create($temp)
            try {
                $buf = New-Object byte[] (4MB)
                $at = 0
                foreach ($op in $f.ops) {
                    if ($null -ne $op.copy) {
                        Copy-Range $src $dst ([long]$op.copy[0]) ([long]$op.copy[1]) $buf
                    } else {
                        $dst.Write($lit, $at, [int]$op.lit)
                        $at += [int]$op.lit
                    }
                }
            } finally { $src.Close(); $dst.Close() }
            if ((Get-FileSha $temp) -ne $f.after) {
                Remove-Item -LiteralPath $temp -Force
                Stop-With "Building the new $($f.path) went wrong. Nothing was changed."
            }
            $keep = "$target.selfradio-backup"
            if (Test-Path -LiteralPath $keep) { Remove-Item -LiteralPath $keep -Force }
            Move-Item -LiteralPath $target -Destination $keep
            Move-Item -LiteralPath $temp -Destination $target
            Say '  done (the original is kept next to it as .selfradio-backup)'
            continue
        }

        $whole = $null -ne $f.before
        if ($whole) {
            $now = Get-FileSha $target
            if ($now -eq $f.after) { Say '  already done'; continue }
            if ($now -ne $f.before) { Stop-With "$($f.path) isn't the version this was made for (game build $($manifest.build)). Nothing was changed." }
        }
        foreach ($w in $f.writes) {
            $old = Read-Region $target ([long]$w.offset) ([int]$w.length)
            $oldSha = Get-BytesSha $old
            if (-not $whole) {
                if ($oldSha -eq $w.after) { Say '  already done'; continue }
                if ($oldSha -ne $w.before) { Stop-With "$($f.path) isn't the version this was made for (game build $($manifest.build)). Nothing was changed." }
            }
            $name = '{0}.{1}.bin' -f ($f.path -replace '[\\/]', '_'), $w.offset
            [IO.File]::WriteAllBytes((Join-Path $backup $name), $old)
            $new = Read-Blob $w.blob
            Write-Region $target ([long]$w.offset) $new
            if ((Get-BytesSha (Read-Region $target ([long]$w.offset) ([int]$w.length))) -ne (Get-BytesSha $new)) {
                Write-Region $target ([long]$w.offset) $old
                Stop-With "Writing to $($f.path) didn't stick, so it was put back."
            }
        }
        if ($whole -and (Get-FileSha $target) -ne $f.after) { Stop-With "$($f.path) didn't come out as expected. Run uninstall.cmd to put it back." }
        Say '  done'
    }

    Say 'Copying the mod into mods...'
    Copy-Item -Path (Join-Path $repo 'dist\mods\*') -Destination $mods -Recurse -Force
    New-Item -ItemType Directory -Force -Path (Join-Path $mods 'SelfRadio\music') | Out-Null
    Say ''
    Write-Host 'Self Radio is installed.' -ForegroundColor Green
    Say "Put your songs in $mods\SelfRadio\music and name them like 'Whiplash - Hank Levy.mp3'."
    exit 0
}

foreach ($f in $manifest.files) {
    $target = Join-Path $gameDir $f.path
    Say "Restoring $($f.path)..."
    if ($f.mode -eq 'rebuild') {
        $keep = "$target.selfradio-backup"
        if (Test-Path -LiteralPath $keep) {
            if (Test-Path -LiteralPath $target) { Remove-Item -LiteralPath $target -Force }
            Move-Item -LiteralPath $keep -Destination $target
            Say '  done'
        } else { Say '  nothing to restore' }
        continue
    }
    foreach ($w in $f.writes) {
        $name = '{0}.{1}.bin' -f ($f.path -replace '[\\/]', '_'), $w.offset
        $saved = Join-Path $backup $name
        if (Test-Path -LiteralPath $saved) {
            Write-Region $target ([long]$w.offset) ([IO.File]::ReadAllBytes($saved))
            Say '  done'
        } else { Say '  nothing to restore' }
    }
}
$asi = Join-Path $mods 'SelfRadio.asi'
if (Test-Path -LiteralPath $asi) { Remove-Item -LiteralPath $asi -Force }
Say ''
Write-Host 'Self Radio is removed and the game files are back to normal.' -ForegroundColor Green
Say "Your songs and settings are still in $mods\SelfRadio if you want them."
