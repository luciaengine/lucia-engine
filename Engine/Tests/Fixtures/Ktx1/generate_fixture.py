"""Generates the KTX1 fixtures of Engine/Tests/TextureAssetKtx1Tests.cpp. Every texel of a level has one color.

- rgba8_8x4_mips.ktx: GL_RGBA8, 8x4, 4 levels, one key/value pair. Level n is (10 + n, 20 + n, 30 + n, 255).
- rgba8_8x4_mips_big_endian.ktx: the same texture with every header and size field big-endian.
- bc1_16x16_mips.ktx: GL_COMPRESSED_RGB_S3TC_DXT1_EXT, 16x16, 5 levels. Each block is red (color0 0xF800, indices 0).
- bc7_8x8_srgb_mips.ktx: GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM, 8x8, 4 levels. Each block is mode 6 with the color
  (255, 1, 129, 255), the block of the DDS fixture bc7_8x8_srgb_mips.dds.

Run from anywhere: python3 generate_fixture.py
"""

import importlib.util
import struct
from pathlib import Path

HERE = Path(__file__).resolve().parent

IDENTIFIER = b"\xabKTX 11\xbb\r\n\x1a\n"
ENDIANNESS = 0x04030201
GL_UNSIGNED_BYTE, GL_RGBA = 0x1401, 0x1908
GL_RGB, GL_RGBA8 = 0x1907, 0x8058
GL_COMPRESSED_RGB_S3TC_DXT1_EXT = 0x83F0
GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM = 0x8E8D


def load_dds_generator():
    spec = importlib.util.spec_from_file_location("dds_fixture", HERE.parent / "Dds" / "generate_fixture.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def key_value(key, value):
    pair = key.encode("ascii") + b"\0" + value.encode("ascii") + b"\0"
    return len(pair), pair + b"\0" * (-len(pair) % 4)


def ktx1(order, gl_type, gl_format, internal_format, base_format, width, height, levels, key_values=()):
    """A 2D KTX1 file. `levels` holds the bytes of each level, level 0 first."""
    kvd = b"".join(struct.pack(order + "I", size) + pair for size, pair in key_values)
    type_size = 1
    data = IDENTIFIER + struct.pack(order + "13I", ENDIANNESS, gl_type, type_size, gl_format, internal_format,
                                    base_format, width, height, 0, 0, 1, len(levels), len(kvd))
    data += kvd
    for level in levels:
        data += struct.pack(order + "I", len(level)) + level + b"\0" * (-len(level) % 4)
    return data


def write(name, data):
    (HERE / name).write_bytes(data)
    print(f"{name}: {len(data)} bytes")


def main():
    dds = load_dds_generator()

    orientation = [key_value("KTXorientation", "S=r,T=d")]
    rgba_levels = [bytes((10 + level, 20 + level, 30 + level, 255)) * (level_width * level_height)
                   for level, (level_width, level_height) in enumerate(dds.level_sizes(8, 4, 4))]
    for order, name in (("<", "rgba8_8x4_mips.ktx"), (">", "rgba8_8x4_mips_big_endian.ktx")):
        write(name, ktx1(order, GL_UNSIGNED_BYTE, GL_RGBA, GL_RGBA8, GL_RGBA, 8, 4, rgba_levels, orientation))

    bc1_block = struct.pack("<HHI", 0xF800, 0x001F, 0)
    bc1_levels = [bc1_block * dds.blocks(level_width, level_height)
                  for level_width, level_height in dds.level_sizes(16, 16, 5)]
    write("bc1_16x16_mips.ktx", ktx1("<", 0, 0, GL_COMPRESSED_RGB_S3TC_DXT1_EXT, GL_RGB, 16, 16, bc1_levels))

    bc7_block = dds.bc7_mode6_solid(127, 0, 64, 127)
    bc7_levels = [bc7_block * dds.blocks(level_width, level_height)
                  for level_width, level_height in dds.level_sizes(8, 8, 4)]
    write("bc7_8x8_srgb_mips.ktx", ktx1("<", 0, 0, GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM, GL_RGBA, 8, 8, bc7_levels))


if __name__ == "__main__":
    main()
