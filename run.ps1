param([string]$JoRoot = $env:JO_ENGINE_ROOT, [string]$EmulatorRoot, [switch]$PrepareOnly)
$ErrorActionPreference = 'Stop'
if (-not $JoRoot) { $JoRoot = 'C:\joengine' }
$image = Join-Path $PSScriptRoot 'game.cue'
if (-not (Test-Path -LiteralPath $image)) { throw 'Run compile.bat first.' }
$modern = 'C:\apps\yabause4\build\vs2026\src\qt\Release'
if ($EmulatorRoot) { $source = (Resolve-Path -LiteralPath $EmulatorRoot).Path }
elseif (Test-Path -LiteralPath (Join-Path $modern 'yabause.exe')) { $source = $modern }
else { $source = Join-Path $JoRoot 'Emulators\yabause' }
$isModern = Test-Path -LiteralPath (Join-Path $source 'Qt5Core.dll')
$local = Join-Path $PSScriptRoot $(if ($isModern) { 'build\yabause' } else { 'build\yabause-old' })
New-Item -ItemType Directory -Force $local | Out-Null
foreach ($file in (Get-ChildItem -LiteralPath $source -File | Where-Object {
    $_.Extension -eq '.dll' -or $_.Name -in @('yabause.exe','COPYING.txt')
})) {
    $destination = Join-Path $local $file.Name
    if (-not (Test-Path -LiteralPath $destination)) {
        Copy-Item -LiteralPath $file.FullName -Destination $destination
    }
}
if ($isModern) {
    New-Item -ItemType Directory -Force (Join-Path $local 'platforms') | Out-Null
    Copy-Item -LiteralPath (Join-Path $source 'platforms\qwindows.dll') -Destination (Join-Path $local 'platforms\qwindows.dll') -Force
}
$config = Join-Path $local 'yabause.ini'
if (-not (Test-Path -LiteralPath $config)) {
    $profile = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'tools\yabause.ini') -Raw
    [IO.File]::WriteAllText($config, $profile.Replace('@DATA_DIR@', $local.Replace('\','/')))
}
if (-not $PrepareOnly) {
    # 遊ぶためのウィンドウを開く
    Start-Process -FilePath (Join-Path $local 'yabause.exe') -ArgumentList '-a','-i',('"'+$image+'"') -WorkingDirectory $PSScriptRoot
}
