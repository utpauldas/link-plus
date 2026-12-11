<#
.SYNOPSIS
  Downloads what Link+ needs to build, into this folder only (no admin, no
  install):
    .tools\                  compiler (llvm-mingw), CMake, Ninja
    third_party\downloads\   Ableton Link (with its asio module) and the
                             VirtualDJ 8 plugin SDK headers
  Every download is checked against its SHA-256, and Ableton Link is taken at
  the commit Link+ was built and tested with. A folder that is already there
  (the source zip carries Ableton Link) is used as it is.
  Deleting the folder removes all of it.
#>
$ErrorActionPreference = 'Stop'
$Root  = Split-Path -Parent $PSScriptRoot
$Dl    = Join-Path $Root 'third_party\downloads'
$Tools = Join-Path $Root '.tools'
New-Item -ItemType Directory -Force $Dl, $Tools | Out-Null

$items = @(
    @{ File = 'llvm-mingw.zip'; To = $Tools; Done = "$Tools\llvm-mingw-20261202-ucrt-x86_64"
       Url = 'https://github.com/mstorsjo/llvm-mingw/releases/download/20261202/llvm-mingw-20261202-ucrt-x86_64.zip'
       Sha = '89853ceeae5863c9e69b13576d0da910b586aff5b250a3a4c2951cd71b497158' },
    @{ File = 'cmake.zip'; To = $Tools; Done = "$Tools\cmake-4.5.1-windows-x86_64"
       Url = 'https://github.com/Kitware/CMake/releases/download/v4.5.1/cmake-4.5.1-windows-x86_64.zip'
       Sha = 'bfe6eadb245dc8213e0d3feea316b520cb2aae92f5667ffd76059ba6b05c430c' },
    @{ File = 'ninja.zip'; To = "$Tools\ninja"; Done = "$Tools\ninja\ninja.exe"
       Url = 'https://github.com/ninja-build/ninja/releases/download/v1.13.2/ninja-win.zip'
       Sha = '07fc8261b42b20e71d1720b39068c2e14ffcee6396b76fb7a795fb460b78dc65' },
    # The VirtualDJ 8 plugin SDK (headers by Atomix Productions): never kept in git
    # or in the source zip, always taken from virtualdj.com/developers.
    @{ File = 'vdjsdk.zip'; To = "$Dl\vdjsdk"; Done = "$Dl\vdjsdk\vdjDsp8.h"
       Url = 'https://www.virtualdj.com/developers/VirtualDJ8_SDK_20211003.zip'
       Sha = '77c23717509838f518d3176b088b97e8242ce357c2d78ce851d70386ae9f341e' }
)
foreach ($i in $items) {
    if (Test-Path -LiteralPath $i.Done) { continue }
    $zip = Join-Path $Dl $i.File
    if (-not (Test-Path -LiteralPath $zip)) {
        "downloading $($i.File)"
        curl.exe -sSL --fail -o $zip $i.Url
        if ($LASTEXITCODE) { throw "download failed: $($i.Url)" }
    }
    $sha = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash.ToLowerInvariant()
    if ($sha -ne $i.Sha) {
        Remove-Item -LiteralPath $zip -Force
        throw "$($i.File) is not the file Link+ was built with (SHA-256 $sha); deleted, nothing unpacked."
    }
    Expand-Archive $zip $i.To -Force
}

# Ableton Link (GPLv2 or later), at the commit Link+ was built and tested with,
# with its asio module.
$LinkCommit = 'a8486ac313ad7c49942e4273eb6851f3e6b797d3'
$link = Join-Path $Dl 'link'
if (-not (Test-Path -LiteralPath (Join-Path $link 'include\ableton\Link.hpp'))) {
    if (Test-Path -LiteralPath $link) { Remove-Item -LiteralPath $link -Recurse -Force }
    "cloning Ableton Link $($LinkCommit.Substring(0, 7))"
    git init -q $link
    if ($LASTEXITCODE) { throw 'git init failed' }
    git -C $link remote add origin https://github.com/Ableton/link.git
    git -C $link fetch -q --depth 1 origin $LinkCommit
    if ($LASTEXITCODE) { throw 'fetching Ableton Link failed' }
    git -C $link -c advice.detachedHead=false checkout -q FETCH_HEAD
    git -C $link submodule update -q --init --depth 1 modules/asio-standalone
    if ($LASTEXITCODE) { throw 'fetching the asio module of Ableton Link failed' }
}
'done'
