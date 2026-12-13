"""Generates the DDS fixtures of Engine/Tests/TextureAssetDdsTests.cpp. Every texel of a level has one color.

- bc1_16x16_mips.dds: legacy header, FourCC DXT1, 16x16, 5 levels. Each block is red (color0 0xF800, indices 0).
- bc7_8x8_srgb_mips.dds: DX10 header, BC7_UNORM_SRGB, 8x8, 4 levels. Each block is mode 6 with the
  color (255, 1, 129, 255).
- rgba8_8x4_mips.dds: DX10 header, R8G8B8A8_UNORM, 8x4, 4 levels. Level n is (10 + n, 20 + n, 30 + n, 255).
- bgra8_legacy_2x2.dds: legacy header, 32-bit masks of B8G8R8A8, 2x2, 1 level. Each texel is RGBA (10, 20, 30, 40).

Run from anywhere: python3 generate_fixture.py
"""

import struct
from pathlib import Path

HERE = Path(__file__).resolve().parent

DDSD_CAPS, DDSD_HEIGHT, DDSD_WIDTH, DDSD_PIXELFORMAT = 0x1, 0x2, 0x4, 0x1000
DDSD_MIPMAPCOUNT, DDSD_LINEARSIZE, DDSD_PITCH = 0x20000, 0x80000, 0x8
DDPF_ALPHAPIXELS, DDPF_FOURCC, DDPF_RGB = 0x1, 0x4, 0x40
DDSCAPS_COMPLEX, DDSCAPS_TEXTURE, DDSCAPS_MIPMAP = 0x8, 0x1000, 0x400000
DXGI_R8G8B8A8_UNORM, DXGI_BC7_UNORM_SRGB = 28, 99
D3D10_RESOURCE_DIMENSION_TEXTURE2D = 3


def fourcc(text):
    return struct.unpack("<I", text.encode("ascii"))[0]


def header(width, height, levels, pixel_format, linear_size):
    flags = DDSD_CAPS | DDSD_HEIGHT | DDSD_WIDTH | DDSD_PIXELFORMAT
    flags |= DDSD_LINEARSIZE if linear_size else DDSD_PITCH
    caps = DDSCAPS_TEXTURE
    if levels > 1:
        flags |= DDSD_MIPMAPCOUNT
        caps |= DDSCAPS_COMPLEX | DDSCAPS_MIPMAP
    body = struct.pack("<7I", 124, flags, height, width, linear_size, 0, levels)
    body += b"\0" * 44 + pixel_format + struct.pack("<5I", caps, 0, 0, 0, 0)
    assert len(body) == 124
    return b"DDS " + body


def pixel_format(flags, four_cc=0, bits=0, masks=(0, 0, 0, 0)):
    return struct.pack("<8I", 32, flags, four_cc, bits, *masks)


def dx10(dxgi_format):
    return struct.pack("<5I", dxgi_format, D3D10_RESOURCE_DIMENSION_TEXTURE2D, 0, 1, 0)


def level_sizes(width, height, levels):
    return [(max(width >> level, 1), max(height >> level, 1)) for level in range(levels)]


def blocks(width, height):
    return ((width + 3) // 4) * ((height + 3) // 4)


def bc7_mode6_solid(r7, g7, b7, a7):
    # Fields from bit 0: mode (bit 6 set), R0 R1 G0 G1 B0 B1 A0 A1 (7 bits each), P0, P1, then 63 index bits of 0.
    # Each endpoint is (c7 << 1) | p with p = 1.
    bits, position = 1 << 6, 7
    for value in (r7, r7, g7, g7, b7, b7, a7, a7, 1, 1):
        width = 1 if position >= 63 else 7
        bits |= value << position
        position += width
    return bits.to_bytes(16, "little")


def write(name, data):
    (HERE / name).write_bytes(data)
    print(f"{name}: {len(data)} bytes")


def main():
    bc1_block = struct.pack("<HHI", 0xF800, 0x001F, 0)
    data = header(16, 16, 5, pixel_format(DDPF_FOURCC, fourcc("DXT1")), blocks(16, 16) * 8)
    data += b"".join(bc1_block * blocks(level_width, level_height) for level_width, level_height in level_sizes(16, 16, 5))
    write("bc1_16x16_mips.dds", data)

    bc7_block = bc7_mode6_solid(127, 0, 64, 127)
    data = header(8, 8, 4, pixel_format(DDPF_FOURCC, fourcc("DX10")), blocks(8, 8) * 16)
    data += dx10(DXGI_BC7_UNORM_SRGB)
    data += b"".join(bc7_block * blocks(level_width, level_height) for level_width, level_height in level_sizes(8, 8, 4))
    write("bc7_8x8_srgb_mips.dds", data)

    data = header(8, 4, 4, pixel_format(DDPF_FOURCC, fourcc("DX10")), 0)
    data += dx10(DXGI_R8G8B8A8_UNORM)
    data += b"".join(bytes((10 + level, 20 + level, 30 + level, 255)) * (level_width * level_height)
                     for level, (level_width, level_height) in enumerate(level_sizes(8, 4, 4)))
    write("rgba8_8x4_mips.dds", data)

    bgra_masks = (0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000)
    data = header(2, 2, 1, pixel_format(DDPF_RGB | DDPF_ALPHAPIXELS, bits=32, masks=bgra_masks), 2 * 4)
    data += bytes((30, 20, 10, 40)) * 4
    write("bgra8_legacy_2x2.dds", data)


if __name__ == "__main__":
    main()
