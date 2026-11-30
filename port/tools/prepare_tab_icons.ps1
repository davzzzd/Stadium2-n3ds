# prepare_tab_icons.ps1: los iconos de las pestañas del menú del port
# (port/tools/tab_icons/*.png) en port/full/menu/ps2_tab_icons.h.
#   powershell -ExecutionPolicy Bypass -File port/tools/prepare_tab_icons.ps1
# Máscara de 8 bits = transparencia x brillo (normalizada), para que al teñirlos
# los detalles oscuros (surcos del cartucho, marcas del reloj) se sigan viendo.
# Cada icono se recorta a lo que de verdad se ve (opaco) y se centra en el
# cuadrado: con el borde casi transparente de algunos, se veían descentrados.
param([int]$Icon = 21)
Add-Type -AssemblyName System.Drawing
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$src = Join-Path $root 'tab_icons'
$out = Join-Path (Split-Path -Parent $root) 'full\menu\ps2_tab_icons.h'

# La caja de lo que tiene al menos `minA` de opacidad.
# `margin`: lo que se ignora en cada borde de la imagen.
function Get-Bounds($bmp, $minA, $margin) {
    $x0 = $bmp.Width; $y0 = $bmp.Height; $x1 = -1; $y1 = -1
    for ($y = $margin; $y -lt $bmp.Height - $margin; $y++) { for ($x = $margin; $x -lt $bmp.Width - $margin; $x++) {
        if ($bmp.GetPixel($x, $y).A -ge $minA) { if ($x -lt $x0) { $x0 = $x }; if ($x -gt $x1) { $x1 = $x }; if ($y -lt $y0) { $y0 = $y }; if ($y -gt $y1) { $y1 = $y } } } }
    return @($x0, $y0, ($x1 - $x0 + 1), ($y1 - $y0 + 1))
}
# Reduce la caja `b` (manteniendo la proporción) y la centra en un lienzo w x h.
# `tall`: cuánto se estira en alto (1 = la proporción de la imagen).
function Scale-To($bmp, $b, $w, $h, $tall = 1.0) {
    $dst = New-Object System.Drawing.Bitmap $w, $h, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($dst)
    $g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
    $g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
    $g.Clear([System.Drawing.Color]::Transparent)
    $s = [Math]::Min($w / $b[2], $h / $b[3])
    $dw = $b[2] * $s; $dh = [Math]::Min($h, $b[3] * $s * $tall)
    $rect = New-Object System.Drawing.RectangleF ((($w - $dw) / 2), (($h - $dh) / 2), $dw, $dh)
    $srcRect = New-Object System.Drawing.RectangleF ($b[0], $b[1], $b[2], $b[3])
    $g.DrawImage($bmp, $rect, $srcRect, [System.Drawing.GraphicsUnit]::Pixel)
    $g.Dispose()
    return $dst
}
function Append-Array($sb, $name, $vals) {
    [void]$sb.Append("static const unsigned char $name[$($vals.Count)]={")
    for ($i = 0; $i -lt $vals.Count; $i++) {
        if ($i % 30 -eq 0) { [void]$sb.Append("`n    ") }
        [void]$sb.Append($vals[$i]); if ($i -lt $vals.Count - 1) { [void]$sb.Append(',') }
    }
    [void]$sb.AppendLine("`n};")
}

$sb = New-Object System.Text.StringBuilder
[void]$sb.AppendLine('/* Generado por port/tools/prepare_tab_icons.ps1 desde port/tools/tab_icons:')
[void]$sb.AppendLine(' * los iconos de las pestañas (máscaras 0-255, transparencia x brillo). */')
[void]$sb.AppendLine('#ifndef PS2_TAB_ICONS_H')
[void]$sb.AppendLine('#define PS2_TAB_ICONS_H')
[void]$sb.AppendLine("enum { PS2_TAB_ICON_SIZE=$Icon };")
foreach ($n in 'clock', 'pak', 'options', 'players') {
    $bmp = [System.Drawing.Bitmap]::FromFile((Join-Path $src "$n.png"))
    # players.png trae el cuadro redondeado de su fondo (sus esquinas, en parte
    # opacas): las figuras, solo lo opaco y lejos del borde; el resto se borra.
    $isPlayers = $n -eq 'players'
    if ($isPlayers) {
        $m = [int]($bmp.Width * 0.16)
        for ($y = 0; $y -lt $bmp.Height; $y++) { for ($x = 0; $x -lt $bmp.Width; $x++) {
            if ($x -lt $m -or $y -lt $m -or $x -ge $bmp.Width - $m -or $y -ge $bmp.Height - $m) { $bmp.SetPixel($x, $y, [System.Drawing.Color]::Transparent) } } }
    }
    # El reloj y los jugadores traen restos semiopacos de su fondo (el reloj, arriba
    # a la izquierda): el recorte, solo con lo opaco, para que queden centrados.
    $solid = $isPlayers -or $n -eq 'clock'
    # Los jugadores, más anchos que altos, salían bajitos: un 20 % más altos.
    $small = Scale-To $bmp (Get-Bounds $bmp ($(if ($solid) { 250 } else { 128 })) 0) $Icon $Icon ($(if ($isPlayers) { 1.2 } else { 1.0 }))
    $vals = New-Object System.Collections.Generic.List[int]
    $max = 1
    for ($y = 0; $y -lt $Icon; $y++) { for ($x = 0; $x -lt $Icon; $x++) {
        $c = $small.GetPixel($x, $y); $a = $c.A
        if ($solid) { $a = [Math]::Max(0, [Math]::Min(255, ($a - 150) * 255 / 105)) }
        elseif ($a -lt 64) { $a = 0 }   # el fondo casi transparente, fuera
        $v = $a * [Math]::Max($c.R, [Math]::Max($c.G, $c.B))
        $vals.Add($v); if ($v -gt $max) { $max = $v } } }
    for ($i = 0; $i -lt $vals.Count; $i++) { $vals[$i] = [int][Math]::Min(255, [Math]::Round($vals[$i] * 255.0 / $max)) }
    # Centrado con lo que de verdad se ve en la máscara (más de 40): el recorte
    # pudo contar restos que luego se borran (a los jugadores les quedaban 7
    # filas vacías arriba).
    $mx0 = $Icon; $my0 = $Icon; $mx1 = -1; $my1 = -1
    for ($y = 0; $y -lt $Icon; $y++) { for ($x = 0; $x -lt $Icon; $x++) {
        if ($vals[$y * $Icon + $x] -gt 40) { if ($x -lt $mx0) { $mx0 = $x }; if ($x -gt $mx1) { $mx1 = $x }; if ($y -lt $my0) { $my0 = $y }; if ($y -gt $my1) { $my1 = $y } } } }
    $sx = [int][Math]::Floor(($Icon - 1 - $mx1 - $mx0) / 2); $sy = [int][Math]::Floor(($Icon - 1 - $my1 - $my0) / 2)
    if ($sx -ne 0 -or $sy -ne 0) {
        $moved = New-Object System.Collections.Generic.List[int]
        for ($y = 0; $y -lt $Icon; $y++) { for ($x = 0; $x -lt $Icon; $x++) {
            $fx = $x - $sx; $fy = $y - $sy
            $moved.Add($(if ($fx -ge 0 -and $fy -ge 0 -and $fx -lt $Icon -and $fy -lt $Icon) { $vals[$fy * $Icon + $fx] } else { 0 })) } }
        $vals = $moved
    }
    # El cartucho: sin las estrías de la etiqueta de arriba (a 22 px parecían
    # dientes). Cada fila de esa franja, con su valor medio: queda lisa.
    if ($n -eq 'pak') {
        $bx0 = [int][Math]::Round($Icon * 0.18); $bx1 = [int][Math]::Round($Icon * 0.80)
        $by0 = [int][Math]::Round($Icon * 0.04); $by1 = [int][Math]::Round($Icon * 0.18)
        for ($y = $by0; $y -le $by1; $y++) {
            $sum = 0; for ($x = $bx0; $x -le $bx1; $x++) { $sum += $vals[$y * $Icon + $x] }
            $avg = [int][Math]::Round($sum / ($bx1 - $bx0 + 1))
            for ($x = $bx0; $x -le $bx1; $x++) { $vals[$y * $Icon + $x] = $avg }
        }
    }
    Append-Array $sb "ps2_tab_icon_$n" $vals
    $small.Dispose(); $bmp.Dispose()
}
[void]$sb.AppendLine('#endif')
[System.IO.File]::WriteAllText($out, $sb.ToString(), (New-Object System.Text.UTF8Encoding $false))
"ps2_tab_icons.h: iconos de $Icon px"
