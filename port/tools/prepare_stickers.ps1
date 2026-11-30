# prepare_stickers.ps1: los 8 stickers del chat de Netplay (modo STICKERS).
# Recorta cada dibujo de las hojas de port/assets/stickers (src_64.png,
# src_66.png: tarjetas de 4x2; src_laugh.png: uno solo), quita el fondo crema
# rellenando desde los bordes (el crema del pico, rodeado de la línea, se
# queda) y escribe sticker_N.png (transparente) y
# port/full/menu/ps2_stickers.h: RGBA a 52 px (el carrusel) y a 78 px (los
# cuadros de cada jugador, donde aparece lo enviado).
#   powershell -ExecutionPolicy Bypass -File port/tools/prepare_stickers.ps1
Add-Type -AssemblyName System.Drawing
Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition @'
using System; using System.Drawing; using System.Drawing.Imaging; using System.Collections.Generic;
public static class StickerCut {
    // Crema del fondo: claro y poco saturado.
    static bool Bg(int r,int g,int b){ int mx=Math.Max(r,Math.Max(g,b)),mn=Math.Min(r,Math.Min(g,b)); return mx>=215 && mx-mn<=40 && Math.Abs(r-245)+Math.Abs(g-242)+Math.Abs(b-232)<70; }
    public static Bitmap Cut(Bitmap src, Rectangle crop, int work, double fill, double sy, double sx){
        // A un tamaño de trabajo (el lado mayor, `work`), en ARGB.
        double k=(double)work/Math.Max(crop.Width,crop.Height);
        int w=(int)Math.Round(crop.Width*k*sx),h=(int)Math.Round(crop.Height*k*sy);   // sx, sy: estirado a lo ancho y a lo alto
        var bmp=new Bitmap(w,h,PixelFormat.Format32bppArgb);
        using(var g=Graphics.FromImage(bmp)){ g.InterpolationMode=System.Drawing.Drawing2D.InterpolationMode.HighQualityBicubic; g.PixelOffsetMode=System.Drawing.Drawing2D.PixelOffsetMode.HighQuality; g.DrawImage(src,new Rectangle(0,0,w,h),crop,GraphicsUnit.Pixel); }
        var d=bmp.LockBits(new Rectangle(0,0,w,h),ImageLockMode.ReadWrite,PixelFormat.Format32bppArgb);
        var px=new byte[w*h*4]; System.Runtime.InteropServices.Marshal.Copy(d.Scan0,px,0,px.Length);
        var seen=new bool[w*h]; var q=new Queue<int>();
        for(int x=0;x<w;x++){ q.Enqueue(x); q.Enqueue((h-1)*w+x); }
        for(int y=0;y<h;y++){ q.Enqueue(y*w); q.Enqueue(y*w+w-1); }
        while(q.Count>0){ int i=q.Dequeue(); if(seen[i])continue;
            int b=px[i*4],g=px[i*4+1],r=px[i*4+2]; if(!Bg(r,g,b))continue;
            seen[i]=true; px[i*4+3]=0; int x=i%w,y=i/w;
            if(x>0)q.Enqueue(i-1); if(x<w-1)q.Enqueue(i+1); if(y>0)q.Enqueue(i-w); if(y<h-1)q.Enqueue(i+w); }
        // El borde suave: lo que toca el fondo quitado y aún es claro, medio transparente.
        for(int y=1;y<h-1;y++)for(int x=1;x<w-1;x++){ int i=y*w+x; if(seen[i])continue;
            if(seen[i-1]||seen[i+1]||seen[i-w]||seen[i+w]){ int b=px[i*4],g=px[i*4+1],r=px[i*4+2]; int l=(r+g+b)/3; if(l>170)px[i*4+3]=(byte)Math.Max(0,Math.Min(255,(255-l)*3)); } }
        System.Runtime.InteropServices.Marshal.Copy(px,0,d.Scan0,px.Length); bmp.UnlockBits(d);
        // Recorte a lo dibujado y cuadrado, con un margen.
        int x0=w,y0=h,x1=-1,y1=-1;
        for(int y=0;y<h;y++)for(int x=0;x<w;x++)if(px[(y*w+x)*4+3]>16){ if(x<x0)x0=x; if(x>x1)x1=x; if(y<y0)y0=y; if(y>y1)y1=y; }
        // `fill` < 1: el dibujo más pequeño en el cuadro, apoyado abajo (como
        // los demás, cuyo cuerpo llega al borde de abajo).
        int side=(int)Math.Round((Math.Max(x1-x0+1,y1-y0+1)+6)/fill);
        var sq=new Bitmap(side,side,PixelFormat.Format32bppArgb);
        int oy=fill<1.0?side-(y1-y0+1)-3-y0:(side-(y1-y0+1))/2-y0;
        using(var g=Graphics.FromImage(sq)){ g.Clear(Color.Transparent); g.DrawImage(bmp,(side-(x1-x0+1))/2-x0,oy); }
        bmp.Dispose(); return sq;
    }
    public static Bitmap Scale(Bitmap s,int n){
        var o=new Bitmap(n,n,PixelFormat.Format32bppPArgb);
        using(var g=Graphics.FromImage(o)){ g.InterpolationMode=System.Drawing.Drawing2D.InterpolationMode.HighQualityBicubic; g.PixelOffsetMode=System.Drawing.Drawing2D.PixelOffsetMode.HighQuality; g.Clear(Color.Transparent); g.DrawImage(s,0,0,n,n); }
        var r=new Bitmap(n,n,PixelFormat.Format32bppArgb); using(var g=Graphics.FromImage(r)){ g.Clear(Color.Transparent); g.DrawImage(o,0,0); } o.Dispose(); return r;
    }
}
'@
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$dir = Join-Path (Split-Path -Parent $root) 'assets\stickers'
$out = Join-Path (Split-Path -Parent $root) 'full\menu\ps2_stickers.h'
# Las tarjetas de las hojas de 1024: columnas y filas (solo el dibujo, sin el texto).
$cols = @(34, 277, 519, 762); $cw = 228
$top = @(150, 240); $bot = @(585, 230)
function Card($c, $row) { $y = if ($row) { $bot } else { $top }; New-Object System.Drawing.Rectangle $cols[$c], $y[0], $cw, $y[1] }
# El orden de la cuadrícula: hola, adiós, risa, orgulloso / pulgar arriba, pulgar abajo, triste, enfadado.
$list = @(
    @('hola', 'src_64.png', (Card 0 0)),
    @('adios', 'src_64.png', (Card 1 0)),
    @('risa', 'src_laugh.png', (New-Object System.Drawing.Rectangle 60, 100, 900, 800), 0.99, 1.28, 1.12),
    @('orgulloso', 'src_64.png', (Card 1 1)),
    @('pulgar_arriba', 'src_64.png', (Card 2 1)),
    @('pulgar_abajo', 'src_64.png', (Card 3 1)),
    @('triste', 'src_64.png', (Card 0 1)),
    @('enfadado', 'src_66.png', (Card 0 1))
)
$names = @(); $b64 = New-Object System.Text.StringBuilder; $b96 = New-Object System.Text.StringBuilder
$i = 0
foreach ($s in $list) {
    $src = [System.Drawing.Bitmap]::FromFile((Join-Path $dir $s[1]))
    # Adiós: sin el destello de arriba a la derecha (ahí va el texto "Bye!").
    if ($s[0] -eq 'adios') {
        $copy = New-Object System.Drawing.Bitmap $src; $src.Dispose(); $src = $copy
        $gg = [System.Drawing.Graphics]::FromImage($src)
        $bg = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(245, 242, 232))
        $gg.FillRectangle($bg, 410, 154, 80, 61)   # las puntas de arriba y de los lados
        $gg.FillRectangle($bg, 436, 214, 32, 32)   # la punta de abajo, sin tocar la cabeza
        $gg.Dispose()
    }
    $fill = if ($s.Count -gt 3) { $s[3] } else { 1.0 }
    $sy = if ($s.Count -gt 4) { $s[4] } else { 1.0 }
    $sx = if ($s.Count -gt 5) { $s[5] } else { 1.0 }
    $cut = [StickerCut]::Cut($src, $s[2], 384, $fill, $sy, $sx)
    $src.Dispose()
    $cut.Save((Join-Path $dir "sticker_$i.png"), [System.Drawing.Imaging.ImageFormat]::Png)
    foreach ($pair in @(@(52, $b64), @(78, $b96))) {
        $n = $pair[0]; $sb = $pair[1]
        $sm = [StickerCut]::Scale($cut, $n)
        [void]$sb.Append("`n  { /* $($s[0]) */")
        for ($y = 0; $y -lt $n; $y++) { [void]$sb.Append("`n    "); for ($x = 0; $x -lt $n; $x++) { $p = $sm.GetPixel($x, $y); [void]$sb.Append("$($p.R),$($p.G),$($p.B),$($p.A),") } }
        [void]$sb.Append("`n  },")
        $sm.Dispose()
    }
    $cut.Dispose(); $names += $s[0]; $i++
}
$h = New-Object System.Text.StringBuilder
[void]$h.AppendLine('/* Generado por port/tools/prepare_stickers.ps1 desde port/assets/stickers: los 8')
[void]$h.AppendLine(' * stickers del chat de Netplay (RGBA), a 52 px para el carrusel y a 78 px')
[void]$h.AppendLine(" * para los cuadros de cada jugador. Orden: $($names -join ', '). */")
[void]$h.AppendLine('#ifndef PS2_STICKERS_INCLUDED')
[void]$h.AppendLine('#define PS2_STICKERS_INCLUDED')
[void]$h.AppendLine('enum { PS2_STICKER_COUNT=8, PS2_STICKER_SMALL=52, PS2_STICKER_BIG=78 };')
[void]$h.Append('static const unsigned char ps2_sticker_small[8][52*52*4]={'); [void]$h.Append($b64.ToString()); [void]$h.AppendLine("`n};")
[void]$h.Append('static const unsigned char ps2_sticker_big[8][78*78*4]={'); [void]$h.Append($b96.ToString()); [void]$h.AppendLine("`n};")
[void]$h.AppendLine('#endif')
[System.IO.File]::WriteAllText($out, $h.ToString(), (New-Object System.Text.UTF8Encoding $false))
"ps2_stickers.h: $($names.Count) stickers"
