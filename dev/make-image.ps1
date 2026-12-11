<#
.SYNOPSIS
  Draws the 16:9 picture for VirtualDJ's add-on listing (1280 x 720):
  release\link-plus-16x9.png. Harmony+'s Slate - Pink colours.
#>
$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot
Add-Type -AssemblyName System.Drawing

$W = 1280; $H = 720
$bmp = New-Object System.Drawing.Bitmap $W, $H
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.SmoothingMode = 'AntiAlias'
$g.TextRenderingHint = 'AntiAliasGridFit'
$g.InterpolationMode = 'HighQualityBicubic'

function Col([string]$hex) { [System.Drawing.ColorTranslator]::FromHtml($hex) }
$bg = Col '#232323'; $well = Col '#16161c'; $accent = Col '#f8b6d3'; $lit = Col '#48e4f6'
$big = Col '#bad8e4'; $label = Col '#c4ccd4'; $hint = Col '#a4a8b4'; $muted = Col '#3a3a42'

$g.Clear($bg)

# Two linked rings in a black well, like the knobs of Harmony+: two clocks in step.
$cx = 290; $cy = 360; $r = 140
$wellBrush = New-Object System.Drawing.SolidBrush $well
$g.FillEllipse($wellBrush, $cx - $r - 40, $cy - $r - 40, 2 * ($r + 40), 2 * ($r + 40))
$ringPen = New-Object System.Drawing.Pen $lit, 18
$ringPen.StartCap = 'Round'; $ringPen.EndCap = 'Round'
$g.DrawArc($ringPen, $cx - $r, $cy - $r, 2 * $r, 2 * $r, 135, 270)
$r2 = 86
$pinkPen = New-Object System.Drawing.Pen $accent, 18
$pinkPen.StartCap = 'Round'; $pinkPen.EndCap = 'Round'
$g.DrawArc($pinkPen, $cx - $r2, $cy - $r2, 2 * $r2, 2 * $r2, 135, 270)
# The beat: four dots on top, the first one lit.
for ($i = 0; $i -lt 4; $i++) {
    $b = New-Object System.Drawing.SolidBrush ($(if ($i -eq 0) { $accent } else { $muted }))
    $g.FillEllipse($b, $cx - 54 + $i * 36 - 9, $cy - 9, 18, 18)
}

# The words.
$x = 545
$dot = [string][char]0x00B7  # this file is read as ANSI: no non-ASCII letters in it
$fTitle = New-Object System.Drawing.Font 'Segoe UI Semibold', 132, ([System.Drawing.FontStyle]::Regular), ([System.Drawing.GraphicsUnit]::Pixel)
$fSub = New-Object System.Drawing.Font 'Segoe UI Semibold', 40, ([System.Drawing.FontStyle]::Regular), ([System.Drawing.GraphicsUnit]::Pixel)
$fText = New-Object System.Drawing.Font 'Segoe UI', 30, ([System.Drawing.FontStyle]::Regular), ([System.Drawing.GraphicsUnit]::Pixel)
$fSmall = New-Object System.Drawing.Font 'Segoe UI', 22, ([System.Drawing.FontStyle]::Regular), ([System.Drawing.GraphicsUnit]::Pixel)

$fmt = [System.Drawing.StringFormat]::GenericTypographic
$g.DrawString('Link', $fTitle, (New-Object System.Drawing.SolidBrush $big), $x, 170, $fmt)
$wLink = $g.MeasureString('Link', $fTitle, 1000, $fmt).Width
$g.DrawString('+', $fTitle, (New-Object System.Drawing.SolidBrush $accent), ($x + $wLink + 6), 170, $fmt)
$g.DrawString('for use with Ableton Link', $fSub, (New-Object System.Drawing.SolidBrush $label), $x + 4, 340, $fmt)
$g.DrawString("A VirtualDJ sound effect that keeps the deck`non the session's tempo and beat.", $fText, (New-Object System.Drawing.SolidBrush $hint), $x + 4, 420, $fmt)
$g.DrawString("Free  $dot  GPLv3  $dot  Windows 64-bit`nNot made or endorsed by Ableton.", $fSmall, (New-Object System.Drawing.SolidBrush $hint), $x + 4, 560, $fmt)

$out = Join-Path $Root 'release\link-plus-16x9.png'
New-Item -ItemType Directory -Force (Split-Path $out) | Out-Null
$bmp.Save($out, [System.Drawing.Imaging.ImageFormat]::Png)
$g.Dispose(); $bmp.Dispose()
"image: $out"
