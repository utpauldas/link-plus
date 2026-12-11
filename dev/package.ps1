<#
.SYNOPSIS
  Makes the files for a release of Link+, in dist\ (nothing is uploaded):
    Link+.dll                     the plugin, for VirtualDJ's add-on upload
    Link+-<version>-source.zip    the full source (GPLv3): Link+'s files as in
                                  git, plus the Ableton Link code it was built
                                  with; the VirtualDJ 8 SDK headers are not
                                  inside (they are Atomix's): dev\fetch.ps1
                                  takes them from virtualdj.com
  Builds clean and runs the tests first. With -CheckSource the source zip is
  unpacked into build\source-check and built there on its own, with its own
  scripts, to show that it builds and passes without anything else.
#>
param([switch]$CheckSource, [switch]$AllowChanges)
$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot

# The source zip is made from the files as they are; it must be a commit's.
$changed = git -C $Root status --porcelain -- . 2>$null
if ($changed -and -not $AllowChanges) {
    throw "Link+ has changes that are not committed (the source zip must match a commit):`n$($changed -join "`n")"
}

& (Join-Path $PSScriptRoot 'build.ps1') -Clean
if ($LASTEXITCODE) { throw 'build failed' }

$version = (Select-String -Path (Join-Path $Root 'src\plugin_info.h') -Pattern 'kVersion = "([^"]+)"').Matches[0].Groups[1].Value
$dist = Join-Path $Root 'dist'
if (Test-Path $dist) { Remove-Item $dist -Recurse -Force }
New-Item -ItemType Directory -Force $dist | Out-Null
$dll = Join-Path $dist 'Link+.dll'
Copy-Item -LiteralPath (Join-Path $Root 'build\bin\Link+.dll') $dll

# --- the source zip -----------------------------------------------------------
$top = "Link+-$version-source"
$zipPath = Join-Path $dist "$top.zip"
$files = [System.Collections.Generic.List[object]]::new()
# Link+'s files as in git, without release\ (the notes for the upload), as on GitHub.
foreach ($f in (git -C $Root ls-files -- . ':!release')) {
    $files.Add(@{ From = Join-Path $Root $f; As = $f })
}
$link = Join-Path $Root 'third_party\downloads\link'
$linkCommit = (git -C $link rev-parse HEAD).Trim()
$linkParts = 'include', 'modules\asio-standalone\include'
$linkFiles = 'LICENSE.md', 'GNU-GPL-v2.0.md', 'README.md', 'modules\asio-standalone\LICENSE_1_0.txt', 'modules\asio-standalone\COPYING'
foreach ($p in $linkParts) {
    Get-ChildItem -LiteralPath (Join-Path $link $p) -Recurse -File | ForEach-Object {
        $files.Add(@{ From = $_.FullName; As = 'third_party/downloads/link/' + $_.FullName.Substring($link.Length + 1) })
    }
}
foreach ($f in $linkFiles) { $files.Add(@{ From = Join-Path $link $f; As = "third_party/downloads/link/$f" }) }

Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$zip = [System.IO.Compression.ZipFile]::Open($zipPath, 'Create')
try {
    foreach ($f in $files) {
        $name = "$top/" + ($f.As -replace '\\', '/')
        [void][System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $f.From, $name, 'Optimal')
    }
    $note = $zip.CreateEntry("$top/third_party/downloads/link/LINK-COMMIT.txt")
    $w = New-Object System.IO.StreamWriter($note.Open())
    $w.Write("Ableton Link, https://github.com/Ableton/link, commit $linkCommit`r`n(only the parts Link+ is built from: include, modules/asio-standalone/include, and the licences)`r`n")
    $w.Close()
}
finally { $zip.Dispose() }

foreach ($f in $dll, $zipPath) {
    $i = Get-Item -LiteralPath $f
    '{0}  {1:N0} bytes  SHA-256 {2}' -f $i.Name, $i.Length, (Get-FileHash -LiteralPath $f -Algorithm SHA256).Hash.ToLowerInvariant()
}

# --- the source zip builds on its own ---------------------------------------------
if ($CheckSource) {
    $check = Join-Path $Root 'build\source-check'
    if (Test-Path $check) { Remove-Item $check -Recurse -Force }
    Expand-Archive -LiteralPath $zipPath -DestinationPath $check
    $src = Join-Path $check $top
    # The tool downloads this PC already has (fetch.ps1 still checks their SHA-256).
    $own = Join-Path $Root 'third_party\downloads'
    $dl = Join-Path $src 'third_party\downloads'
    New-Item -ItemType Directory -Force $dl | Out-Null
    foreach ($z in 'llvm-mingw.zip', 'cmake.zip', 'ninja.zip', 'vdjsdk.zip') {
        if (Test-Path -LiteralPath (Join-Path $own $z)) { Copy-Item -LiteralPath (Join-Path $own $z) $dl }
    }
    & (Join-Path $src 'dev\fetch.ps1') | Out-Host
    & (Join-Path $src 'dev\build.ps1') | Out-Host
    if ($LASTEXITCODE) { throw 'the source zip did not build' }
    'the source zip builds and passes its tests on its own'
    Remove-Item $check -Recurse -Force
}
