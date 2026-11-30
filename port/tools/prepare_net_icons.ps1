# prepare_net_icons.ps1: los iconos de la pestaña Netplay (port/tools/net_icons/*.png)
# como máscaras alfa de 8 bits al tamaño exacto en que se ven, y el dibujo de fondo
# de su pantalla superior en RGBA, en port/full/menu/ps2_net_icons.h. El menú tiñe
# las máscaras (naranja los iconos, blanco los botones A, B y X).
#   powershell -ExecutionPolicy Bypass -File port/tools/prepare_net_icons.ps1
Add-Type -AssemblyName System.Drawing
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$src = Join-Path $root 'net_icons'
$out = Join-Path (Split-Path -Parent $root) 'full\menu\ps2_net_icons.h'
# nombre, archivo, lado en pixeles, y si la tinta es el brillo (blanco sobre negro, sin alfa)
$icons = @(
    @('rooms', 'rooms.png', 44, $false),
    @('host', 'host.png', 44, $false),
    @('join', 'join.png', 44, $false),
    @('button_a', 'button_a.png', 15, $false),
    @('button_b', 'button_b.png', 15, $false),
    @('button_x', 'button_x.png', 15, $false),
    @('button_y', 'button_y.png', 15, $false),
    @('tab_players', 'tab_players.png', 28, $true)
)
# El dibujo de fondo: alto en pixeles (el ancho, en proporcion).
$artName = 'netplay_art'; $artFile = 'netplay_art.png'; $artH = 240

# La imagen con su tinta en el canal alfa (las de brillo: alfa = el mayor de R, G, B).
function Load-Ink($path, $luma) {
    $img = [System.Drawing.Bitmap]::FromFile($path)
    if (-not $luma) { return $img }
    $ink = New-Object System.Drawing.Bitmap $img.Width, $img.Height, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    for ($y = 0; $y -lt $img.Height; $y++) { for ($x = 0; $x -lt $img.Width; $x++) {
        $c = $img.GetPixel($x, $y)
        $a = [Math]::Max($c.R, [Math]::Max($c.G, $c.B))
        $a = [int][Math]::Max(0, [Math]::Min(255, ($a - 24) * 255 / 231))
        $ink.SetPixel($x, $y, [System.Drawing.Color]::FromArgb($a, 255, 255, 255)) } }
    $img.Dispose()
    return $ink
}
function New-Canvas($w, $h) {
    $bmp = New-Object System.Drawing.Bitmap $w, $h, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
    $g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
    $g.CompositingMode = [System.Drawing.Drawing2D.CompositingMode]::SourceCopy
    return @($bmp, $g)
}
function Append-Array($sb, $name, $vals) {
    [void]$sb.Append("static const unsigned char $name[$($vals.Count)]={")
    for ($i = 0; $i -lt $vals.Count; $i++) {
        if ($i % 28 -eq 0) { [void]$sb.Append("`n    ") }
        [void]$sb.Append($vals[$i]); if ($i -lt $vals.Count - 1) { [void]$sb.Append(',') }
    }
    [void]$sb.AppendLine("`n};")
}

$sb = New-Object System.Text.StringBuilder
[void]$sb.AppendLine('/* Generado por port/tools/prepare_net_icons.ps1 desde port/tools/net_icons:')
[void]$sb.AppendLine('  * mascaras alfa (0-255) de los iconos de la pestana Netplay y su dibujo de fondo (RGBA). */')
[void]$sb.AppendLine('#ifndef PS2_NET_ICONS_H')
[void]$sb.AppendLine('#define PS2_NET_ICONS_H')
foreach ($ic in $icons) {
    $name, $file, $size, $luma = $ic
    $img = Load-Ink (Join-Path $src $file) $luma
    $bmp, $g = New-Canvas $size $size
    # Sin el margen del dibujo: un cuadrado centrado en lo que tiene tinta.
    $x0 = $img.Width; $y0 = $img.Height; $x1 = -1; $y1 = -1
    for ($y = 0; $y -lt $img.Height; $y += 2) { for ($x = 0; $x -lt $img.Width; $x += 2) {
        if ($img.GetPixel($x, $y).A -gt 16) { if ($x -lt $x0) { $x0 = $x }; if ($x -gt $x1) { $x1 = $x }; if ($y -lt $y0) { $y0 = $y }; if ($y -gt $y1) { $y1 = $y } } } }
    $side = [Math]::Max($x1 - $x0, $y1 - $y0) + 4
    $cx = ($x0 + $x1) / 2; $cy = ($y0 + $y1) / 2
    $srcRect = New-Object System.Drawing.RectangleF ([float]($cx - $side / 2)), ([float]($cy - $side / 2)), ([float]$side), ([float]$side)
    $dstRect = New-Object System.Drawing.RectangleF 0, 0, $size, $size
    $g.DrawImage($img, $dstRect, $srcRect, [System.Drawing.GraphicsUnit]::Pixel)
    $g.Dispose(); $img.Dispose()
    $vals = New-Object System.Collections.Generic.List[string]
    for ($y = 0; $y -lt $size; $y++) { for ($x = 0; $x -lt $size; $x++) { $vals.Add([string]$bmp.GetPixel($x, $y).A) } }
    $bmp.Dispose()
    [void]$sb.AppendLine("enum { PS2_NET_ICON_$($name.ToUpper())_SIZE=$size };")
    Append-Array $sb "ps2_net_icon_$name" $vals
}
# Los indicadores de senal (0 a 3 barras), en color: a 20 px (salas) y 16 px (ping).
foreach ($size in 20, 16) {
    for ($lvl = 0; $lvl -le 3; $lvl++) {
        $img = [System.Drawing.Bitmap]::FromFile((Join-Path $src "signal_$lvl.png"))
        $bmp, $g = New-Canvas $size $size
        $g.DrawImage($img, 0, 0, $size, $size)
        $g.Dispose(); $img.Dispose()
        $vals = New-Object System.Collections.Generic.List[string]
        for ($y = 0; $y -lt $size; $y++) { for ($x = 0; $x -lt $size; $x++) {
            $c = $bmp.GetPixel($x, $y); $vals.Add([string]$c.R); $vals.Add([string]$c.G); $vals.Add([string]$c.B); $vals.Add([string]$c.A) } }
        $bmp.Dispose()
        Append-Array $sb "ps2_net_signal$($size)_$lvl" $vals
    }
}
$img = [System.Drawing.Bitmap]::FromFile((Join-Path $src $artFile))
$artW = [int][Math]::Round($img.Width * $artH / $img.Height)
$bmp, $g = New-Canvas $artW $artH
$g.DrawImage($img, 0, 0, $artW, $artH)
$g.Dispose(); $img.Dispose()
$vals = New-Object System.Collections.Generic.List[string]
for ($y = 0; $y -lt $artH; $y++) { for ($x = 0; $x -lt $artW; $x++) {
    $c = $bmp.GetPixel($x, $y); $vals.Add([string]$c.R); $vals.Add([string]$c.G); $vals.Add([string]$c.B); $vals.Add([string]$c.A) } }
$bmp.Dispose()
[void]$sb.AppendLine("enum { PS2_NET_ART_W=$artW, PS2_NET_ART_H=$artH };")
Append-Array $sb "ps2_net_art_rgba" $vals
[void]$sb.AppendLine('#endif')
[System.IO.File]::WriteAllText($out, $sb.ToString().Replace("`r`n", "`n"), (New-Object System.Text.UTF8Encoding $false))
Write-Output "escrito $out"
