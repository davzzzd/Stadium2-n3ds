# Genera el arte del banner y del icono de 3DS a partir de port/assets/3ds/src:
#   logo.png      logo sobre fondo blanco (se recorta el fondo y se conserva la sombra)
#   gradient.png  degradado dorado -> blanco -> azul que va detrás del logo
#   icon.jpg      imagen cuadrada del icono
# Salida en port/assets/3ds: banner_logo.png (320x256) y banner_back.png
# (192x256), las dos capas del banner, e icon.png (48x48).
param(
    [string]$Src = (Join-Path $PSScriptRoot '..\assets\3ds\src'),
    [string]$Out = (Join-Path $PSScriptRoot '..\assets\3ds')
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;

public static class BannerArt {
    static int[] Load(string path, out int w, out int h) {
        using (var src = new Bitmap(path))
        using (var bmp = new Bitmap(src.Width, src.Height, PixelFormat.Format32bppArgb)) {
            using (var g = Graphics.FromImage(bmp)) g.DrawImage(src, 0, 0, src.Width, src.Height);
            w = bmp.Width; h = bmp.Height;
            var px = new int[w * h];
            var d = bmp.LockBits(new Rectangle(0, 0, w, h), ImageLockMode.ReadOnly, PixelFormat.Format32bppArgb);
            Marshal.Copy(d.Scan0, px, 0, px.Length);
            bmp.UnlockBits(d);
            return px;
        }
    }
    static Bitmap ToBitmap(int[] px, int w, int h) {
        var bmp = new Bitmap(w, h, PixelFormat.Format32bppArgb);
        var d = bmp.LockBits(new Rectangle(0, 0, w, h), ImageLockMode.WriteOnly, PixelFormat.Format32bppArgb);
        Marshal.Copy(px, 0, d.Scan0, px.Length);
        bmp.UnlockBits(d);
        return bmp;
    }
    static Bitmap Resize(Image src, int w, int h) {
        var bmp = new Bitmap(w, h, PixelFormat.Format32bppArgb);
        using (var g = Graphics.FromImage(bmp))
        using (var ia = new ImageAttributes()) {
            g.InterpolationMode = InterpolationMode.HighQualityBicubic;
            g.PixelOffsetMode = PixelOffsetMode.HighQuality;
            g.CompositingQuality = CompositingQuality.HighQuality;
            ia.SetWrapMode(WrapMode.TileFlipXY);
            g.DrawImage(src, new Rectangle(0, 0, w, h), 0, 0, src.Width, src.Height, GraphicsUnit.Pixel, ia);
        }
        return bmp;
    }

    // Quita el fondo blanco: relleno desde los bordes por píxeles grises claros
    // (fondo y sombra), que pasan a negro con alfa = oscuridad.
    public static Bitmap CutLogo(string path) {
        int w, h;
        var px = Load(path, out w, out h);
        var seen = new bool[w * h];
        var q = new Queue<int>();
        Action<int> push = i => {
            if (seen[i]) return;
            int c = px[i], r = (c >> 16) & 255, g = (c >> 8) & 255, b = c & 255;
            int mn = Math.Min(r, Math.Min(g, b)), mx = Math.Max(r, Math.Max(g, b));
            if (mx - mn > 24 || mn < 96) return;
            seen[i] = true; q.Enqueue(i);
        };
        for (int x = 0; x < w; x++) { push(x); push((h - 1) * w + x); }
        for (int y = 0; y < h; y++) { push(y * w); push(y * w + w - 1); }
        while (q.Count > 0) {
            int i = q.Dequeue(), x = i % w, y = i / w;
            int c = px[i];
            int mn = Math.Min((c >> 16) & 255, Math.Min((c >> 8) & 255, c & 255));
            px[i] = (255 - mn) << 24;
            if (x > 0) push(i - 1);
            if (x < w - 1) push(i + 1);
            if (y > 0) push(i - w);
            if (y < h - 1) push(i + w);
        }
        return ToBitmap(px, w, h);
    }

    // Dos capas de 256x128 para el modelo del banner: el óvalo de color (detrás)
    // y el logo (delante). Comparten un atlas de 512x256: el logo, que necesita
    // nitidez, ocupa 320x256; el óvalo, que es un degradado suave, 192x256
    // (su plano mide el doble de ancho que de alto, así que se guarda estirado).
    public static void Banner(string logoPath, string gradPath, string outDir) {
        const int W = 192, H = 256, LW = 320, LH = 256;
        var px = new int[W * H];
        using (var gsrc = new Bitmap(gradPath)) {
        // Franja central del degradado, con la proporción 2:1 del plano.
        int ch = Math.Min(gsrc.Height, gsrc.Width / 2), cw = ch * 2;
        using (var crop = gsrc.Clone(new Rectangle((gsrc.Width - cw) / 2, (gsrc.Height - ch) / 2, cw, ch), PixelFormat.Format32bppArgb))
        using (var grad = Resize(crop, W, H)) {
            // El cuerpo del óvalo deja margen en la textura para el resplandor:
            // d = 1 es el borde del cuerpo y el halo se apaga en d = HALO.
            const double rx = 0.414 * W, ry = 0.414 * H, HALO = 1.19, EDGE = 0.06, GLOW = 0.6;
            for (int y = 0; y < H; y++)
                for (int x = 0; x < W; x++) {
                    double dx = (x + 0.5 - W / 2.0) / rx, dy = (y + 0.5 - H / 2.0) / ry;
                    double d = Math.Sqrt(dx * dx + dy * dy);
                    if (d >= HALO) continue;
                    Color c = grad.GetPixel(x, y);
                    // Cuerpo: borde suave y un filo de luz que se desvanece hacia dentro.
                    double t = Math.Max(0, Math.Min(1, (1.0 - d) / EDGE));
                    double body = t * t * (3 - 2 * t);
                    double rim = d <= 1 ? 0.45 * Math.Exp(-Math.Pow((1 - d) / 0.09, 2)) : 0;
                    // Halo: el color del degradado aclarado, que cae hacia fuera.
                    double g = d <= 1 ? 1 : (HALO - d) / (HALO - 1);
                    double halo = GLOW * g * g;
                    double a = body + (1 - body) * halo;
                    int[] rgb = { c.R, c.G, c.B };
                    for (int k = 0; k < 3; k++) {
                        double bodyC = rgb[k] + (255 - rgb[k]) * rim;
                        double haloC = rgb[k] + (255 - rgb[k]) * 0.7;
                        rgb[k] = (int)Math.Round((bodyC * body + haloC * halo * (1 - body)) / a);
                    }
                    px[y * W + x] = ((int)Math.Round(a * 255) << 24) | (rgb[0] << 16) | (rgb[1] << 8) | rgb[2];
                }
        }
        }
        using (var back = ToBitmap(px, W, H))
        using (var front = new Bitmap(LW, LH, PixelFormat.Format32bppArgb))
        using (var logo = CutLogo(logoPath)) {
            double s = Math.Min((LW - 4.0) / logo.Width, (LH - 4.0) / logo.Height);
            int lw = (int)Math.Round(logo.Width * s), lh = (int)Math.Round(logo.Height * s);
            using (var small = Resize(logo, lw, lh))
            using (var g = Graphics.FromImage(front))
                g.DrawImageUnscaled(small, (LW - lw) / 2, (LH - lh) / 2);
            back.Save(outDir + "\\banner_back.png", ImageFormat.Png);
            front.Save(outDir + "\\banner_logo.png", ImageFormat.Png);
        }
    }

    public static void Icon(string srcPath, string outPath, int size) {
        using (var src = new Bitmap(srcPath))
        using (var bmp = Resize(src, size, size))
            bmp.Save(outPath, ImageFormat.Png);
    }
}
'@
$Src = (Resolve-Path $Src).Path
$Out = (Resolve-Path $Out).Path
[BannerArt]::Banner("$Src\logo.png", "$Src\gradient.png", $Out)
[BannerArt]::Icon("$Src\icon.jpg", "$Out\icon.png", 48)
"banner_back.png, banner_logo.png e icon.png generados en $Out"
