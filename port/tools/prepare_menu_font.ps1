# Letra del menú del port (estilo Pokégear) desde un TTF: un atlas como el de
# Press Start 2P (port/full/menu/ps2_pixel_font.h), con cuatro tamaños --
# pequeño, mediano, grande y la hora del reloj -- y la cobertura de cada píxel.
#
#   powershell -ExecutionPolicy Bypass -File port/tools/prepare_menu_font.ps1 `
#       -Font "ruta\letra.ttf" -Out port\full\menu\ps2_menu_font_x.h -Sizes "8,16,16,40" [-Smooth]
#       [-Bold "negrita.ttf" -BoldSizes "2,3"]  (esos tamaños, por su índice, de la negrita)
#       [-Clock "reloj.ttf"]                    (el tamaño de la hora, el 3, de otra letra)
#
# Cada glifo va desde lo alto de las mayúsculas hasta la fila más baja de los
# descendentes, todos de la misma altura (las tildes las dibuja el menú). Sin
# -Smooth, cada píxel es tinta o fondo (letras de píxel); con -Smooth guarda
# el suavizado (letras vectoriales).
param(
    [Parameter(Mandatory=$true)][string]$Font,
    [Parameter(Mandatory=$true)][string]$Out,
    [string]$Sizes = "8,16,16,40",
    [string]$Bold = "",
    [string]$BoldSizes = "",
    [string]$Clock = "",
    [switch]$Smooth
)
Add-Type -AssemblyName System.Drawing
Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.Drawing.Text;
using System.Runtime.InteropServices;
using System.Text;
public static class MenuFont {
    static StringFormat Format() {
        var f = (StringFormat)StringFormat.GenericTypographic.Clone();
        f.FormatFlags |= StringFormatFlags.MeasureTrailingSpaces;
        return f;
    }
    // Coverage of `text` drawn at (pad, pad), red channel, width x height.
    static byte[] Render(Font font, string text, int w, int h, bool smooth) {
        using (var b = new Bitmap(w, h, PixelFormat.Format32bppArgb)) {
            using (var g = Graphics.FromImage(b)) {
                g.Clear(Color.Black);
                g.TextRenderingHint = smooth ? TextRenderingHint.AntiAliasGridFit : TextRenderingHint.SingleBitPerPixelGridFit;
                g.DrawString(text, font, Brushes.White, 0, 0, Format());
            }
            var data = b.LockBits(new Rectangle(0, 0, w, h), ImageLockMode.ReadOnly, PixelFormat.Format32bppArgb);
            var raw = new byte[data.Stride * h];
            Marshal.Copy(data.Scan0, raw, 0, raw.Length);
            b.UnlockBits(data);
            var outp = new byte[w * h];
            for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) outp[y * w + x] = raw[y * data.Stride + x * 4 + 2];
            return outp;
        }
    }
    // El estilo que trae el archivo: una negrita o una cursiva sueltas no tienen "Regular".
    static FontStyle StyleOf(FontFamily f) {
        foreach (var st in new[] { FontStyle.Regular, FontStyle.Bold, FontStyle.Italic, FontStyle.Bold | FontStyle.Italic })
            if (f.IsStyleAvailable(st)) return st;
        return FontStyle.Regular;
    }
    static void InkRows(byte[] p, int w, int h, out int top, out int bottom) {
        top = -1; bottom = -1;
        for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) if (p[y * w + x] >= 128) { if (top < 0) top = y; bottom = y; break; }
    }
    public static string Build(string path, string boldPath, int[] boldIdx, string clockPath, int[] sizes, bool smooth, out string notes) {
        var pfc = new PrivateFontCollection();
        pfc.AddFontFile(path);
        var family = pfc.Families[0];
        // Con -Bold, los tamaños de -BoldSizes (índices) salen de la otra letra.
        FontFamily boldFamily = family;
        if (!string.IsNullOrEmpty(boldPath)) { var bpc = new PrivateFontCollection(); bpc.AddFontFile(boldPath); boldFamily = bpc.Families[0]; }
        // Con -Clock, el tamaño 3 (la hora) sale de otra letra.
        FontFamily clockFamily = null;
        if (!string.IsNullOrEmpty(clockPath)) { var cpc = new PrivateFontCollection(); cpc.AddFontFile(clockPath); clockFamily = cpc.Families[0]; }
        var st0 = StyleOf(family); int em = family.GetEmHeight(st0), asc = family.GetCellAscent(st0), desc = family.GetCellDescent(st0);
        var glyphs = new List<string>();
        var bitmap = new List<byte>();
        var noteText = new StringBuilder();
        using (var mb = new Bitmap(1, 1)) using (var measure = Graphics.FromImage(mb)) {
            measure.TextRenderingHint = smooth ? TextRenderingHint.AntiAliasGridFit : TextRenderingHint.SingleBitPerPixelGridFit;
            for (int si = 0; si < sizes.Length; ++si) {
                int px = sizes[si];
                var fam = si == 3 && clockFamily != null ? clockFamily :
                          boldIdx != null && Array.IndexOf(boldIdx, si) >= 0 ? boldFamily : family;
                using (var font = new Font(fam, px, StyleOf(fam), GraphicsUnit.Pixel)) {
                    int lineH = (int)Math.Ceiling(px * (double)(asc + desc) / em) + 4;
                    int ct, cb, dt, db;
                    InkRows(Render(font, "H", px * 2, lineH, smooth), px * 2, lineH, out ct, out cb);
                    InkRows(Render(font, "gjpqy", px * 6, lineH, smooth), px * 6, lineH, out dt, out db);
                    int top = ct, baseline = cb + 1, bottom = Math.Max(baseline, db + 1), height = bottom - top;
                    noteText.AppendFormat(" *   {0} px: mayusculas {1}, alto {2}\n", px, baseline - top, height);
                    var set = new List<string>();
                    for (int code = 32; code <= 126; ++code) {
                        string ch = ((char)code).ToString();
                        int advance = (int)Math.Round(measure.MeasureString(ch, font, 1000, Format()).Width);
                        if (advance < 1) advance = (px + 1) / 2;
                        if (code == 32 && advance < px * 2 / 5) advance = px * 2 / 5;   // algunas letras miden el espacio casi nulo
                        int w = advance;
                        var cov = Render(font, ch, w + 2, lineH, smooth);
                        int start = bitmap.Count;
                        for (int y = top; y < bottom; ++y) for (int x = 0; x < w; ++x) {
                            byte v = cov[y * (w + 2) + x];
                            bitmap.Add(smooth ? v : (byte)(v >= 128 ? 255 : 0));
                        }
                        set.Add("{" + start + "," + w + "," + height + "," + advance + "}");
                    }
                    glyphs.Add("{\n    " + string.Join(",", set) + "\n}");
                }
            }
        }
        notes = noteText.ToString();
        var text = new StringBuilder();
        text.AppendFormat("/* Generado por port/tools/prepare_menu_font.ps1: {0}, {1} px{2}.\n", family.Name,
                          string.Join("/", Array.ConvertAll(sizes, s => s.ToString())), smooth ? ", suavizada" : "");
        text.Append(notes);
        text.Append(" * Tamaños: 0 pequeño, 1 mediano, 2 grande, 3 la hora. Códigos 32-126. */\n");
        text.Append("typedef struct { unsigned offset; unsigned char width,height,advance; } PixGlyph;\n");
        text.AppendFormat("#define PIX_FONT_SIZES {0}\n#define PIX_CLOCK_FONT 3\n#define PIX_CLOCK_SCALE 1\n#define PIX_TITLE_SCALE 1\n", sizes.Length);
        text.AppendFormat("static const PixGlyph pix_glyphs[{0}][95]={{\n", sizes.Length);
        text.Append(string.Join(",\n", glyphs));
        text.Append("\n};\nstatic const unsigned char pix_font_bitmap[]={\n");
        for (int i = 0; i < bitmap.Count; i += 32) {
            text.Append("    ");
            for (int j = i; j < Math.Min(i + 32, bitmap.Count); ++j) { text.Append(bitmap[j]); text.Append(','); }
            text.Append('\n');
        }
        text.Append("};\n");
        return text.ToString();
    }
}
'@
$sizeList = [int[]]($Sizes -split ',' | ForEach-Object { [int]$_.Trim() })
$notes = ''
$boldPath = if ($Bold) { (Resolve-Path $Bold).Path } else { "" }
$boldIdx = if ($BoldSizes) { [int[]]($BoldSizes -split ',' | ForEach-Object { [int]$_.Trim() }) } else { [int[]]@() }
$clockPath = if ($Clock) { (Resolve-Path $Clock).Path } else { "" }
$header = [MenuFont]::Build((Resolve-Path $Font).Path, $boldPath, $boldIdx, $clockPath, $sizeList, [bool]$Smooth, [ref]$notes)
[System.IO.File]::WriteAllText([System.IO.Path]::GetFullPath($Out), $header, (New-Object System.Text.UTF8Encoding $false))
Write-Output $notes
