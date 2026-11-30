# prepare_top_logo.ps1: las palabras TRANSFER PAK grandes de la pantalla superior del
# menú del port (port/assets/tpak-menu/transferpak_word.png, blanca y translúcida)
# en port/full/menu/ps2_top_logo.h: una máscara de 8 bits con su opacidad tal
# cual (unos 90/255), recortada a lo que se ve y reducida a $Width de ancho.
#   powershell -ExecutionPolicy Bypass -File port/tools/prepare_top_logo.ps1
param([int]$Width = 380, [string]$Src = "")
Add-Type -AssemblyName System.Drawing
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$src = if ($Src) { $Src } else { Join-Path (Split-Path -Parent $root) 'assets\tpak-menu\transferpak_word.png' }
$out = Join-Path (Split-Path -Parent $root) 'full\menu\ps2_top_logo.h'

$bmp = [System.Drawing.Bitmap]::FromFile($src)
$x0 = $bmp.Width; $y0 = $bmp.Height; $x1 = -1; $y1 = -1
for ($y = 0; $y -lt $bmp.Height; $y++) { for ($x = 0; $x -lt $bmp.Width; $x++) {
    if ($bmp.GetPixel($x, $y).A -gt 8) { if ($x -lt $x0) { $x0 = $x }; if ($x -gt $x1) { $x1 = $x }; if ($y -lt $y0) { $y0 = $y }; if ($y -gt $y1) { $y1 = $y } } } }
$bw = $x1 - $x0 + 1; $bh = $y1 - $y0 + 1
$Height = [int][Math]::Round($bh * $Width / $bw)
$small = New-Object System.Drawing.Bitmap $Width, $Height, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
$g = [System.Drawing.Graphics]::FromImage($small)
$g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
$g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
$g.Clear([System.Drawing.Color]::Transparent)
$g.DrawImage($bmp, (New-Object System.Drawing.Rectangle 0, 0, $Width, $Height), $x0, $y0, $bw, $bh, [System.Drawing.GraphicsUnit]::Pixel)
$g.Dispose(); $bmp.Dispose()

$sb = New-Object System.Text.StringBuilder
[void]$sb.AppendLine('/* Generado por port/tools/prepare_top_logo.ps1 desde port/assets/tpak-menu/transferpak_word.png:')
[void]$sb.AppendLine(' * TRANSFER PAK, de fondo en la pantalla superior (opacidad 0-255, blanca). */')
[void]$sb.AppendLine('#ifndef PS2_TOP_LOGO_INCLUDED')
[void]$sb.AppendLine('#define PS2_TOP_LOGO_INCLUDED')
[void]$sb.AppendLine("enum { PS2_TOP_LOGO_W=$Width, PS2_TOP_LOGO_H=$Height };")
[void]$sb.Append("static const unsigned char ps2_top_logo[$($Width * $Height)]={")
for ($y = 0; $y -lt $Height; $y++) {
    [void]$sb.Append("`n    ")
    for ($x = 0; $x -lt $Width; $x++) { [void]$sb.Append($small.GetPixel($x, $y).A); [void]$sb.Append(',') }
}
[void]$sb.AppendLine("`n};")
[void]$sb.AppendLine('#endif')
$small.Dispose()
[System.IO.File]::WriteAllText($out, $sb.ToString(), (New-Object System.Text.UTF8Encoding $false))
"ps2_top_logo.h: ${Width}x${Height}"
