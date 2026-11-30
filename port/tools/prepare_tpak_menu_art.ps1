# Cartuchos, carátulas e iconos de botones del menú del Transfer Pak
# (port/full/menu/ps2_tpak_images.h). Adaptado de prepare-menu-art.ps1 de
# Stadium 1, con los seis juegos que admite Stadium 2.
#   port/assets/tpak-menu/cartridges/<juego>.png  foto del cartucho, fondo transparente
#   port/assets/tpak-menu/covers/<juego>.png      carátula (se recorta al cuadrado central)
#   port/assets/tpak-menu/buttons/                iconos A, B, X y START
# <juego>: red, blue, yellow, gold, silver, crystal. Si falta una imagen se
# dibuja una provisional con el color del juego.
#
#   powershell -ExecutionPolicy Bypass -File port/tools/prepare_tpak_menu_art.ps1
Add-Type -AssemblyName System.Drawing
$tools = Split-Path -Parent $MyInvocation.MyCommand.Path
$assets = [System.IO.Path]::GetFullPath((Join-Path $tools '..\assets\tpak-menu'))
$out = [System.IO.Path]::GetFullPath((Join-Path $tools '..\full\menu\ps2_tpak_images.h'))
# Carrusel horizontal en la pantalla inferior: el cartucho del centro mide 100x118
# (los de los lados se dibujan reducidos).
$CartW = 100; $CartH = 118; $CoverSize = 120
$games = @(
    @{ id = 'red';     name = 'RED';     color = 0xe3493b },
    @{ id = 'blue';    name = 'BLUE';    color = 0x3e7fd9 },
    @{ id = 'yellow';  name = 'YELLOW';  color = 0xf2c230 },
    @{ id = 'gold';    name = 'GOLD';    color = 0xc9a23a },
    @{ id = 'silver';  name = 'SILVER';  color = 0xa9b3bf },
    @{ id = 'crystal'; name = 'CRYSTAL'; color = 0x5fc3e4 }
)

function Color([int]$rgb, [int]$alpha = 255) {
    return [System.Drawing.Color]::FromArgb($alpha, ($rgb -shr 16) -band 255, ($rgb -shr 8) -band 255, $rgb -band 255)
}
function Shade([int]$rgb, [double]$k) {
    $r = [Math]::Min(255, [int](((($rgb -shr 16) -band 255)) * $k))
    $g = [Math]::Min(255, [int](((($rgb -shr 8) -band 255)) * $k))
    $b = [Math]::Min(255, [int](($rgb -band 255) * $k))
    return ($r -shl 16) -bor ($g -shl 8) -bor $b
}
function Resize([System.Drawing.Bitmap]$source, [System.Drawing.Rectangle]$from, [int]$w, [int]$h) {
    $dest = New-Object System.Drawing.Bitmap $w, $h, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($dest)
    $g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
    $g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
    $g.CompositingMode = [System.Drawing.Drawing2D.CompositingMode]::SourceCopy
    $attributes = New-Object System.Drawing.Imaging.ImageAttributes
    $attributes.SetWrapMode([System.Drawing.Drawing2D.WrapMode]::TileFlipXY)
    $g.DrawImage($source, (New-Object System.Drawing.Rectangle 0, 0, $w, $h), $from.X, $from.Y, $from.Width, $from.Height,
                 [System.Drawing.GraphicsUnit]::Pixel, $attributes)
    $g.Dispose()
    return $dest
}
# El contorno del cartucho: la caja de sus píxeles opacos.
function OpaqueBounds([System.Drawing.Bitmap]$b) {
    $minX = $b.Width; $minY = $b.Height; $maxX = -1; $maxY = -1
    for ($y = 0; $y -lt $b.Height; $y += 1) { for ($x = 0; $x -lt $b.Width; $x += 1) {
        if ($b.GetPixel($x, $y).A -gt 16) {
            if ($x -lt $minX) { $minX = $x }; if ($x -gt $maxX) { $maxX = $x }
            if ($y -lt $minY) { $minY = $y }; if ($y -gt $maxY) { $maxY = $y }
        } } }
    return New-Object System.Drawing.Rectangle $minX, $minY, ($maxX - $minX + 1), ($maxY - $minY + 1)
}
# Encaja la imagen en w x h sin deformarla: transparente alrededor.
function Fit([System.Drawing.Bitmap]$source, [System.Drawing.Rectangle]$from, [int]$w, [int]$h) {
    $scale = [Math]::Min($w / $from.Width, $h / $from.Height)
    $sw = [Math]::Max(1, [int][Math]::Round($from.Width * $scale)); $sh = [Math]::Max(1, [int][Math]::Round($from.Height * $scale))
    $small = Resize $source $from $sw $sh
    $dest = New-Object System.Drawing.Bitmap $w, $h, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($dest)
    $g.Clear([System.Drawing.Color]::Transparent)
    $g.DrawImageUnscaled($small, [int](($w - $sw) / 2), [int](($h - $sh) / 2))
    $g.Dispose(); $small.Dispose()
    return $dest
}
function RoundRect([System.Drawing.Graphics]$g, [System.Drawing.Brush]$brush, [float]$x, [float]$y, [float]$w, [float]$h, [float]$r) {
    $p = New-Object System.Drawing.Drawing2D.GraphicsPath
    $p.AddArc($x, $y, 2 * $r, 2 * $r, 180, 90); $p.AddArc($x + $w - 2 * $r, $y, 2 * $r, 2 * $r, 270, 90)
    $p.AddArc($x + $w - 2 * $r, $y + $h - 2 * $r, 2 * $r, 2 * $r, 0, 90); $p.AddArc($x, $y + $h - 2 * $r, 2 * $r, 2 * $r, 90, 90)
    $p.CloseFigure(); $g.FillPath($brush, $p); $p.Dispose()
}
# Provisional: un cartucho de Game Boy del color del juego, a 8x y reducido.
function PlaceholderCart($game) {
    $W = $CartW * 8; $H = $CartH * 8
    $b = New-Object System.Drawing.Bitmap $W, $H, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($b)
    $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
    $g.Clear([System.Drawing.Color]::Transparent)
    $body = New-Object System.Drawing.SolidBrush (Color $game.color)
    $dark = New-Object System.Drawing.SolidBrush (Color (Shade $game.color 0.72))
    RoundRect $g $body 4 4 ($W - 8) ($H - 8) 18
    $g.FillRectangle($dark, 4, 4, $W - 8, 26)
    $label = New-Object System.Drawing.SolidBrush (Color 0xf4f1e8)
    RoundRect $g $label 30 54 ($W - 60) ($H - 120) 10
    $art = New-Object System.Drawing.SolidBrush (Color (Shade $game.color 0.9))
    RoundRect $g $art 42 66 ($W - 84) ($H - 170) 6
    $font = New-Object System.Drawing.Font 'Arial', 26, ([System.Drawing.FontStyle]::Bold), ([System.Drawing.GraphicsUnit]::Pixel)
    $format = New-Object System.Drawing.StringFormat; $format.Alignment = 'Center'; $format.LineAlignment = 'Center'
    $g.DrawString($game.name, $font, $dark, (New-Object System.Drawing.RectangleF 30, ($H - 100), ($W - 60), 34), $format)
    $g.Dispose(); $body.Dispose(); $dark.Dispose(); $label.Dispose(); $art.Dispose(); $font.Dispose()
    $small = Resize $b (New-Object System.Drawing.Rectangle 0, 0, $W, $H) $CartW $CartH
    $b.Dispose()
    return $small
}
function PlaceholderCover($game) {
    $S = $CoverSize * 4
    $b = New-Object System.Drawing.Bitmap $S, $S, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($b)
    $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
    $g.TextRenderingHint = [System.Drawing.Text.TextRenderingHint]::AntiAliasGridFit
    $rect = New-Object System.Drawing.Rectangle 0, 0, $S, $S
    $fill = New-Object System.Drawing.Drawing2D.LinearGradientBrush $rect, (Color (Shade $game.color 1.15)), (Color (Shade $game.color 0.55)), 60.0
    $g.FillRectangle($fill, $rect)
    $white = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::White)
    $format = New-Object System.Drawing.StringFormat; $format.Alignment = 'Center'; $format.LineAlignment = 'Center'
    $small = New-Object System.Drawing.Font 'Arial', 44, ([System.Drawing.FontStyle]::Bold), ([System.Drawing.GraphicsUnit]::Pixel)
    $big = New-Object System.Drawing.Font 'Arial', 78, ([System.Drawing.FontStyle]::Bold), ([System.Drawing.GraphicsUnit]::Pixel)
    $g.DrawString('POKEMON', $small, $white, (New-Object System.Drawing.RectangleF 0, ($S * 0.28), $S, 60), $format)
    $g.DrawString($game.name, $big, $white, (New-Object System.Drawing.RectangleF 0, ($S * 0.48), $S, 100), $format)
    $g.Dispose(); $fill.Dispose(); $white.Dispose(); $small.Dispose(); $big.Dispose()
    $out = Resize $b $rect $CoverSize $CoverSize
    $b.Dispose()
    return $out
}
function Bytes([System.Drawing.Bitmap]$b, [bool]$alpha) {
    $list = New-Object System.Collections.Generic.List[string]
    for ($y = 0; $y -lt $b.Height; ++$y) { for ($x = 0; $x -lt $b.Width; ++$x) {
        $p = $b.GetPixel($x, $y)
        if ($alpha) { $list.Add("$($p.R),$($p.G),$($p.B),$($p.A)") } else { $list.Add("$($p.R),$($p.G),$($p.B)") }
    } }
    $lines = New-Object System.Collections.Generic.List[string]
    for ($i = 0; $i -lt $list.Count; $i += 8) { $lines.Add('    ' + (($list[$i..([Math]::Min($i + 7, $list.Count - 1))]) -join ',') + ',') }
    return $lines
}

$text = New-Object System.Text.StringBuilder
[void]$text.AppendLine('/* Generado por port/tools/prepare_tpak_menu_art.ps1: cartuchos de Game Boy')
[void]$text.AppendLine(' * (RGBA) y caratulas (RGB) del menu del Transfer Pak: Red, Blue, Yellow, Gold,')
$missing = ($games | Where-Object {
    -not (Test-Path (Join-Path $assets "cartridges\$($_.id).png")) -or -not (Test-Path (Join-Path $assets "covers\$($_.id).png")) } |
    ForEach-Object { $_.id }) -join ', '
if (-not $missing) { $missing = 'ninguna' }
[void]$text.AppendLine(' * Silver y Crystal. Provisionales (dibujadas): ' + $missing + '. */')
[void]$text.AppendLine("enum { TPAK_GAMES=6, TPAK_CART_W=$CartW, TPAK_CART_H=$CartH, TPAK_COVER=$CoverSize };")
[void]$text.AppendLine('static const unsigned char tpak_cart_rgba[TPAK_GAMES][TPAK_CART_W*TPAK_CART_H*4]={')
foreach ($game in $games) {
    $file = Join-Path $assets "cartridges\$($game.id).png"
    if (Test-Path $file) {
        $photo = [System.Drawing.Bitmap]::FromFile($file)
        $small = Fit $photo (OpaqueBounds $photo) $CartW $CartH
        $photo.Dispose()
    } else { $small = PlaceholderCart $game }
    [void]$text.AppendLine('{'); foreach ($l in (Bytes $small $true)) { [void]$text.AppendLine($l) }; [void]$text.AppendLine('},')
    $small.Dispose()
}
[void]$text.AppendLine('};')
[void]$text.AppendLine('static const unsigned char tpak_cover_rgb[TPAK_GAMES][TPAK_COVER*TPAK_COVER*3]={')
foreach ($game in $games) {
    $file = Join-Path $assets "covers\$($game.id).png"
    if (Test-Path $file) {
        $cover = [System.Drawing.Bitmap]::FromFile($file)
        # Las carátulas que no son cuadradas se recortan al cuadrado central.
        $side = [Math]::Min($cover.Width, $cover.Height)
        $from = New-Object System.Drawing.Rectangle ([int](($cover.Width - $side) / 2)), ([int](($cover.Height - $side) / 2)), $side, $side
        $small = Resize $cover $from $CoverSize $CoverSize
        $cover.Dispose()
    } else { $small = PlaceholderCover $game }
    [void]$text.AppendLine('{'); foreach ($l in (Bytes $small $false)) { [void]$text.AppendLine($l) }; [void]$text.AppendLine('},')
    $small.Dispose()
}
[void]$text.AppendLine('};')
# Iconos de botones: dibujo negro, guardado solo como cobertura para pintarlo
# de cualquier color. Recortados a su tinta y reducidos.
function Ink([System.Drawing.Bitmap]$b) {
    $minX = $b.Width; $minY = $b.Height; $maxX = -1; $maxY = -1
    for ($y = 0; $y -lt $b.Height; ++$y) { for ($x = 0; $x -lt $b.Width; ++$x) {
        $p = $b.GetPixel($x, $y)
        if ($p.A * (255 - ($p.R + $p.G + $p.B) / 3) / 255 -gt 40) {
            if ($x -lt $minX) { $minX = $x }; if ($x -gt $maxX) { $maxX = $x }
            if ($y -lt $minY) { $minY = $y }; if ($y -gt $maxY) { $maxY = $y }
        } } }
    return New-Object System.Drawing.Rectangle $minX, $minY, ($maxX - $minX + 1), ($maxY - $minY + 1)
}
foreach ($icon in @(@{ name = 'a'; h = 15 }, @{ name = 'b'; h = 15 }, @{ name = 'x'; h = 15 }, @{ name = 'start'; h = 13 })) {
    $source = [System.Drawing.Bitmap]::FromFile((Join-Path $assets "buttons\$($icon.name).png"))
    $ink = Ink $source
    $plain = New-Object System.Drawing.Bitmap $ink.Width, $ink.Height, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    for ($y = 0; $y -lt $ink.Height; ++$y) { for ($x = 0; $x -lt $ink.Width; ++$x) {
        $p = $source.GetPixel($ink.X + $x, $ink.Y + $y)
        $c = [int]($p.A * (255 - ($p.R + $p.G + $p.B) / 3) / 255)
        $plain.SetPixel($x, $y, [System.Drawing.Color]::FromArgb($c, 255, 255, 255))
    } }
    $h = $icon.h; $w = [int][Math]::Round($ink.Width * $h / $ink.Height)
    $small = Resize $plain (New-Object System.Drawing.Rectangle 0, 0, $ink.Width, $ink.Height) $w $h
    $upper = $icon.name.ToUpper()
    [void]$text.AppendLine("enum { TPAK_ICON_$($upper)_W=$w, TPAK_ICON_$($upper)_H=$h };")
    [void]$text.AppendLine("static const unsigned char tpak_icon_$($icon.name)[$($w * $h)]={")
    $values = New-Object System.Collections.Generic.List[string]
    for ($y = 0; $y -lt $h; ++$y) { for ($x = 0; $x -lt $w; ++$x) { $values.Add([string]$small.GetPixel($x, $y).A) } }
    for ($i = 0; $i -lt $values.Count; $i += 24) { [void]$text.AppendLine('    ' + (($values[$i..([Math]::Min($i + 23, $values.Count - 1))]) -join ',') + ',') }
    [void]$text.AppendLine('};')
    $source.Dispose(); $plain.Dispose(); $small.Dispose()
}
[System.IO.File]::WriteAllText($out, $text.ToString(), (New-Object System.Text.UTF8Encoding $false))
Write-Output $out
