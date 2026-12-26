param([string]$JoRoot = 'C:\joengine')
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$projectRoot = $PSScriptRoot
$sdkRoot = (Resolve-Path -LiteralPath $JoRoot).Path
$engineSource = Join-Path $sdkRoot 'jo_engine'
$engineCopy = Join-Path $projectRoot '.build\jo_engine'
$utilities = Join-Path $sdkRoot 'Compiler\WINDOWS\Other Utilities'
$compilerBin = Join-Path $sdkRoot 'Compiler\WINDOWS\bin'
$makeExe = Join-Path $utilities 'make.exe'
foreach ($required in @($engineSource, $makeExe, (Join-Path $compilerBin 'sh-elf-gcc.exe'))) {
    if (-not (Test-Path -LiteralPath $required)) { throw "Missing Jo Engine component: $required" }
}
if ($sdkRoot -match '\s') { throw 'This Jo Engine makefile requires an SDK path without spaces.' }

# The upstream makefile writes objects and jo_options.txt beside engine sources.
# Mirror only source inputs into the project; keep both the SDK and its builds intact.
New-Item -ItemType Directory -Path $engineCopy -Force | Out-Null
foreach ($source in Get-ChildItem -LiteralPath $engineSource -Recurse -File) {
    if ($source.Extension -in @('.o', '.d') -or $source.Name -eq 'jo_options.txt') { continue }
    $relative = $source.FullName.Substring($engineSource.Length).TrimStart('\')
    $destination = Join-Path $engineCopy $relative
    New-Item -ItemType Directory -Path (Split-Path -Parent $destination) -Force | Out-Null
    Copy-Item -LiteralPath $source.FullName -Destination $destination -Force
}

$previousPath = $env:PATH
Push-Location -LiteralPath $projectRoot
try {
    $env:PATH = "$utilities;$compilerBin;$previousPath"
    # Rebuild source/header dependencies (the SDK makefile has no header dependency files).
    & $makeExe -B -j2 all "JO_ROOT=$($sdkRoot.Replace('\', '/'))"
    if ($LASTEXITCODE -ne 0) { throw "Jo Engine build failed (exit $LASTEXITCODE)." }
    Write-Host "Built: $projectRoot\game.cue and game.bin (also game.iso)"
}
finally {
    $env:PATH = $previousPath
    Pop-Location
}
