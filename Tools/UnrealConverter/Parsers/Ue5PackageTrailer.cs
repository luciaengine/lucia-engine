using System.Buffers.Binary;
using System.IO.Compression;
using CUE4Parse.Compression;

namespace GameEngine.UnrealConverter.Parsers;

public sealed record PackageTrailerPayload(
    string HashHex,
    long CompressedSize,
    long RawSize,
    long AbsoluteFileOffset);

/// <summary>
/// Clean-room reader for Unreal Engine 5.x FPackageTrailer (virtualized payload table
/// appended after package exports) and FCompressedBuffer (0xB7756362).
/// Supports uncompressed, Zlib, Gzip, and Oodle (via MIT OodleSharp / CUE4Parse.Compression).
/// </summary>
public sealed class Ue5PackageTrailer
{
    private static readonly byte[] TrailerTag =
    [
        0xC1, 0x83, 0x2A, 0x9E, // UE Package Tag 0x9E2A83C1
        0x97, 0xF6, 0xA5, 0x80, 0x2E, 0x3B, 0xC4, 0xD1 // FPackageTrailer header tag
    ];

    private readonly string _filePath;
    private readonly List<PackageTrailerPayload> _payloads = [];
    private readonly Dictionary<string, PackageTrailerPayload> _byHash = new(StringComparer.OrdinalIgnoreCase);

    public IReadOnlyList<PackageTrailerPayload> Payloads => _payloads;

    private Ue5PackageTrailer(string filePath)
    {
        _filePath = filePath;
    }

    public static Ue5PackageTrailer? TryOpen(string filePath, long searchStartOffset = 0)
    {
        if (!File.Exists(filePath))
            return null;

        try
        {
            using var fs = new FileStream(filePath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite);
            long fileLen = fs.Length;
            if (fileLen < 64)
                return null;

            long start = System.Math.Clamp(searchStartOffset, 0, fileLen - 12);
            // Scan from start (typically end of serialized exports) for TrailerTag
            long tagPos = FindTag(fs, start, TrailerTag);
            if (tagPos < 0 && start > 0)
                tagPos = FindTag(fs, 0, TrailerTag);
            if (tagPos < 0 || tagPos + 32 > fileLen)
                return null;

            fs.Seek(tagPos + 12, SeekOrigin.Begin);
            Span<byte> hdr = stackalloc byte[20];
            fs.ReadExactly(hdr);

            uint version = BinaryPrimitives.ReadUInt32LittleEndian(hdr[0..4]);
            uint headerLen = BinaryPrimitives.ReadUInt32LittleEndian(hdr[4..8]);
            ulong payloadsLen = BinaryPrimitives.ReadUInt64LittleEndian(hdr[8..16]);
            uint numPayloads = BinaryPrimitives.ReadUInt32LittleEndian(hdr[16..20]);
            if (version == 0 || version > 10 || numPayloads == 0 || numPayloads > 100000)
                return null;

            // Payloads start right after (4-byte package tag + headerLen)
            long payloadBase = tagPos + 4 + headerLen;
            if (payloadBase >= fileLen)
                return null;

            // Entry stride: 20-byte FIoHash + 8-byte Offset + 8-byte CompressedSize + 8-byte RawSize + 4-byte Flags + 1-byte AccessMode = 49 bytes (v2)
            // In v1, AccessMode byte is omitted (48 bytes). Detect from headerLen!
            int entrySize = version >= 2 ? 49 : 48;
            long expectedHeaderMin = 8 + 4 + 4 + 8 + 4 + (long)numPayloads * entrySize;
            if (headerLen < expectedHeaderMin && version >= 2)
                entrySize = 48;

            var trailer = new Ue5PackageTrailer(filePath);
            byte[] entryBuf = new byte[entrySize];
            for (uint i = 0; i < numPayloads; i++)
            {
                if (fs.Position + entrySize > fileLen)
                    break;
                fs.ReadExactly(entryBuf);
                string hashHex = Convert.ToHexString(entryBuf, 0, 20);
                long relOffset = BinaryPrimitives.ReadInt64LittleEndian(entryBuf.AsSpan(20, 8));
                long compSize = BinaryPrimitives.ReadInt64LittleEndian(entryBuf.AsSpan(28, 8));
                long rawSize = BinaryPrimitives.ReadInt64LittleEndian(entryBuf.AsSpan(36, 8));
                long absOffset = payloadBase + relOffset;
                if (absOffset >= 0 && absOffset < fileLen && rawSize > 0)
                {
                    var rec = new PackageTrailerPayload(hashHex, compSize, rawSize, absOffset);
                    trailer._payloads.Add(rec);
                    trailer._byHash.TryAdd(hashHex, rec);
                }
            }
            _ = payloadsLen;
            return trailer._payloads.Count > 0 ? trailer : null;
        }
        catch
        {
            return null;
        }
    }

    public byte[]? ReadPayloadByHash(ReadOnlySpan<byte> hash20)
    {
        if (hash20.Length < 20) return null;
        string hex = Convert.ToHexString(hash20[..20]);
        return _byHash.TryGetValue(hex, out var rec) ? ReadPayload(rec) : null;
    }

    public byte[]? ReadPayloadAt(int index)
    {
        if ((uint)index >= (uint)_payloads.Count)
            return null;
        return ReadPayload(_payloads[index]);
    }

    public byte[]? ReadPayload(PackageTrailerPayload rec)
    {
        try
        {
            using var fs = new FileStream(_filePath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite);
            if (rec.AbsoluteFileOffset + 64 > fs.Length)
                return null;

            long toRead = System.Math.Min(fs.Length - rec.AbsoluteFileOffset,
                System.Math.Max(rec.CompressedSize + 64, 64));
            fs.Seek(rec.AbsoluteFileOffset, SeekOrigin.Begin);

            Span<byte> cbHdr = stackalloc byte[64];
            fs.ReadExactly(cbHdr);
            uint magic = BinaryPrimitives.ReadUInt32BigEndian(cbHdr[0..4]);
            const long maxRawBytes = 1950L * 1024 * 1024;
            if (magic != 0xB7756362u)
            {
                // Raw uncompressed payload
                if (rec.RawSize <= 0 || rec.RawSize > maxRawBytes)
                    return null;
                fs.Seek(rec.AbsoluteFileOffset, SeekOrigin.Begin);
                byte[] plain = new byte[rec.RawSize];
                fs.ReadExactly(plain);
                return plain;
            }

            byte method = cbHdr[8];
            byte blockSizeExp = cbHdr[11];
            uint blockCount = BinaryPrimitives.ReadUInt32BigEndian(cbHdr[12..16]);
            ulong totalRaw = BinaryPrimitives.ReadUInt64BigEndian(cbHdr[16..24]);
            if (totalRaw == 0 || totalRaw > (ulong)maxRawBytes)
                return null;

            if (method == 0 || blockCount == 0)
            {
                // Uncompressed FCompressedBuffer
                byte[] plain = new byte[totalRaw];
                fs.ReadExactly(plain);
                return plain;
            }

            uint[] compBlockSizes = new uint[blockCount];
            byte[] sizeTable = new byte[blockCount * 4];
            fs.ReadExactly(sizeTable);
            for (int i = 0; i < blockCount; i++)
                compBlockSizes[i] = BinaryPrimitives.ReadUInt32BigEndian(sizeTable.AsSpan(i * 4, 4));

            int blockSize = 1 << System.Math.Clamp((int)blockSizeExp, 12, 24);
            byte[] rawOut = new byte[totalRaw];
            long outOffset = 0;

            for (int i = 0; i < blockCount; i++)
            {
                int cSize = (int)compBlockSizes[i];
                int rSize = (int)System.Math.Min((ulong)blockSize, totalRaw - (ulong)outOffset);
                if (cSize <= 0 || rSize <= 0)
                    return null;

                byte[] cBuf = new byte[cSize];
                fs.ReadExactly(cBuf);

                if (cSize == rSize)
                {
                    Buffer.BlockCopy(cBuf, 0, rawOut, (int)outOffset, rSize);
                }
                else
                {
                    switch (method)
                    {
                        case 1: // Zlib
                            using (var zms = new MemoryStream(cBuf))
                            using (var zs = new ZLibStream(zms, CompressionMode.Decompress))
                                zs.ReadExactly(rawOut, (int)outOffset, rSize);
                            break;
                        case 2: // Gzip
                            using (var gms = new MemoryStream(cBuf))
                            using (var gs = new GZipStream(gms, CompressionMode.Decompress))
                                gs.ReadExactly(rawOut, (int)outOffset, rSize);
                            break;
                        case 3: // Oodle (dispatched via MIT OodleSharp inside CUE4Parse.Compression)
                            Compression.Decompress(cBuf, 0, cSize, rawOut, (int)outOffset, rSize, CompressionMethod.Oodle);
                            break;
                        case 4: // LZ4
                            Compression.Decompress(cBuf, 0, cSize, rawOut, (int)outOffset, rSize, CompressionMethod.LZ4);
                            break;
                        default:
                            return null;
                    }
                }
                outOffset += rSize;
            }

            _ = toRead;
            return rawOut;
        }
        catch
        {
            return null;
        }
    }

    private static long FindTag(FileStream fs, long startOffset, byte[] tag)
    {
        fs.Seek(startOffset, SeekOrigin.Begin);
        const int chunkSize = 65536;
        byte[] buf = new byte[chunkSize + tag.Length];
        int carry = 0;
        long filePos = startOffset;

        while (true)
        {
            int read = fs.Read(buf, carry, chunkSize);
            if (read <= 0)
                return -1;
            int total = carry + read;
            int idx = buf.AsSpan(0, total).IndexOf(tag);
            if (idx >= 0)
                return filePos - carry + idx;

            carry = System.Math.Min(tag.Length - 1, total);
            Buffer.BlockCopy(buf, total - carry, buf, 0, carry);
            filePos += read;
        }
    }
}
