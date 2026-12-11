<#
.SYNOPSIS
  Builds Link+ with the tools in .tools\ (fetched by dev\fetch.ps1) and runs
  its tests. Output: build\bin\Link+.dll (the plugin), linkplus_tests.exe,
  linkprobe.exe. Nothing outside this folder is used or changed.
#>
param([switch]$Clean)
$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot
$Tools = Join-Path $Root '.tools'

$llvm  = Get-ChildItem $Tools -Directory -Filter 'llvm-mingw-*' -ErrorAction SilentlyContinue | Select-Object -First 1
$cmake = Get-ChildItem $Tools -Directory -Filter 'cmake-*' -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $llvm -or -not $cmake) { throw 'Build tools missing: run dev\fetch.ps1 first.' }
$env:PATH = "$($llvm.FullName)\bin;$($cmake.FullName)\bin;$Tools\ninja;$env:PATH"

$build = Join-Path $Root 'build'
if ($Clean -and (Test-Path $build)) { Remove-Item $build -Recurse -Force }

cmake -S $Root -B $build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=clang++ | Out-Null
if ($LASTEXITCODE) { throw 'cmake configure failed' }
cmake --build $build
if ($LASTEXITCODE) { throw 'build failed' }

& (Join-Path $build 'bin\linkplus_tests.exe')
if ($LASTEXITCODE) { throw 'tests failed' }
"built: $build\bin\Link+.dll"
