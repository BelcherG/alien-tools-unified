# Builds AlienTools Unified and its installer: x64\installer\AlienToolsUnified-Setup-<version>.exe
# Needs Visual Studio 2026 and Inno Setup 6 (winget install JRSoftware.InnoSetup).
param([string]$ToolsVersion = '14.52.37025')
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path "$PSScriptRoot\..\..").Path

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$msbuild = & $vswhere -latest -requires Microsoft.Component.MSBuild -find 'MSBuild\**\Bin\MSBuild.exe' | Select-Object -First 1
$iscc = "$env:LOCALAPPDATA\Programs", ${env:ProgramFiles(x86)}, $env:ProgramFiles |
    ForEach-Object { "$_\Inno Setup 6\ISCC.exe" } | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $msbuild) { throw 'MSBuild was not found.' }
if (-not $iscc) { throw 'Inno Setup 6 was not found.' }

# Its own folder, because a running copy in x64\Release cannot be replaced.
$out = "$repo\x64\installer"
& $msbuild "$repo\alien-unified\alien-unified.vcxproj" -nologo -m -v:minimal -p:Configuration=Release -p:Platform=x64 `
    "-p:SolutionDir=$repo\\" "-p:VCToolsVersion=$ToolsVersion" "-p:OutDir=$out\bin\\" "-p:IntDir=$out\obj\\"
if ($LASTEXITCODE) { throw "The build failed ($LASTEXITCODE)." }
& $iscc /Qp "/DSourceExe=$out\bin\alien-unified.exe" "/O$out" "$PSScriptRoot\alien-unified.iss"
if ($LASTEXITCODE) { throw "The installer could not be built ($LASTEXITCODE)." }
Get-ChildItem "$out\*Setup*.exe" | ForEach-Object { "$($_.FullName)  $([math]::Round($_.Length / 1MB, 2)) MB  SHA-256 $((Get-FileHash $_).Hash)" }
