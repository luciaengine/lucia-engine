using System.Text;

namespace GameEngine.UnrealConverter.Emitters;

/// <summary>
/// Clean-room Radiance RGBE (.hdr) writer for HDR / FloatRGBA / BC6H Unreal textures.
/// </summary>
public static class HdrWriter
{
    public static void WriteRgbFloat(string path, int width, int height, ReadOnlySpan<float> rgbaFloat)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(path) ?? ".");
        using var fs = File.Create(path);
        var header = Encoding.ASCII.GetBytes($"#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y {height} +X {width}\n");
        fs.Write(header);

        byte[] row = new byte[width * 4];
        for (int y = 0; y < height; y++)
        {
            for (int x = 0; x < width; x++)
            {
                int src = (y * width + x) * 4;
                float r = MathF.Max(0f, rgbaFloat[src]);
                float g = MathF.Max(0f, rgbaFloat[src + 1]);
                float b = MathF.Max(0f, rgbaFloat[src + 2]);
                float v = MathF.Max(r, MathF.Max(g, b));
                int dst = x * 4;
                if (v < 1e-32f)
                {
                    row[dst] = row[dst + 1] = row[dst + 2] = row[dst + 3] = 0;
                }
                else
                {
                    int exp = (int)MathF.Floor(MathF.Log2(v)) + 1;
                    float scale = MathF.Pow(2f, -exp) * 256.0f;
                    row[dst] = (byte)System.Math.Clamp((int)(r * scale), 0, 255);
                    row[dst + 1] = (byte)System.Math.Clamp((int)(g * scale), 0, 255);
                    row[dst + 2] = (byte)System.Math.Clamp((int)(b * scale), 0, 255);
                    row[dst + 3] = (byte)System.Math.Clamp(exp + 128, 0, 255);
                }
            }
            fs.Write(row);
        }
    }

    /// <summary>
    /// Clean-room Radiance RGBE (.hdr) reader supporting uncompressed and new-style RLE scanlines.
    /// Rejects images larger than 4096x4096 to keep memory bounded.
    /// </summary>
    public static bool TryReadRgbFloat(string path, out int width, out int height, out float[] rgbaFloat)
    {
        width = 0;
        height = 0;
        rgbaFloat = [];
        try
        {
            byte[] data = File.ReadAllBytes(path);
            int pos = 0;
            bool sawHeader = false;
            string? resLine = null;
            while (pos < data.Length)
            {
                int nl = Array.IndexOf(data, (byte)'\n', pos);
                if (nl < 0) return false;
                string line = Encoding.ASCII.GetString(data, pos, nl - pos).TrimEnd('\r');
                pos = nl + 1;
                if (!sawHeader)
                {
                    if (!line.StartsWith("#?RADIANCE", StringComparison.OrdinalIgnoreCase) &&
                        !line.StartsWith("#?RGBE", StringComparison.OrdinalIgnoreCase))
                        return false;
                    sawHeader = true;
                }
                else if (line.Length == 0)
                {
                    int resNl = Array.IndexOf(data, (byte)'\n', pos);
                    if (resNl < 0) return false;
                    resLine = Encoding.ASCII.GetString(data, pos, resNl - pos).TrimEnd('\r');
                    pos = resNl + 1;
                    break;
                }
            }

            if (string.IsNullOrWhiteSpace(resLine))
                return false;
            var parts = resLine.Split(' ', StringSplitOptions.RemoveEmptyEntries);
            if (parts.Length != 4 || !int.TryParse(parts[1], out height) || !int.TryParse(parts[3], out width))
                return false;
            if (width <= 0 || height <= 0 || width > 4096 || height > 4096)
                return false;

            rgbaFloat = new float[width * height * 4];
            byte[] scan = new byte[width * 4];
            for (int y = 0; y < height; y++)
            {
                if (pos + 4 > data.Length) return false;
                bool isRle = width >= 8 && width <= 0x7FFF &&
                             data[pos] == 2 && data[pos + 1] == 2 &&
                             ((data[pos + 2] << 8) | data[pos + 3]) == width;
                if (isRle)
                {
                    pos += 4;
                    for (int ch = 0; ch < 4; ch++)
                    {
                        int x = 0;
                        while (x < width)
                        {
                            if (pos >= data.Length) return false;
                            byte count = data[pos++];
                            if (count > 128)
                            {
                                int run = count - 128;
                                if (pos >= data.Length || x + run > width) return false;
                                byte val = data[pos++];
                                for (int k = 0; k < run; k++) scan[(x + k) * 4 + ch] = val;
                                x += run;
                            }
                            else
                            {
                                if (count == 0 || pos + count > data.Length || x + count > width) return false;
                                for (int k = 0; k < count; k++) scan[(x + k) * 4 + ch] = data[pos++];
                                x += count;
                            }
                        }
                    }
                }
                else
                {
                    if (pos + width * 4 > data.Length) return false;
                    Buffer.BlockCopy(data, pos, scan, 0, width * 4);
                    pos += width * 4;
                }

                for (int x = 0; x < width; x++)
                {
                    int o = x * 4;
                    int dst = (y * width + x) * 4;
                    byte e = scan[o + 3];
                    if (e == 0)
                    {
                        rgbaFloat[dst] = rgbaFloat[dst + 1] = rgbaFloat[dst + 2] = 0f;
                    }
                    else
                    {
                        float f = MathF.Pow(2f, e - 128 - 8);
                        rgbaFloat[dst] = scan[o] * f;
                        rgbaFloat[dst + 1] = scan[o + 1] * f;
                        rgbaFloat[dst + 2] = scan[o + 2] * f;
                    }
                    rgbaFloat[dst + 3] = 1f;
                }
            }
            return true;
        }
        catch
        {
            width = 0;
            height = 0;
            rgbaFloat = [];
            return false;
        }
    }
}
