# prepare_chat_icons.ps1: los dos botones del chat de la partida en red (chat
# encendido: el globo con la cara; apagado: la X roja), de la imagen con los
# dos sobre blanco o transparente (port/assets/tpak-menu/chat/chat_buttons.webp), recortados,
# sin el fondo y reducidos, como RGBA en port/full/menu/ps2_chat_icons.h.
#   powershell -ExecutionPolicy Bypass -File port/tools/prepare_chat_icons.ps1 [-Size 38]
param([int]$Size = 38)
Add-Type -AssemblyName PresentationCore
Add-Type -AssemblyName WindowsBase
Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Text;
public static class ChatIcons {
    // px: BGRA de w x h. Devuelve el .h con los dos iconos de size x size.
    public static string Build(byte[] px, int w, int h, int size) {
        // 1. El fondo: lo blanco unido a los bordes de la imagen.
        var bg = new bool[w * h];
        var stack = new Stack<int>();
        // Blanco o transparente (la imagen puede traer el fondo de las dos formas).
        Func<int, bool> white = i => px[i * 4 + 3] < 128 || (px[i * 4] >= 232 && px[i * 4 + 1] >= 232 && px[i * 4 + 2] >= 232);
        for (int x = 0; x < w; ++x) { stack.Push(x); stack.Push((h - 1) * w + x); }
        for (int y = 0; y < h; ++y) { stack.Push(y * w); stack.Push(y * w + w - 1); }
        while (stack.Count > 0) {
            int i = stack.Pop();
            if (bg[i] || !white(i)) continue;
            bg[i] = true;
            int x = i % w, y = i / w;
            if (x > 0) stack.Push(i - 1);
            if (x < w - 1) stack.Push(i + 1);
            if (y > 0) stack.Push(i - w);
            if (y < h - 1) stack.Push(i + w);
        }
        // El halo claro del borde: tres píxeles menos de icono.
        for (int pass = 0; pass < 3; ++pass) {
            var next = (bool[])bg.Clone();
            for (int y = 1; y < h - 1; ++y) for (int x = 1; x < w - 1; ++x) {
                int i = y * w + x;
                if (!bg[i] && (bg[i - 1] || bg[i + 1] || bg[i - w] || bg[i + w])) next[i] = true;
            }
            bg = next;
        }
        // 2. Los dos iconos: tramos de columnas con algo dentro.
        var runs = new List<int[]>();
        int start = -1;
        for (int x = 0; x <= w; ++x) {
            bool any = false;
            if (x < w) for (int y = 0; y < h; ++y) if (!bg[y * w + x]) { any = true; break; }
            if (any && start < 0) start = x;
            if (!any && start >= 0) { if (x - start >= 20) runs.Add(new[] { start, x }); start = -1; }
        }
        if (runs.Count != 2) throw new Exception("Se esperaban dos iconos y hay " + runs.Count);
        var text = new StringBuilder();
        text.Append("/* Generado por port/tools/prepare_chat_icons.ps1: los botones del chat (RGBA). */\n");
        text.AppendFormat("enum {{ CHAT_ICON_SIZE={0} }};\n", size);
        string[] names = { "chat_icon_on_rgba", "chat_icon_off_rgba" };
        for (int k = 0; k < 2; ++k) {
            int x0 = runs[k][0], x1 = runs[k][1], y0 = h, y1 = 0;
            for (int y = 0; y < h; ++y) for (int x = x0; x < x1; ++x) if (!bg[y * w + x]) { if (y < y0) y0 = y; if (y + 1 > y1) y1 = y + 1; }
            // Un cuadrado centrado en el icono.
            int side = Math.Max(x1 - x0, y1 - y0);
            double cx = (x0 + x1) / 2.0, cy = (y0 + y1) / 2.0, sx0 = cx - side / 2.0, sy0 = cy - side / 2.0, step = (double)side / size;
            text.AppendFormat("static const unsigned char {0}[CHAT_ICON_SIZE*CHAT_ICON_SIZE*4]={{\n", names[k]);
            for (int j = 0; j < size; ++j) {
                for (int i = 0; i < size; ++i) {
                    // La media del cuadro de origen, con el color pesado por su alfa.
                    int ax0 = (int)Math.Floor(sx0 + i * step), ax1 = (int)Math.Ceiling(sx0 + (i + 1) * step);
                    int ay0 = (int)Math.Floor(sy0 + j * step), ay1 = (int)Math.Ceiling(sy0 + (j + 1) * step);
                    double r = 0, g = 0, b = 0, a = 0; int n = 0;
                    for (int y = ay0; y < ay1; ++y) for (int x = ax0; x < ax1; ++x) {
                        ++n;
                        if (x < 0 || y < 0 || x >= w || y >= h || bg[y * w + x]) continue;
                        int p = (y * w + x) * 4;
                        double pa = px[p + 3] / 255.0;
                        b += px[p] * pa; g += px[p + 1] * pa; r += px[p + 2] * pa; a += pa;
                    }
                    int oa = n > 0 ? (int)Math.Round(a * 255.0 / n) : 0;
                    int or = a > 0 ? (int)Math.Round(r / a) : 0, og = a > 0 ? (int)Math.Round(g / a) : 0, ob = a > 0 ? (int)Math.Round(b / a) : 0;
                    text.AppendFormat("{0},{1},{2},{3},", or, og, ob, oa);
                }
                text.Append('\n');
            }
            text.Append("};\n");
        }
        return text.ToString();
    }
}
'@
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$port = Split-Path -Parent $root
$src = Join-Path $port 'assets\tpak-menu\chat\chat_buttons.webp'
$out = Join-Path $port 'full\menu\ps2_chat_icons.h'
$fs = [System.IO.File]::OpenRead($src)
$dec = [System.Windows.Media.Imaging.BitmapDecoder]::Create($fs, 'PreservePixelFormat', 'OnLoad')
$fs.Close()
$bmp = New-Object System.Windows.Media.Imaging.FormatConvertedBitmap($dec.Frames[0], [System.Windows.Media.PixelFormats]::Bgra32, $null, 0)
$w = $bmp.PixelWidth; $h = $bmp.PixelHeight
$px = New-Object byte[] ($w * $h * 4)
$bmp.CopyPixels($px, $w * 4, 0)
$header = [ChatIcons]::Build($px, $w, $h, $Size)
[System.IO.File]::WriteAllText($out, $header, (New-Object System.Text.UTF8Encoding $false))
Write-Output "$out (${Size}x${Size}, de ${w}x${h})"
