# Glifos japoneses del menú del port (versión japonesa), en los mismos tamaños
# que ps2_menu_font.h. Los caracteres salen de port/build/menu-ja-chars.txt
# (port/tools/menu_ja.py), la letra es Noto Sans JP (SIL OFL 1.1).
#
#   powershell -ExecutionPolicy Bypass -File port/tools/prepare_menu_font_ja.ps1 `
#       -Font "NotoSansJP.ttf" -Chars port/build/menu-ja-chars.txt -Out port/full/menu/ps2_menu_font_ja.h `
#       -Sizes "13,17,29,106,22,18,52,22" -BoldSizes "2,4,5" -Skip "3"
#
# Cada glifo termina en la fila más baja de los descendentes, como los de
# Arial (pix_yoff lo apoya al pie de la celda); empieza en lo alto de la tinta
# de los kanji, así que puede sobresalir por encima de la celda latina. -Skip:
# tamaños sin glifos japoneses (la hora, solo cifras).
param(
    [Parameter(Mandatory=$true)][string]$Font,
    [Parameter(Mandatory=$true)][string]$Chars,
    [Parameter(Mandatory=$true)][string]$Out,
    [string]$Sizes = "13,17,29,106,22,18,52,22",
    [string]$BoldSizes = "",
    [string]$Skip = ""
)
Add-Type -AssemblyName System.Drawing
Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Imaging;
using System.Drawing.Text;
using System.Runtime.InteropServices;
using System.Text;
public static class MenuFontJa {
    static StringFormat Format() {
        var f = (StringFormat)StringFormat.GenericTypographic.Clone();
        f.FormatFlags |= StringFormatFlags.MeasureTrailingSpaces;
        return f;
    }
    static byte[] Render(Font font, string text, int w, int h) {
        using (var b = new Bitmap(w, h, PixelFormat.Format32bppArgb)) {
            using (var g = Graphics.FromImage(b)) {
                g.Clear(Color.Black);
                g.TextRenderingHint = TextRenderingHint.AntiAliasGridFit;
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
    static void InkRows(byte[] p, int w, int h, out int top, out int bottom) {
        top = -1; bottom = -1;
        for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) if (p[y * w + x] >= 96) { if (top < 0) top = y; bottom = y; break; }
    }
    public static string Build(string path, string chars, int[] sizes, int[] bold, int[] skip, out string notes) {
        var pfc = new PrivateFontCollection();
        pfc.AddFontFile(path);
        var family = pfc.Families[0];
        var codes = new List<int>();
        foreach (var ch in chars) if (ch > 0xFF && !codes.Contains(ch)) codes.Add(ch);
        codes.Sort();
        var glyphs = new List<string>();
        var bitmap = new List<byte>();
        var noteText = new StringBuilder();
        using (var mb = new Bitmap(1, 1)) using (var measure = Graphics.FromImage(mb)) {
            measure.TextRenderingHint = TextRenderingHint.AntiAliasGridFit;
            for (int si = 0; si < sizes.Length; ++si) {
                var set = new List<string>();
                if (Array.IndexOf(skip, si) >= 0) {
                    foreach (var c in codes) set.Add("{0,0,0,0}");
                    glyphs.Add("{" + string.Join(",", set) + "}");
                    continue;
                }
                int px = sizes[si];
                var style = Array.IndexOf(bold, si) >= 0 ? FontStyle.Bold : FontStyle.Regular;
                using (var font = new Font(family, px, style, GraphicsUnit.Pixel)) {
                    int lineH = px * 2;
                    int kt, kb, dt, db;
                    InkRows(Render(font, "国語漢", px * 4, lineH), px * 4, lineH, out kt, out kb);
                    InkRows(Render(font, "gjpqy", px * 6, lineH), px * 6, lineH, out dt, out db);
                    int top = kt, bottom = Math.Max(kb + 1, db + 1), height = bottom - top;
                    noteText.AppendFormat(" *   {0} px: alto {1}\n", px, height);
                    foreach (var code in codes) {
                        string ch = ((char)code).ToString();
                        int advance = (int)Math.Round(measure.MeasureString(ch, font, 1000, Format()).Width);
                        if (advance < 1) advance = px;
                        int w = advance;
                        var cov = Render(font, ch, w + 2, lineH);
                        int start = bitmap.Count;
                        for (int y = top; y < bottom; ++y) for (int x = 0; x < w; ++x) bitmap.Add(cov[y * (w + 2) + x]);
                        set.Add("{" + start + "," + w + "," + height + "," + advance + "}");
                    }
                }
                glyphs.Add("{\n    " + string.Join(",", set) + "\n}");
            }
        }
        notes = noteText.ToString();
        var text = new StringBuilder();
        text.AppendFormat("/* Generado por port/tools/prepare_menu_font_ja.ps1: {0} (SIL OFL 1.1), {1} px.\n", family.Name,
                          string.Join("/", Array.ConvertAll(sizes, s => s.ToString())));
        text.Append(notes);
        text.Append(" * Caracteres de port/tools/menu_ja.py; pix_glyph los busca por codigo. */\n");
        text.AppendFormat("#define PIX_JA_COUNT {0}\n", codes.Count);
        text.Append("static const unsigned short pix_ja_codes[PIX_JA_COUNT]={");
        text.Append(string.Join(",", codes.ConvertAll(c => "0x" + c.ToString("X4"))));
        text.Append("};\n");
        text.AppendFormat("static const PixGlyph pix_ja_glyphs[{0}][PIX_JA_COUNT]={{\n", sizes.Length);
        text.Append(string.Join(",\n", glyphs));
        text.Append("\n};\nstatic const unsigned char pix_ja_bitmap[]={\n");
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
$boldIdx = if ($BoldSizes) { [int[]]($BoldSizes -split ',' | ForEach-Object { [int]$_.Trim() }) } else { [int[]]@() }
$skipIdx = if ($Skip) { [int[]]($Skip -split ',' | ForEach-Object { [int]$_.Trim() }) } else { [int[]]@() }
$chars = [System.IO.File]::ReadAllText((Resolve-Path $Chars).Path, [System.Text.Encoding]::UTF8)
$notes = ''
$header = [MenuFontJa]::Build((Resolve-Path $Font).Path, $chars, $sizeList, $boldIdx, $skipIdx, [ref]$notes)
[System.IO.File]::WriteAllText([System.IO.Path]::GetFullPath($Out), $header, (New-Object System.Text.UTF8Encoding $false))
Write-Output $notes
