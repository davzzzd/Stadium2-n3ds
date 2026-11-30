# prepare_cbutton_icon.ps1: el botón C arriba (port/assets/tpak-menu/cbutton_up.png)
# en port/full/menu/ps2_cbutton_icon.h, RGBA a $Size px, para la barra de la Torre GB.
#   powershell -ExecutionPolicy Bypass -File port/tools/prepare_cbutton_icon.ps1
param([int]$Size = 22)
Add-Type -AssemblyName System.Drawing
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$src = Join-Path (Split-Path -Parent $root) 'assets\tpak-menu\cbutton_up.png'
$out = Join-Path (Split-Path -Parent $root) 'full\menu\ps2_cbutton_icon.h'
$bmp = [System.Drawing.Bitmap]::FromFile($src)
$small = New-Object System.Drawing.Bitmap $Size, $Size, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
$g = [System.Drawing.Graphics]::FromImage($small)
$g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
$g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
$g.Clear([System.Drawing.Color]::Transparent)
$g.DrawImage($bmp, 0, 0, $Size, $Size)
$g.Dispose(); $bmp.Dispose()
$sb = New-Object System.Text.StringBuilder
[void]$sb.AppendLine('/* Generado por port/tools/prepare_cbutton_icon.ps1 desde port/assets/tpak-menu/cbutton_up.png:')
[void]$sb.AppendLine(' * el botón C arriba de la N64 (RGBA), para la barra de la Torre GB. */')
[void]$sb.AppendLine('#ifndef PS2_CBUTTON_ICON_INCLUDED')
[void]$sb.AppendLine('#define PS2_CBUTTON_ICON_INCLUDED')
[void]$sb.AppendLine("enum { PS2_CBUTTON_SIZE=$Size };")
[void]$sb.Append("static const unsigned char ps2_cbutton_up[$($Size * $Size * 4)]={")
for ($y = 0; $y -lt $Size; $y++) {
    [void]$sb.Append("`n    ")
    for ($x = 0; $x -lt $Size; $x++) { $p = $small.GetPixel($x, $y); [void]$sb.Append("$($p.R),$($p.G),$($p.B),$($p.A),") }
}
[void]$sb.AppendLine("`n};")
[void]$sb.AppendLine('#endif')
$small.Dispose()
[System.IO.File]::WriteAllText($out, $sb.ToString(), (New-Object System.Text.UTF8Encoding $false))
"ps2_cbutton_icon.h: ${Size}x${Size}"
