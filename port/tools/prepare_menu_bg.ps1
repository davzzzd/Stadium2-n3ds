# prepare_menu_bg.ps1: la textura de fondo del menú (port/assets/tpak-menu/backgrounds/rayas.png,
# en mosaico, de cualquier tamano) como RGB en port/full/menu/ps2_menu_bg.h.
# Con -Src y -Out, otra textura a otro archivo (para probarla con MENU_BG_HEADER).
#   powershell -ExecutionPolicy Bypass -File port/tools/prepare_menu_bg.ps1
param([string]$Src, [string]$Out)
Add-Type -AssemblyName System.Drawing
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$port = Split-Path -Parent $root
if (-not $Src) { $Src = Join-Path $port 'assets\tpak-menu\backgrounds\rayas.png' }
if (-not $Out) { $Out = Join-Path $port 'full\menu\ps2_menu_bg.h' }
$img = [System.Drawing.Bitmap]::FromFile($src)
$w = $img.Width; $h = $img.Height
$sb = New-Object System.Text.StringBuilder
[void]$sb.AppendLine("/* Generado por port/tools/prepare_menu_bg.ps1: el fondo en mosaico del menu (RGB). */")
[void]$sb.AppendLine("enum { MENU_BG_W=$w, MENU_BG_H=$h };")
[void]$sb.AppendLine("static const unsigned char menu_bg_rgb[MENU_BG_W*MENU_BG_H*3]={")
for ($y = 0; $y -lt $h; $y++) {
    $row = New-Object System.Collections.Generic.List[string]
    for ($x = 0; $x -lt $w; $x++) { $c = $img.GetPixel($x, $y); $row.Add("$($c.R),$($c.G),$($c.B)") }
    [void]$sb.AppendLine(($row -join ',') + ',')
}
[void]$sb.AppendLine("};")
$img.Dispose()
[System.IO.File]::WriteAllText($out, $sb.ToString(), (New-Object System.Text.UTF8Encoding $false))
Write-Output "$out (${w}x${h})"
