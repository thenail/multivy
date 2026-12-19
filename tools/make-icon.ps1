# Draws Multivy's placeholder icon until the real one (M6): two overlapping
# windows on a rounded blue square. Writes src\Multivy\Assets\Multivy.ico
# (PNG images inside, 16 to 256 px) and the Store logos in
# packaging\store\Images, so they always match. Run again after a change.
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

$root = Split-Path $PSScriptRoot

function New-RoundedRect([float] $x, [float] $y, [float] $w, [float] $h, [float] $r) {
    $path = New-Object System.Drawing.Drawing2D.GraphicsPath
    $d = 2 * $r
    $path.AddArc($x, $y, $d, $d, 180, 90)
    $path.AddArc($x + $w - $d, $y, $d, $d, 270, 90)
    $path.AddArc($x + $w - $d, $y + $h - $d, $d, $d, 0, 90)
    $path.AddArc($x, $y + $h - $d, $d, $d, 90, 90)
    $path.CloseFigure()
    $path
}

function New-IconImage([int] $size) {
    $bitmap = New-Object System.Drawing.Bitmap $size, $size
    $g = [System.Drawing.Graphics]::FromImage($bitmap)
    $g.SmoothingMode = 'AntiAlias'
    $g.Clear([System.Drawing.Color]::Transparent)
    $s = $size / 16.0

    $background = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(255, 0, 95, 184))
    $g.FillPath($background, (New-RoundedRect 0 0 $size $size (3 * $s)))

    # The back window, outlined; the front one, filled, with a title bar.
    $pen = New-Object System.Drawing.Pen ([System.Drawing.Color]::FromArgb(255, 200, 225, 255)), ([Math]::Max(1, 1.2 * $s))
    $g.DrawPath($pen, (New-RoundedRect (3 * $s) (3 * $s) (7.5 * $s) (6 * $s) (1 * $s)))
    $white = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::White)
    $g.FillPath($white, (New-RoundedRect (6 * $s) (6.5 * $s) (7.5 * $s) (6.5 * $s) (1 * $s)))
    $bar = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(255, 0, 95, 184))
    $g.FillRectangle($bar, 6 * $s, 8.3 * $s, 7.5 * $s, [Math]::Max(1, 0.9 * $s))

    $g.Dispose()
    $bitmap
}

function Get-PngBytes($bitmap) {
    $memory = New-Object System.IO.MemoryStream
    $bitmap.Save($memory, [System.Drawing.Imaging.ImageFormat]::Png)
    $memory.ToArray()
}

# The .ico: a directory of PNG images.
$sizes = 16, 20, 24, 32, 40, 48, 64, 256
$images = foreach ($size in $sizes) { , (Get-PngBytes (New-IconImage $size)) }
$ico = New-Object System.IO.MemoryStream
$writer = New-Object System.IO.BinaryWriter $ico
$writer.Write([UInt16]0); $writer.Write([UInt16]1); $writer.Write([UInt16]$sizes.Count)
$offset = 6 + 16 * $sizes.Count
for ($i = 0; $i -lt $sizes.Count; $i++) {
    $dimension = if ($sizes[$i] -ge 256) { 0 } else { $sizes[$i] }
    $writer.Write([byte]$dimension); $writer.Write([byte]$dimension)
    $writer.Write([byte]0); $writer.Write([byte]0)
    $writer.Write([UInt16]1); $writer.Write([UInt16]32)
    $writer.Write([UInt32]$images[$i].Length); $writer.Write([UInt32]$offset)
    $offset += $images[$i].Length
}
foreach ($image in $images) { $writer.Write([byte[]]$image) }
$writer.Flush()
$icoPath = Join-Path $root 'src\Multivy\Assets\Multivy.ico'
New-Item -ItemType Directory -Force (Split-Path $icoPath) | Out-Null
[System.IO.File]::WriteAllBytes($icoPath, $ico.ToArray())

# The Store logos.
$out = Join-Path $root 'packaging\store\Images'
New-Item -ItemType Directory -Force $out | Out-Null
foreach ($item in @(@('Square150x150Logo.png', 150), @('Square44x44Logo.png', 44), @('StoreLogo.png', 50))) {
    (New-IconImage $item[1]).Save((Join-Path $out $item[0]), [System.Drawing.Imaging.ImageFormat]::Png)
}
"icon written to $icoPath, logos to $out"
