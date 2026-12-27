[CmdletBinding()]
param(
    [string]$BuildDirectory = '',
    [string]$MinGWBin = '',
    [string]$Ninja = '',
    [string]$CMake = ''
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$Root = Split-Path -Parent $PSScriptRoot
$Dist = Join-Path $Root 'dist'
if (-not $BuildDirectory) { $BuildDirectory = Join-Path $Root 'build-release' }
$BuildDirectory = [IO.Path]::GetFullPath($BuildDirectory)
$WinGet = Join-Path $env:LOCALAPPDATA 'Microsoft\WinGet\Packages'

function Resolve-Tool([string]$Explicit, [string]$Name, [string]$Fallback) {
    if ($Explicit) {
        if (-not (Test-Path -LiteralPath $Explicit -PathType Leaf)) { throw "Tool not found: $Explicit" }
        return (Get-Item -LiteralPath $Explicit).FullName
    }
    $Tool = Get-Command $Name -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($Tool) { return $Tool.Source }
    $Tool = Get-Item -Path $Fallback -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($Tool) { return $Tool.FullName }
    throw "Required tool missing: $Name"
}

function Run([string]$File, [string[]]$Arguments) {
    & $File @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$File exited with $LASTEXITCODE" }
}

$CMake = Resolve-Tool $CMake 'cmake.exe' "$env:ProgramFiles\CMake\bin\cmake.exe"
$CTest = Join-Path (Split-Path -Parent $CMake) 'ctest.exe'
$Ninja = Resolve-Tool $Ninja 'ninja.exe' "$WinGet\Ninja-build.Ninja_*\ninja.exe"
if (-not $MinGWBin) {
    $Compiler = Resolve-Tool '' 'g++.exe' "$WinGet\BrechtSanders.WinLibs.POSIX.UCRT_*\mingw64\bin\g++.exe"
    $MinGWBin = Split-Path -Parent $Compiler
}
$Cxx = Join-Path $MinGWBin 'g++.exe'
$CC = Join-Path $MinGWBin 'gcc.exe'
$Objdump = Join-Path $MinGWBin 'objdump.exe'
$env:PATH = "$MinGWBin;$env:PATH"
$Mod = Join-Path $Root 'mod\hoi4_event_prank'
if (-not (Test-Path -LiteralPath (Join-Path $Mod 'descriptor.mod'))) { throw 'Track 1 Workshop mod is missing' }
if (-not (Test-Path -LiteralPath (Join-Path $Root 'bridge\src\hoi4_hooks.cpp'))) { throw 'Track 2 bridge sources are not ready' }

Run $CMake @('-S', $Root, '-B', $BuildDirectory, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
    '-DBUILD_TESTING=ON', "-DCMAKE_C_COMPILER=$CC", "-DCMAKE_CXX_COMPILER=$Cxx",
    "-DCMAKE_ASM_COMPILER=$CC", "-DCMAKE_MAKE_PROGRAM=$Ninja")
Run $CMake @('--build', $BuildDirectory, '--config', 'Release', '--parallel', '4')
Run $CTest @('--test-dir', $BuildDirectory, '--build-config', 'Release', '--output-on-failure', '--no-tests=error')

$Controller = Join-Path $BuildDirectory 'controller\HOI4EventPrank.exe'
$Bridge = Join-Path $BuildDirectory 'bridge\version.dll'
foreach ($Binary in @($Controller, $Bridge)) {
    if (-not (Test-Path -LiteralPath $Binary -PathType Leaf)) { throw "Missing built artifact: $Binary" }
    $Imports = & $Objdump -p $Binary
    if ($LASTEXITCODE -ne 0) { throw "Could not read imports: $Binary" }
    if ($Imports -match 'DLL Name:\s+(libgcc_s|libstdc\+\+|libwinpthread)') {
        throw "Unexpected MinGW runtime dependency: $Binary"
    }
}
$NotPure = Get-ChildItem -LiteralPath $Mod -File -Recurse -Force |
    Where-Object { $_.Extension -in @('.dll','.exe','.bat','.cmd','.ps1','.com','.msi') }
if ($NotPure) { throw "Workshop folder contains executable content: $($NotPure.FullName)" }

$null = New-Item -ItemType Directory -Force -Path $Dist
$Stage = Join-Path $Dist ('.stage-' + [guid]::NewGuid().ToString('N'))
$Files = Join-Path $Stage 'release'
$Workshop = Join-Path $Stage 'workshop_mod'
$ZipName = 'HOI4-Event-Customize-v1.0.0-win64.zip'
$ReadmeName = 'USER_GUIDE.txt'
$StagedZip = Join-Path $Stage $ZipName
try {
    $null = New-Item -ItemType Directory -Path $Files, $Workshop, (Join-Path $Files 'mod'), (Join-Path $Files 'licenses')
    Copy-Item -LiteralPath $Controller, $Bridge, (Join-Path $Root 'LICENSE') -Destination $Files
    Copy-Item -LiteralPath $Mod -Destination (Join-Path $Files 'mod') -Recurse
    Copy-Item -LiteralPath $Mod -Destination $Workshop -Recurse
    Copy-Item -LiteralPath (Join-Path $Root 'presets') -Destination $Files -Recurse
    Copy-Item -LiteralPath (Join-Path $Root 'docs\USER_GUIDE.md') -Destination (Join-Path $Files $ReadmeName)
    Copy-Item -LiteralPath (Join-Path $Root 'webui\qrcode.LICENSE') -Destination (Join-Path $Files 'licenses\qrcode.txt')
    Copy-Item -LiteralPath (Join-Path $Root 'third_party\minhook\LICENSE.txt') -Destination (Join-Path $Files 'licenses\MinHook.txt')
    $MitTemplate = @"
MIT License

{COPYRIGHT}

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
"@
    foreach ($Notice in @(
        @('cpp-httplib', 'Copyright (c) 2025 Yuji Hirose. All rights reserved.'),
        @('nlohmann-json', 'Copyright (c) 2013 - 2025 Niels Lohmann')
    )) {
        $MitText = $MitTemplate.Replace('{COPYRIGHT}', $Notice[1])
        [IO.File]::WriteAllText((Join-Path $Files ("licenses\" + $Notice[0] + '.txt')), $MitText)
    }
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    [IO.Compression.ZipFile]::CreateFromDirectory($Files, $StagedZip, [IO.Compression.CompressionLevel]::Optimal, $false, [Text.Encoding]::UTF8)
    $Zip = [IO.Compression.ZipFile]::OpenRead($StagedZip)
    try {
        $Names = $Zip.Entries | ForEach-Object { $_.FullName.Replace('\', '/') }
        foreach ($Required in @('HOI4EventPrank.exe', 'version.dll', 'mod/hoi4_event_prank/descriptor.mod', 'presets/demo_pranks.json', $ReadmeName)) {
            if ($Names -notcontains $Required) { throw "Incomplete release archive: $Required" }
        }
    } finally { $Zip.Dispose() }
    $WorkshopTarget = Join-Path $Dist 'workshop_mod'
    if (Test-Path -LiteralPath $WorkshopTarget) {
        $Prev = Join-Path $Dist ('.previous-workshop-' + [guid]::NewGuid().ToString('N'))
        if ([IO.Path]::GetDirectoryName((Resolve-Path -LiteralPath $WorkshopTarget).Path) -ne (Resolve-Path -LiteralPath $Dist).Path) {
            throw 'Unexpected workshop output path'
        }
        Move-Item -LiteralPath $WorkshopTarget -Destination $Prev
        Write-Host "Previous workshop folder retained: $Prev"
    }
    Move-Item -LiteralPath $Workshop -Destination $WorkshopTarget
    Copy-Item -LiteralPath $StagedZip -Destination (Join-Path $Dist $ZipName) -Force
    Write-Host "Release: $(Join-Path $Dist $ZipName)"
    Write-Host "Workshop: $(Join-Path $WorkshopTarget 'hoi4_event_prank')"
} finally {
    if (Test-Path -LiteralPath $Stage) {
        $Resolved = (Resolve-Path -LiteralPath $Stage).Path
        if ([IO.Path]::GetDirectoryName($Resolved) -eq (Resolve-Path -LiteralPath $Dist).Path -and
            [IO.Path]::GetFileName($Resolved) -match '^\.stage-[0-9a-f]{32}$') {
            Remove-Item -LiteralPath $Resolved -Recurse -Force
        }
    }
}
