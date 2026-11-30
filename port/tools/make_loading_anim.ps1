# Convierte el GIF del Pikachu de la pantalla de carga (port/assets/3ds/src/
# pikachu-carga.gif, 180x160 sobre negro) en port/assets/3ds/loading_anim.bin,
# que build_full.py incrusta con bin2s y ps2_loading.c dibuja.
#
# El GIF es pixel art ampliado ~4x: se reduce (Scale) tomando el píxel más
# cercano, sin filtrar, y se recorta a la caja común de los cuadros.
#
# Formato (little endian): "PKLA", u16 ancho, alto, cuadros, colores;
# u16 duración en ms de cada cuadro; paleta R,G,B; y cada cuadro con un índice
# por píxel en el orden del framebuffer de 3DS (por columnas, de abajo arriba).
# El índice 0 es el negro del fondo.
param(
    [string]$Src = (Join-Path $PSScriptRoot '..\assets\3ds\src\pikachu-carga.gif'),
    [string]$Out = (Join-Path $PSScriptRoot '..\assets\3ds\loading_anim.bin'),
    [double]$Scale = 0.35,    # 0.5 era la mitad del GIF; 0.425 = 15 % menos; 0.35, un poco más pequeño (61x46)
    [string]$Preview = ''
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
public static class LoadingAnim {
    public static string Convert(string src, string dst, double scale, string preview) {
        using (Image gif = Image.FromFile(src)) {
            FrameDimension dim = new FrameDimension(gif.FrameDimensionsList[0]);
            int n = gif.GetFrameCount(dim);
            byte[] delays = gif.GetPropertyItem(0x5100).Value;
            int sw = (int)Math.Round(gif.Width * scale), sh = (int)Math.Round(gif.Height * scale);
            int[][] frames = new int[n][];
            int x0 = sw, y0 = sh, x1 = -1, y1 = -1;
            for (int f = 0; f < n; ++f) {
                gif.SelectActiveFrame(dim, f);
                frames[f] = new int[sw * sh];
                using (Bitmap b = new Bitmap(gif))
                    for (int y = 0; y < sh; ++y) for (int x = 0; x < sw; ++x) {
                        Color c = b.GetPixel(Math.Min(gif.Width - 1, (int)((x + 0.5) / scale)), Math.Min(gif.Height - 1, (int)((y + 0.5) / scale)));
                        bool back = c.A < 128 || c.R + c.G + c.B <= 24;
                        frames[f][y * sw + x] = back ? 0 : (c.R << 16 | c.G << 8 | c.B);
                        if (!back) { if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y; }
                    }
            }
            int w = x1 - x0 + 1, h = y1 - y0 + 1;
            List<int> palette = new List<int>(); palette.Add(0);
            Dictionary<int, int> index = new Dictionary<int, int>(); index[0] = 0;
            foreach (int[] fr in frames) foreach (int c in fr)
                if (!index.ContainsKey(c)) { index[c] = palette.Count; palette.Add(c); }
            if (palette.Count > 256) throw new Exception("mas de 256 colores: " + palette.Count);
            using (BinaryWriter o = new BinaryWriter(File.Create(dst))) {
                o.Write(new byte[] { (byte)'P', (byte)'K', (byte)'L', (byte)'A' });
                o.Write((ushort)w); o.Write((ushort)h); o.Write((ushort)n); o.Write((ushort)palette.Count);
                for (int f = 0; f < n; ++f) {
                    int ms = BitConverter.ToInt32(delays, f * 4) * 10;
                    o.Write((ushort)(ms < 20 ? 100 : ms));   /* 0 o 1 cs: lo que hacen los navegadores */
                }
                foreach (int c in palette) { o.Write((byte)(c >> 16)); o.Write((byte)(c >> 8)); o.Write((byte)c); }
                for (int f = 0; f < n; ++f)
                    for (int x = 0; x < w; ++x) for (int y = h - 1; y >= 0; --y)
                        o.Write((byte)index[frames[f][(y + y0) * sw + x + x0]]);
            }
            if (!string.IsNullOrEmpty(preview))
                using (Bitmap sheet = new Bitmap(w * n, h)) {
                    for (int f = 0; f < n; ++f) for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x)
                        sheet.SetPixel(f * w + x, y, Color.FromArgb(unchecked((int)0xff000000) | frames[f][(y + y0) * sw + x + x0]));
                    sheet.Save(preview, ImageFormat.Png);
                }
            return w + "x" + h + ", " + n + " cuadros, " + palette.Count + " colores";
        }
    }
}
'@
$r = [LoadingAnim]::Convert((Resolve-Path $Src).Path, [IO.Path]::GetFullPath($Out), $Scale, $Preview)
Write-Host "loading_anim.bin: $r"
