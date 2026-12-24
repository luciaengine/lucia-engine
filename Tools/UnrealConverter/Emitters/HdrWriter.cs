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
}
