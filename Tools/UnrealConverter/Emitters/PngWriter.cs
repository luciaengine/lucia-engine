using System.Buffers.Binary;
using System.IO.Compression;
using System.Text;

namespace GameEngine.UnrealConverter.Emitters;

/// <summary>
/// Clean-room lossless PNG writer supporting 8-bit RGBA and 16-bit grayscale (for lossless
/// Terrain heightfields). Uses only .NET BCL ZLibStream (zero third-party image dependencies).
/// </summary>
public static class PngWriter
{
    private static readonly byte[] PngSignature = [0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A];
    private static readonly uint[] CrcTable = BuildCrcTable();

    public static void WriteRgba8(string path, int width, int height, ReadOnlySpan<byte> rgba)
    {
        if (width <= 0 || height <= 0)
            throw new ArgumentOutOfRangeException(nameof(width), "Image dimensions must be positive.");
        if (rgba.Length < width * height * 4)
            throw new ArgumentException("RGBA buffer is smaller than width * height * 4.", nameof(rgba));

        Directory.CreateDirectory(Path.GetDirectoryName(path) ?? ".");
        using var fs = File.Create(path);
        WriteRgba8(fs, width, height, rgba);
    }

    public static void WriteRgba8(Stream stream, int width, int height, ReadOnlySpan<byte> rgba)
    {
        stream.Write(PngSignature);

        Span<byte> ihdr = stackalloc byte[13];
        BinaryPrimitives.WriteInt32BigEndian(ihdr[0..4], width);
        BinaryPrimitives.WriteInt32BigEndian(ihdr[4..8], height);
        ihdr[8] = 8; // bit depth
        ihdr[9] = 6; // color type RGBA
        ihdr[10] = 0; // deflate
        ihdr[11] = 0; // filter
        ihdr[12] = 0; // non-interlaced
        WriteChunk(stream, "IHDR", ihdr);

        int rowBytes = width * 4;
        using var compressed = new MemoryStream();
        using (var zlib = new ZLibStream(compressed, CompressionLevel.Fastest, leaveOpen: true))
        {
            byte[] scanline = new byte[1 + rowBytes];
            scanline[0] = 1; // filter type Sub (4-byte RGBA pixel stride) — compact & fast for 2K/4K textures
            for (int y = 0; y < height; y++)
            {
                var row = rgba.Slice(y * rowBytes, rowBytes);
                for (int x = 0; x < 4 && x < rowBytes; x++)
                    scanline[1 + x] = row[x];
                for (int x = 4; x < rowBytes; x++)
                    scanline[1 + x] = (byte)(row[x] - row[x - 4]);
                zlib.Write(scanline, 0, scanline.Length);
            }
        }
        WriteChunk(stream, "IDAT", compressed.ToArray());
        WriteChunk(stream, "IEND", ReadOnlySpan<byte>.Empty);
    }

    /// <summary>
    /// Clean-room decoder for standard non-interlaced PNGs (8-bit or 16-bit Gray/RGB/GA/RGBA)
    /// into packed 8-bit RGBA. Used to recompress/downsample uncompressed UE TSCF_PNG payloads
    /// and flip DirectX normal map green channels without third-party image libraries.
    /// </summary>
    public static bool TryDecodePngToRgba8(
        ReadOnlySpan<byte> pngBytes,
        out int width,
        out int height,
        out byte[] rgba)
    {
        width = 0;
        height = 0;
        rgba = [];
        if (pngBytes.Length < 33 || !pngBytes[..8].SequenceEqual(PngSignature))
            return false;

        try
        {
            int pos = 8;
            byte bitDepth = 0, colorType = 0, interlace = 0;
            using var idat = new MemoryStream();

            while (pos + 12 <= pngBytes.Length)
            {
                int chunkLen = BinaryPrimitives.ReadInt32BigEndian(pngBytes.Slice(pos, 4));
                if (chunkLen < 0 || pos + 12L + chunkLen > pngBytes.Length)
                    return false;
                var type = pngBytes.Slice(pos + 4, 4);
                var data = pngBytes.Slice(pos + 8, chunkLen);
                pos += 12 + chunkLen;

                if (type[0] == 'I' && type[1] == 'H' && type[2] == 'D' && type[3] == 'R')
                {
                    if (chunkLen < 13) return false;
                    width = BinaryPrimitives.ReadInt32BigEndian(data[0..4]);
                    height = BinaryPrimitives.ReadInt32BigEndian(data[4..8]);
                    bitDepth = data[8];
                    colorType = data[9];
                    interlace = data[12];
                    if (width <= 0 || height <= 0 || width > 16384 || height > 16384 || interlace != 0)
                        return false;
                    if (bitDepth is not (8 or 16))
                        return false;
                }
                else if (type[0] == 'I' && type[1] == 'D' && type[2] == 'A' && type[3] == 'T')
                {
                    idat.Write(data);
                }
                else if (type[0] == 'I' && type[1] == 'E' && type[2] == 'N' && type[3] == 'D')
                {
                    break;
                }
            }

            int channels = colorType switch
            {
                0 => 1, // Gray
                2 => 3, // RGB
                4 => 2, // GrayAlpha
                6 => 4, // RGBA
                _ => 0
            };
            if (channels == 0 || width <= 0 || height <= 0 || idat.Length == 0)
                return false;

            int bytesPerChannel = bitDepth / 8;
            int bpp = channels * bytesPerChannel;
            int stride = width * bpp;

            idat.Position = 0;
            using var zlib = new ZLibStream(idat, CompressionMode.Decompress);
            byte[] prevRow = new byte[stride];
            byte[] currRow = new byte[stride];
            byte[] filterByte = new byte[1];
            rgba = new byte[width * height * 4];

            for (int y = 0; y < height; y++)
            {
                if (zlib.Read(filterByte, 0, 1) != 1)
                    return false;
                zlib.ReadExactly(currRow, 0, stride);
                byte filter = filterByte[0];
                if (filter == 1) // Sub
                {
                    for (int i = bpp; i < stride; i++)
                        currRow[i] = (byte)(currRow[i] + currRow[i - bpp]);
                }
                else if (filter == 2) // Up
                {
                    for (int i = 0; i < stride; i++)
                        currRow[i] = (byte)(currRow[i] + prevRow[i]);
                }
                else if (filter == 3) // Average
                {
                    for (int i = 0; i < stride; i++)
                    {
                        int a = i >= bpp ? currRow[i - bpp] : 0;
                        int b = prevRow[i];
                        currRow[i] = (byte)(currRow[i] + ((a + b) >> 1));
                    }
                }
                else if (filter == 4) // Paeth
                {
                    for (int i = 0; i < stride; i++)
                    {
                        int a = i >= bpp ? currRow[i - bpp] : 0;
                        int b = prevRow[i];
                        int c = i >= bpp ? prevRow[i - bpp] : 0;
                        int p = a + b - c;
                        int pa = System.Math.Abs(p - a);
                        int pb = System.Math.Abs(p - b);
                        int pc = System.Math.Abs(p - c);
                        int pr = (pa <= pb && pa <= pc) ? a : (pb <= pc ? b : c);
                        currRow[i] = (byte)(currRow[i] + pr);
                    }
                }

                int rowOut = y * width * 4;
                if (bytesPerChannel == 1)
                {
                    for (int x = 0; x < width; x++)
                    {
                        int so = x * channels;
                        int do_ = rowOut + x * 4;
                        if (channels == 4)
                        {
                            rgba[do_] = currRow[so];
                            rgba[do_ + 1] = currRow[so + 1];
                            rgba[do_ + 2] = currRow[so + 2];
                            rgba[do_ + 3] = currRow[so + 3];
                        }
                        else if (channels == 3)
                        {
                            rgba[do_] = currRow[so];
                            rgba[do_ + 1] = currRow[so + 1];
                            rgba[do_ + 2] = currRow[so + 2];
                            rgba[do_ + 3] = 255;
                        }
                        else if (channels == 2)
                        {
                            byte g = currRow[so];
                            rgba[do_] = rgba[do_ + 1] = rgba[do_ + 2] = g;
                            rgba[do_ + 3] = currRow[so + 1];
                        }
                        else
                        {
                            byte g = currRow[so];
                            rgba[do_] = rgba[do_ + 1] = rgba[do_ + 2] = g;
                            rgba[do_ + 3] = 255;
                        }
                    }
                }
                else // 16-bit big-endian: high byte is at offset +0
                {
                    for (int x = 0; x < width; x++)
                    {
                        int so = x * bpp;
                        int do_ = rowOut + x * 4;
                        if (channels == 4)
                        {
                            rgba[do_] = currRow[so];
                            rgba[do_ + 1] = currRow[so + 2];
                            rgba[do_ + 2] = currRow[so + 4];
                            rgba[do_ + 3] = currRow[so + 6];
                        }
                        else if (channels == 3)
                        {
                            rgba[do_] = currRow[so];
                            rgba[do_ + 1] = currRow[so + 2];
                            rgba[do_ + 2] = currRow[so + 4];
                            rgba[do_ + 3] = 255;
                        }
                        else if (channels == 2)
                        {
                            byte g = currRow[so];
                            rgba[do_] = rgba[do_ + 1] = rgba[do_ + 2] = g;
                            rgba[do_ + 3] = currRow[so + 2];
                        }
                        else
                        {
                            byte g = currRow[so];
                            rgba[do_] = rgba[do_ + 1] = rgba[do_ + 2] = g;
                            rgba[do_ + 3] = 255;
                        }
                    }
                }

                (prevRow, currRow) = (currRow, prevRow);
            }
            return true;
        }
        catch
        {
            return false;
        }
    }

    /// <summary>
    /// Writes a 16-bit unsigned grayscale PNG (big-endian per PNG spec), used for
    /// lossless unbaked Terrain heightfield assets imported by Lucia's Terrain component.
    /// </summary>
    public static void WriteGray16(string path, int width, int height, ReadOnlySpan<ushort> heights)
    {
        if (width <= 0 || height <= 0)
            throw new ArgumentOutOfRangeException(nameof(width), "Image dimensions must be positive.");
        if (heights.Length < width * height)
            throw new ArgumentException("Height buffer is smaller than width * height.", nameof(heights));

        Directory.CreateDirectory(Path.GetDirectoryName(path) ?? ".");
        using var fs = File.Create(path);
        WriteGray16(fs, width, height, heights);
    }

    public static void WriteGray16(Stream stream, int width, int height, ReadOnlySpan<ushort> heights)
    {
        stream.Write(PngSignature);

        Span<byte> ihdr = stackalloc byte[13];
        BinaryPrimitives.WriteInt32BigEndian(ihdr[0..4], width);
        BinaryPrimitives.WriteInt32BigEndian(ihdr[4..8], height);
        ihdr[8] = 16; // 16-bit depth
        ihdr[9] = 0;  // color type Grayscale
        ihdr[10] = 0;
        ihdr[11] = 0;
        ihdr[12] = 0;
        WriteChunk(stream, "IHDR", ihdr);

        int rowBytes = width * 2;
        using var compressed = new MemoryStream();
        using (var zlib = new ZLibStream(compressed, CompressionLevel.Optimal, leaveOpen: true))
        {
            byte[] scanline = new byte[1 + rowBytes];
            scanline[0] = 0;
            for (int y = 0; y < height; y++)
            {
                int srcRow = y * width;
                for (int x = 0; x < width; x++)
                    BinaryPrimitives.WriteUInt16BigEndian(scanline.AsSpan(1 + x * 2, 2), heights[srcRow + x]);
                zlib.Write(scanline, 0, scanline.Length);
            }
        }
        WriteChunk(stream, "IDAT", compressed.ToArray());
        WriteChunk(stream, "IEND", ReadOnlySpan<byte>.Empty);
    }

    /// <summary>
    /// Writes an 8-bit single-channel grayscale PNG (e.g., linear POM heightMap extracted from
    /// packed Unreal ORD/ORDF/ORH textures).
    /// </summary>
    public static void WriteGray8(string path, int width, int height, ReadOnlySpan<byte> gray)
    {
        if (width <= 0 || height <= 0)
            throw new ArgumentOutOfRangeException(nameof(width), "Image dimensions must be positive.");
        if (gray.Length < width * height)
            throw new ArgumentException("Gray buffer is smaller than width * height.", nameof(gray));

        Directory.CreateDirectory(Path.GetDirectoryName(path) ?? ".");
        using var fs = File.Create(path);
        WriteGray8(fs, width, height, gray);
    }

    public static void WriteGray8(Stream stream, int width, int height, ReadOnlySpan<byte> gray)
    {
        stream.Write(PngSignature);

        Span<byte> ihdr = stackalloc byte[13];
        BinaryPrimitives.WriteInt32BigEndian(ihdr[0..4], width);
        BinaryPrimitives.WriteInt32BigEndian(ihdr[4..8], height);
        ihdr[8] = 8; // 8-bit depth
        ihdr[9] = 0; // color type Grayscale
        ihdr[10] = 0;
        ihdr[11] = 0;
        ihdr[12] = 0;
        WriteChunk(stream, "IHDR", ihdr);

        using var compressed = new MemoryStream();
        using (var zlib = new ZLibStream(compressed, CompressionLevel.Fastest, leaveOpen: true))
        {
            byte[] scanline = new byte[1 + width];
            scanline[0] = 1; // Sub filter
            for (int y = 0; y < height; y++)
            {
                var row = gray.Slice(y * width, width);
                if (width > 0)
                    scanline[1] = row[0];
                for (int x = 1; x < width; x++)
                    scanline[1 + x] = (byte)(row[x] - row[x - 1]);
                zlib.Write(scanline, 0, scanline.Length);
            }
        }
        WriteChunk(stream, "IDAT", compressed.ToArray());
        WriteChunk(stream, "IEND", ReadOnlySpan<byte>.Empty);
    }

    /// <summary>
    /// Extracts the Blue channel (displacement/height) of a packed Unreal ORD/ORDF/ORH RGBA8 texture
    /// into a standalone 8-bit grayscale PNG for Lucia's standard_pbr.glsl heightMap (which samples .r).
    /// Returns false when the Blue channel has negligible variation (&lt; 16 levels, e.g. constant metallic=0).
    /// </summary>
    public static bool TryExtractPackedBlueChannelHeightPng(
        string outPath,
        int width,
        int height,
        ReadOnlySpan<byte> rgba,
        int maxDim = 1024)
    {
        if (width <= 0 || height <= 0 || rgba.Length < width * height * 4)
            return false;

        int minB = 255, maxB = 0;
        int strideY = System.Math.Max(1, height / 128);
        int strideX = System.Math.Max(1, width / 128);
        for (int y = 0; y < height; y += strideY)
        {
            int rowOff = y * width * 4;
            for (int x = 0; x < width; x += strideX)
            {
                byte b = rgba[rowOff + x * 4 + 2];
                if (b < minB) minB = b;
                if (b > maxB) maxB = b;
            }
        }
        if (maxB - minB < 16)
            return false;

        int dstW = width;
        int dstH = height;
        if (dstW > maxDim || dstH > maxDim)
        {
            double scale = (double)maxDim / System.Math.Max(dstW, dstH);
            dstW = System.Math.Max(1, (int)System.Math.Round(dstW * scale));
            dstH = System.Math.Max(1, (int)System.Math.Round(dstH * scale));
        }

        byte[] gray = new byte[dstW * dstH];
        if (dstW == width && dstH == height)
        {
            for (int i = 0; i < gray.Length; i++)
                gray[i] = rgba[i * 4 + 2];
        }
        else
        {
            for (int dy = 0; dy < dstH; dy++)
            {
                int y0 = (int)((long)dy * height / dstH);
                int y1 = System.Math.Max(y0 + 1, (int)((long)(dy + 1) * height / dstH));
                for (int dx = 0; dx < dstW; dx++)
                {
                    int x0 = (int)((long)dx * width / dstW);
                    int x1 = System.Math.Max(x0 + 1, (int)((long)(dx + 1) * width / dstW));
                    int sum = 0, cnt = 0;
                    for (int sy = y0; sy < y1; sy++)
                    {
                        int row = sy * width * 4;
                        for (int sx = x0; sx < x1; sx++)
                        {
                            sum += rgba[row + sx * 4 + 2];
                            cnt++;
                        }
                    }
                    gray[dy * dstW + dx] = (byte)(cnt > 0 ? (sum + cnt / 2) / cnt : 0);
                }
            }
        }

        WriteGray8(outPath, dstW, dstH, gray);
        return true;
    }

    /// <summary>
    /// Converts DirectX tangent-space normal maps (-Y green) to OpenGL/Lucia (+Y green).
    /// </summary>
    public static void FlipNormalGreenChannelInPlace(Span<byte> rgba)
    {
        for (int i = 1; i < rgba.Length; i += 4)
            rgba[i] = (byte)(255 - rgba[i]);
    }

    private static void WriteChunk(Stream stream, string type, ReadOnlySpan<byte> payload)
    {
        Span<byte> lenBytes = stackalloc byte[4];
        BinaryPrimitives.WriteInt32BigEndian(lenBytes, payload.Length);
        stream.Write(lenBytes);

        byte[] typeBytes = Encoding.ASCII.GetBytes(type);
        stream.Write(typeBytes);
        if (!payload.IsEmpty)
            stream.Write(payload);

        uint crc = 0xFFFFFFFFu;
        crc = UpdateCrc(crc, typeBytes);
        crc = UpdateCrc(crc, payload);
        crc ^= 0xFFFFFFFFu;

        Span<byte> crcBytes = stackalloc byte[4];
        BinaryPrimitives.WriteUInt32BigEndian(crcBytes, crc);
        stream.Write(crcBytes);
    }

    private static uint[] BuildCrcTable()
    {
        var table = new uint[256];
        for (uint n = 0; n < 256; n++)
        {
            uint c = n;
            for (int k = 0; k < 8; k++)
                c = (c & 1) != 0 ? 0xEDB88320u ^ (c >> 1) : (c >> 1);
            table[n] = c;
        }
        return table;
    }

    private static uint UpdateCrc(uint crc, ReadOnlySpan<byte> data)
    {
        foreach (byte b in data)
            crc = CrcTable[(crc ^ b) & 0xFF] ^ (crc >> 8);
        return crc;
    }
}
