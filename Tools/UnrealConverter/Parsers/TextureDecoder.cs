using BCnEncoder.Decoder;
using BCnEncoder.Shared;
using GameEngine.UnrealConverter.Emitters;

namespace GameEngine.UnrealConverter.Parsers;

public sealed record DecodedTexture(
    int Width,
    int Height,
    byte[]? Rgba8,
    ushort[]? Gray16,
    float[]? RgbaFloat,
    bool IsNormalMap);

/// <summary>
/// Decodes both uncooked Unreal Texture2D source art (BGRA8, RGBA16, G8, G16, FloatRGBA, PNG)
/// and cooked GPU block-compressed mips (BC1/DXT1, BC2/DXT3, BC3/DXT5, BC4, BC5, BC6H, BC7)
/// using pure managed C# + MIT/Unlicense BCnEncoder.Net (zero GPL / zero Split-License).
/// </summary>
public static class TextureDecoder
{
    private static readonly byte[] PngMagic = [0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A];

    public static bool IsEmbeddedPng(ReadOnlySpan<byte> bytes) =>
        bytes.Length >= 8 && bytes[..8].SequenceEqual(PngMagic);

    public static DecodedTexture? DecodePixels(
        string pixelFormat,
        int width,
        int height,
        ReadOnlySpan<byte> rawData,
        bool isNormalMap)
    {
        if (width <= 0 || height <= 0 || rawData.IsEmpty)
            return null;

        string fmt = pixelFormat.Trim().ToUpperInvariant();
        if (fmt.StartsWith("EPixelFormat::", StringComparison.OrdinalIgnoreCase))
            fmt = fmt["EPixelFormat::".Length..].ToUpperInvariant();

        switch (fmt)
        {
            case "PF_B8G8R8A8":
            case "TSF_BGRA8":
            case "BGRA8":
                return DecodeBgra8(width, height, rawData, isNormalMap);

            case "PF_R8G8B8A8":
            case "TSF_RGBA8":
            case "RGBA8":
                return DecodeRgba8(width, height, rawData, isNormalMap);

            case "TSF_RGBA16":
            case "PF_A16B16G16R16":
            case "RGBA16":
                return DecodeRgba16ToRgba8(width, height, rawData, isNormalMap);

            case "TSF_RGBA32F":
            case "PF_A32B32G32R32F":
            case "RGBA32F":
                return DecodeRgba32FToRgba8(width, height, rawData, isNormalMap);

            case "PF_G8":
            case "TSF_G8":
            case "G8":
                return DecodeGray8(width, height, rawData);

            case "PF_G16":
            case "TSF_G16":
            case "G16":
                return DecodeGray16(width, height, rawData);

            case "PF_FLOATRGBA":
            case "TSF_RGBA16F":
            case "RGBA16F":
                return DecodeHalfRgba(width, height, rawData);

            case "PF_DXT1":
            case "BC1":
                return DecodeBcn(CompressionFormat.Bc1, width, height, rawData, isNormalMap);

            case "PF_DXT3":
            case "BC2":
                return DecodeBcn(CompressionFormat.Bc2, width, height, rawData, isNormalMap);

            case "PF_DXT5":
            case "BC3":
                return DecodeBcn(CompressionFormat.Bc3, width, height, rawData, isNormalMap);

            case "PF_BC4":
            case "BC4":
                return DecodeBcn(CompressionFormat.Bc4, width, height, rawData, isNormalMap);

            case "PF_BC5":
            case "BC5":
                return DecodeBc5(width, height, rawData, isNormalMap);

            case "PF_BC6H":
            case "BC6H":
                return DecodeBc6H(width, height, rawData);

            case "PF_BC7":
            case "BC7":
                return DecodeBcn(CompressionFormat.Bc7, width, height, rawData, isNormalMap);

            default:
                return null;
        }
    }

    public static string WriteDecodedTexture(string outputBasePathNoExt, DecodedTexture tex)
    {
        if (tex.RgbaFloat is not null)
        {
            string hdrPath = outputBasePathNoExt + ".hdr";
            HdrWriter.WriteRgbFloat(hdrPath, tex.Width, tex.Height, tex.RgbaFloat);
            return hdrPath;
        }
        if (tex.Gray16 is not null)
        {
            string pngPath = outputBasePathNoExt + ".png";
            PngWriter.WriteGray16(pngPath, tex.Width, tex.Height, tex.Gray16);
            return pngPath;
        }
        if (tex.Rgba8 is not null)
        {
            string pngPath = outputBasePathNoExt + ".png";
            PngWriter.WriteRgba8(pngPath, tex.Width, tex.Height, tex.Rgba8);
            return pngPath;
        }
        throw new InvalidOperationException("DecodedTexture has no pixel payload.");
    }

    private static DecodedTexture DecodeBgra8(int w, int h, ReadOnlySpan<byte> src, bool isNormal)
    {
        int count = w * h;
        byte[] rgba = new byte[count * 4];
        int copyPixels = System.Math.Min(count, src.Length / 4);
        for (int i = 0; i < copyPixels; i++)
        {
            int o = i * 4;
            rgba[o] = src[o + 2];     // R
            rgba[o + 1] = src[o + 1]; // G
            rgba[o + 2] = src[o];     // B
            rgba[o + 3] = src[o + 3]; // A
        }
        if (isNormal)
            PngWriter.FlipNormalGreenChannelInPlace(rgba);
        return DownsampleRgba8IfNeeded(w, h, rgba, isNormal);
    }

    private static DecodedTexture DecodeRgba8(int w, int h, ReadOnlySpan<byte> src, bool isNormal)
    {
        int total = w * h * 4;
        byte[] rgba = new byte[total];
        src[..System.Math.Min(total, src.Length)].CopyTo(rgba);
        if (isNormal)
            PngWriter.FlipNormalGreenChannelInPlace(rgba);
        return DownsampleRgba8IfNeeded(w, h, rgba, isNormal);
    }

    private static DecodedTexture DecodeRgba16ToRgba8(int w, int h, ReadOnlySpan<byte> src, bool isNormal)
    {
        int count = w * h;
        byte[] rgba = new byte[count * 4];
        int copyPixels = System.Math.Min(count, src.Length / 8);
        for (int i = 0; i < copyPixels; i++)
        {
            int so = i * 8;
            int do_ = i * 4;
            // High byte of each little-endian uint16 maps 0..65535 -> 0..255 cleanly
            rgba[do_] = src[so + 1];
            rgba[do_ + 1] = src[so + 3];
            rgba[do_ + 2] = src[so + 5];
            rgba[do_ + 3] = src[so + 7];
        }
        if (isNormal)
            PngWriter.FlipNormalGreenChannelInPlace(rgba);
        return DownsampleRgba8IfNeeded(w, h, rgba, isNormal);
    }

    private static DecodedTexture DecodeRgba32FToRgba8(int w, int h, ReadOnlySpan<byte> src, bool isNormal)
    {
        int count = w * h;
        byte[] rgba = new byte[count * 4];
        int copyPixels = System.Math.Min(count, src.Length / 16);
        for (int i = 0; i < copyPixels; i++)
        {
            int so = i * 16;
            int do_ = i * 4;
            for (int c = 0; c < 4; c++)
            {
                float f = BitConverter.ToSingle(src.Slice(so + c * 4, 4));
                rgba[do_ + c] = (byte)System.Math.Clamp((int)MathF.Round(f * 255f), 0, 255);
            }
        }
        if (isNormal)
            PngWriter.FlipNormalGreenChannelInPlace(rgba);
        return DownsampleRgba8IfNeeded(w, h, rgba, isNormal);
    }

    /// <summary>
    /// Swaps R and B channels in-place for packed RGBA8 buffers. Unreal Engine's TSCF_PNG
    /// encoder writes TSF_BGRA8 pixel memory directly into PNG RGBA channels without swapping.
    /// </summary>
    public static void SwapRedBlueInPlace(Span<byte> rgba)
    {
        for (int i = 0; i + 3 < rgba.Length; i += 4)
            (rgba[i], rgba[i + 2]) = (rgba[i + 2], rgba[i]);
    }

    public static DecodedTexture DownsampleRgba8IfNeeded(int w, int h, byte[] rgba, bool isNormal, int maxDim = 2048)
    {
        // Detect whether the texture carries transparency/alpha cutouts so foliage needle
        // atlases use alpha-weighted RGB + coverage-preserving alpha instead of diluting thin leaves.
        bool hasAlphaCutout = false;
        if (!isNormal)
        {
            for (int i = 3; i < rgba.Length; i += 16)
            {
                if (rgba[i] < 245)
                {
                    hasAlphaCutout = true;
                    break;
                }
            }
        }

        while ((w > maxDim || h > maxDim) && w >= 2 && h >= 2)
        {
            int nw = w / 2;
            int nh = h / 2;
            byte[] next = new byte[nw * nh * 4];
            for (int y = 0; y < nh; y++)
            {
                int sy0 = y * 2;
                int sy1 = sy0 + 1;
                for (int x = 0; x < nw; x++)
                {
                    int sx0 = x * 2;
                    int sx1 = sx0 + 1;
                    int p00 = (sy0 * w + sx0) * 4;
                    int p10 = (sy0 * w + sx1) * 4;
                    int p01 = (sy1 * w + sx0) * 4;
                    int p11 = (sy1 * w + sx1) * 4;
                    int dst = (y * nw + x) * 4;

                    if (hasAlphaCutout)
                    {
                        int a00 = rgba[p00 + 3], a10 = rgba[p10 + 3], a01 = rgba[p01 + 3], a11 = rgba[p11 + 3];
                        int aSum = a00 + a10 + a01 + a11;
                        int aMax = System.Math.Max(System.Math.Max(a00, a10), System.Math.Max(a01, a11));
                        int aAvg = (aSum + 2) >> 2;
                        if (aSum > 0)
                        {
                            for (int c = 0; c < 3; c++)
                            {
                                int weighted = rgba[p00 + c] * a00 + rgba[p10 + c] * a10 +
                                               rgba[p01 + c] * a01 + rgba[p11 + c] * a11;
                                next[dst + c] = (byte)System.Math.Clamp((weighted + (aSum >> 1)) / aSum, 0, 255);
                            }
                        }
                        // Preserve foliage coverage across mip/downsample steps
                        next[dst + 3] = (byte)System.Math.Clamp(System.Math.Max(aAvg, (aMax * 3) >> 2), 0, 255);
                    }
                    else
                    {
                        for (int c = 0; c < 4; c++)
                            next[dst + c] = (byte)((rgba[p00 + c] + rgba[p10 + c] + rgba[p01 + c] + rgba[p11 + c] + 2) >> 2);
                    }
                }
            }
            w = nw;
            h = nh;
            rgba = next;
        }
        return new DecodedTexture(w, h, rgba, null, null, isNormal);
    }

    private static DecodedTexture DecodeGray8(int w, int h, ReadOnlySpan<byte> src)
    {
        int count = w * h;
        byte[] rgba = new byte[count * 4];
        int copyPixels = System.Math.Min(count, src.Length);
        for (int i = 0; i < copyPixels; i++)
        {
            byte v = src[i];
            int o = i * 4;
            rgba[o] = rgba[o + 1] = rgba[o + 2] = v;
            rgba[o + 3] = 255;
        }
        return new DecodedTexture(w, h, rgba, null, null, false);
    }

    private static DecodedTexture DecodeGray16(int w, int h, ReadOnlySpan<byte> src)
    {
        int count = w * h;
        ushort[] gray = new ushort[count];
        int copyPixels = System.Math.Min(count, src.Length / 2);
        for (int i = 0; i < copyPixels; i++)
            gray[i] = (ushort)(src[i * 2] | (src[i * 2 + 1] << 8));
        return new DecodedTexture(w, h, null, gray, null, false);
    }

    private static DecodedTexture DecodeHalfRgba(int w, int h, ReadOnlySpan<byte> src)
    {
        int count = w * h;
        float[] floats = new float[count * 4];
        int copyPixels = System.Math.Min(count, src.Length / 8);
        for (int i = 0; i < copyPixels * 4; i++)
        {
            ushort bits = (ushort)(src[i * 2] | (src[i * 2 + 1] << 8));
            floats[i] = (float)BitConverter.UInt16BitsToHalf(bits);
        }
        return new DecodedTexture(w, h, null, null, floats, false);
    }

    private static DecodedTexture DecodeBcn(CompressionFormat fmt, int w, int h, ReadOnlySpan<byte> src, bool isNormal)
    {
        var decoder = new BcDecoder();
        ColorRgba32[] pixels = decoder.DecodeRaw(src.ToArray(), w, h, fmt);
        byte[] rgba = new byte[w * h * 4];
        int n = System.Math.Min(w * h, pixels.Length);
        for (int i = 0; i < n; i++)
        {
            int o = i * 4;
            rgba[o] = pixels[i].r;
            rgba[o + 1] = pixels[i].g;
            rgba[o + 2] = pixels[i].b;
            rgba[o + 3] = pixels[i].a;
        }
        if (isNormal)
            PngWriter.FlipNormalGreenChannelInPlace(rgba);
        return new DecodedTexture(w, h, rgba, null, null, isNormal);
    }

    private static DecodedTexture DecodeBc5(int w, int h, ReadOnlySpan<byte> src, bool isNormal)
    {
        var decoder = new BcDecoder();
        ColorRgba32[] pixels = decoder.DecodeRaw(src.ToArray(), w, h, CompressionFormat.Bc5);
        byte[] rgba = new byte[w * h * 4];
        int n = System.Math.Min(w * h, pixels.Length);
        for (int i = 0; i < n; i++)
        {
            float nx = (pixels[i].r / 255.0f) * 2.0f - 1.0f;
            float ny = (pixels[i].g / 255.0f) * 2.0f - 1.0f;
            if (isNormal)
                ny = -ny; // DirectX -Y -> OpenGL +Y
            float nz = MathF.Sqrt(MathF.Max(0.0f, 1.0f - nx * nx - ny * ny));
            int o = i * 4;
            rgba[o] = (byte)System.Math.Clamp((int)MathF.Round((nx * 0.5f + 0.5f) * 255.0f), 0, 255);
            rgba[o + 1] = (byte)System.Math.Clamp((int)MathF.Round((ny * 0.5f + 0.5f) * 255.0f), 0, 255);
            rgba[o + 2] = (byte)System.Math.Clamp((int)MathF.Round((nz * 0.5f + 0.5f) * 255.0f), 0, 255);
            rgba[o + 3] = 255;
        }
        return new DecodedTexture(w, h, rgba, null, null, isNormal);
    }

    private static DecodedTexture DecodeBc6H(int w, int h, ReadOnlySpan<byte> src)
    {
        var decoder = new BcDecoder();
        ColorRgbFloat[] pixels = decoder.DecodeRawHdr(src.ToArray(), w, h, CompressionFormat.Bc6U);
        float[] floats = new float[w * h * 4];
        int n = System.Math.Min(w * h, pixels.Length);
        for (int i = 0; i < n; i++)
        {
            int o = i * 4;
            floats[o] = pixels[i].r;
            floats[o + 1] = pixels[i].g;
            floats[o + 2] = pixels[i].b;
            floats[o + 3] = 1.0f;
        }
        return new DecodedTexture(w, h, null, null, floats, false);
    }
}
