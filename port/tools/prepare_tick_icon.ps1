# prepare_tick_icon.ps1: el tick de "listo" de la sala de espera de Netplay
# (port/tools/net_icons/tick.png, círculo verde con la marca blanca) en
# port/full/menu/ps2_tick_icon.h: dos máscaras alfa de $Size px, el círculo y
# la marca, para teñirlas (gris sin estar listo, verde listo).
#   powershell -ExecutionPolicy Bypass -File port/tools/prepare_tick_icon.ps1
param([int]$Size = 22)
Add-Type -AssemblyName System.Drawing
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$src = Join-Path $root 'net_icons\tick.png'
$out = Join-Path (Split-Path -Parent $root) 'full\menu\ps2_tick_icon.h'
$bmp = [System.Drawing.Bitmap]::FromFile($src)
$small = New-Object System.Drawing.Bitmap $Size, $Size, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
$g = [System.Drawing.Graphics]::FromImage($small)
$g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
$g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
$g.Clear([System.Drawing.Color]::Transparent)
$g.DrawImage($bmp, 0, 0, $Size, $Size)
$g.Dispose(); $bmp.Dispose()
$circle = New-Object System.Text.StringBuilder
$mark = New-Object System.Text.StringBuilder
for ($y = 0; $y -lt $Size; $y++) {
    [void]$circle.Append("`n    "); [void]$mark.Append("`n    ")
    for ($x = 0; $x -lt $Size; $x++) {
        $p = $small.GetPixel($x, $y)
        # La marca: lo blanco (el verde tiene poco rojo); su peso, lo que se
        # aparta del verde hacia el blanco.
        $w = [Math]::Max(0, [Math]::Min(255, [int](($p.R - 140) * 255 / (255 - 140))))
        [void]$circle.Append("$($p.A),")
        [void]$mark.Append("$([int]($w * $p.A / 255)),")
    }
}
$small.Dispose()
$sb = New-Object System.Text.StringBuilder
[void]$sb.AppendLine('/* Generado por port/tools/prepare_tick_icon.ps1 desde port/tools/net_icons/tick.png:')
[void]$sb.AppendLine(' * el tick de "listo" de la sala de espera (máscaras alfa del círculo y de la marca). */')
[void]$sb.AppendLine('#ifndef PS2_TICK_ICON_INCLUDED')
[void]$sb.AppendLine('#define PS2_TICK_ICON_INCLUDED')
[void]$sb.AppendLine("enum { PS2_TICK_SIZE=$Size };")
[void]$sb.Append("static const unsigned char ps2_tick_circle[$($Size * $Size)]={")
[void]$sb.Append($circle.ToString()); [void]$sb.AppendLine("`n};")
[void]$sb.Append("static const unsigned char ps2_tick_mark[$($Size * $Size)]={")
[void]$sb.Append($mark.ToString()); [void]$sb.AppendLine("`n};")
[void]$sb.AppendLine('#endif')
[System.IO.File]::WriteAllText($out, $sb.ToString(), (New-Object System.Text.UTF8Encoding $false))
"ps2_tick_icon.h: ${Size}x${Size}"
