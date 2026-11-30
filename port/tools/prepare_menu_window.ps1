# prepare_menu_window.ps1: el cuadro de texto de la pantalla superior
# (port/assets/tpak-menu/windows/cuadro.png) reducido a 1/5 como RGBA en
# port/full/menu/ps2_menu_window.h; el menu lo estira por tramos (9-slice).
#   powershell -ExecutionPolicy Bypass -File port/tools/prepare_menu_window.ps1
Add-Type -AssemblyName System.Drawing
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$port = Split-Path -Parent $root
$src = Join-Path $port 'assets\tpak-menu\windows\cuadro.png'
$out = Join-Path $port 'full\menu\ps2_menu_window.h'
$img = [System.Drawing.Bitmap]::FromFile($src)
$w = [int][Math]::Round($img.Width / 5.0); $h = [int][Math]::Round($img.Height / 5.0)
$bmp = New-Object System.Drawing.Bitmap $w, $h, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
$g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
$g.DrawImage($img, 0, 0, $w, $h); $g.Dispose(); $img.Dispose()
$sb = New-Object System.Text.StringBuilder
[void]$sb.AppendLine("/* Generado por port/tools/prepare_menu_window.ps1: el cuadro de texto (RGBA). */")
[void]$sb.AppendLine("enum { MENU_WIN_W=$w, MENU_WIN_H=$h };")
[void]$sb.AppendLine("static const unsigned char menu_win_rgba[MENU_WIN_W*MENU_WIN_H*4]={")
for ($y = 0; $y -lt $h; $y++) {
    $row = New-Object System.Collections.Generic.List[string]
    for ($x = 0; $x -lt $w; $x++) { $c = $bmp.GetPixel($x, $y); $row.Add("$($c.R),$($c.G),$($c.B),$($c.A)") }
    [void]$sb.AppendLine(($row -join ',') + ',')
}
[void]$sb.AppendLine("};")
$bmp.Save((Join-Path $port 'build\menu-y2k\cuadro_small.png'))
$bmp.Dispose()
[System.IO.File]::WriteAllText($out, $sb.ToString(), (New-Object System.Text.UTF8Encoding $false))
Write-Output "$out (${w}x${h})"
