"""Deterministic offline packer for ClusterLOD web streaming page containers (.gclod).

Container layout (little-endian):
  Header (40 bytes, <8sIIIIQII):
    magic (8s)        = b"GECLOD01"
    version (uint32)  = 1
    page_count (u32)  = number of directory entries
    flags (uint32)    = 0
    alignment (u32)   = payload alignment in bytes (default 16, power of two)
    total_bytes (u64) = total container size in bytes
    index_crc32 (u32) = CRC32 over the directory table bytes
    reserved (u32)    = 0

  Directory table (page_count * 64 bytes, <IIQIIIIQ6f per entry, sorted by page_index):
    page_index (u32), lod_level (u32), offset (u64), vertex_bytes (u32), index_bytes (u32),
    total_bytes (u32), crc32 (u32), fnv1a64 (u64), bounds_min (3 x f32), bounds_max (3 x f32)

  Payloads: vertex_data followed immediately by index_data, zero-padded to `alignment`.
"""

from __future__ import annotations

import argparse
import json
import math
import struct
import sys
import zlib
from dataclasses import dataclass
from pathlib import Path
from typing import Sequence

sys.path.insert(0, str(Path(__file__).resolve().parent))
import content_archive  # noqa: E402

kContainerMagic = b"GECLOD01"
kContainerVersion = 1
kDefaultAlignment = 16
kHeaderStruct = struct.Struct("<8sIIIIQII")
kEntryStruct = struct.Struct("<IIQIIIIQ6f")
assert kHeaderStruct.size == 40
assert kEntryStruct.size == 64


class ClusterLodPackError(Exception):
    """Raised when ClusterLOD input data or a packed container is invalid."""


@dataclass(frozen=True)
class ClusterLodPageInput:
    """Raw vertex/index cluster payload and bounds for one streamed page."""

    page_index: int
    lod_level: int
    vertex_data: bytes
    index_data: bytes
    bounds_min: tuple[float, float, float]
    bounds_max: tuple[float, float, float]


def _align_up(value: int, alignment: int) -> int:
    return (value + alignment - 1) & ~(alignment - 1)


def _validate_alignment(alignment: int) -> None:
    if alignment <= 0 or (alignment & (alignment - 1)) != 0:
        raise ClusterLodPackError(f"alignment must be a positive power of two (got {alignment}).")


def _validate_bounds(
    bounds_min: Sequence[float], bounds_max: Sequence[float], page_index: int
) -> tuple[tuple[float, float, float], tuple[float, float, float]]:
    if len(bounds_min) != 3 or len(bounds_max) != 3:
        raise ClusterLodPackError(f"page {page_index}: bounds_min and bounds_max must have 3 floats.")
    min_vals = tuple(float(v) for v in bounds_min)
    max_vals = tuple(float(v) for v in bounds_max)
    for axis in range(3):
        if not math.isfinite(min_vals[axis]) or not math.isfinite(max_vals[axis]):
            raise ClusterLodPackError(f"page {page_index}: bounds must be finite numbers.")
        if min_vals[axis] > max_vals[axis]:
            raise ClusterLodPackError(
                f"page {page_index}: bounds_min[{axis}] ({min_vals[axis]}) exceeds bounds_max[{axis}] ({max_vals[axis]})."
            )
    return min_vals, max_vals  # type: ignore[return-value]


def pack_cluster_lod(
    pages: Sequence[ClusterLodPageInput],
    container_path: Path,
    manifest_path: Path | None = None,
    alignment: int = kDefaultAlignment,
) -> dict:
    """Pack `pages` deterministically into `container_path` and optional `manifest_path` JSON."""
    _validate_alignment(alignment)
    if not pages:
        raise ClusterLodPackError("Cannot pack an empty ClusterLOD page list.")

    sorted_pages = sorted(pages, key=lambda page: page.page_index)
    seen_indices: set[int] = set()
    for page in sorted_pages:
        if page.page_index < 0:
            raise ClusterLodPackError(f"page_index must be non-negative (got {page.page_index}).")
        if page.lod_level < 0:
            raise ClusterLodPackError(f"page {page.page_index}: lod_level must be non-negative (got {page.lod_level}).")
        if page.page_index in seen_indices:
            raise ClusterLodPackError(f"Duplicate page_index {page.page_index}.")
        seen_indices.add(page.page_index)
        _validate_bounds(page.bounds_min, page.bounds_max, page.page_index)
        if not page.vertex_data and not page.index_data:
            raise ClusterLodPackError(f"page {page.page_index}: payload is empty.")

    directory_offset = kHeaderStruct.size
    payload_cursor = _align_up(directory_offset + len(sorted_pages) * kEntryStruct.size, alignment)

    directory_bytes = bytearray()
    payload_chunks: list[bytes] = []
    manifest_pages: list[dict] = []

    leading_pad = payload_cursor - (directory_offset + len(sorted_pages) * kEntryStruct.size)
    if leading_pad:
        payload_chunks.append(b"\x00" * leading_pad)

    for page in sorted_pages:
        bmin, bmax = _validate_bounds(page.bounds_min, page.bounds_max, page.page_index)
        payload = page.vertex_data + page.index_data
        byte_length = len(payload)
        crc32 = zlib.crc32(payload) & 0xFFFFFFFF
        fnv1a = content_archive.Fnv1a64(payload)
        offset = payload_cursor

        directory_bytes.extend(
            kEntryStruct.pack(
                page.page_index,
                page.lod_level,
                offset,
                len(page.vertex_data),
                len(page.index_data),
                byte_length,
                crc32,
                fnv1a,
                bmin[0],
                bmin[1],
                bmin[2],
                bmax[0],
                bmax[1],
                bmax[2],
            )
        )
        payload_chunks.append(payload)
        padded_len = _align_up(byte_length, alignment)
        if padded_len > byte_length:
            payload_chunks.append(b"\x00" * (padded_len - byte_length))
        payload_cursor += padded_len

        manifest_pages.append(
            {
                "boundsMax": [round(v, 6) for v in bmax],
                "boundsMin": [round(v, 6) for v in bmin],
                "byteLength": byte_length,
                "crc32": f"0x{crc32:08x}",
                "fnv1a64": f"0x{fnv1a:016x}",
                "indexBytes": len(page.index_data),
                "lodLevel": page.lod_level,
                "offset": offset,
                "pageIndex": page.page_index,
                "vertexBytes": len(page.vertex_data),
            }
        )

    index_crc32 = zlib.crc32(directory_bytes) & 0xFFFFFFFF
    header_bytes = kHeaderStruct.pack(
        kContainerMagic,
        kContainerVersion,
        len(sorted_pages),
        0,
        alignment,
        payload_cursor,
        index_crc32,
        0,
    )
    container_bytes = header_bytes + bytes(directory_bytes) + b"".join(payload_chunks)
    if len(container_bytes) != payload_cursor:
        raise ClusterLodPackError("Internal size mismatch while packing ClusterLOD container.")

    container_path = Path(container_path)
    container_path.parent.mkdir(parents=True, exist_ok=True)
    container_path.write_bytes(container_bytes)

    manifest = {
        "alignment": alignment,
        "containerBytes": len(container_bytes),
        "containerCrc32": f"0x{zlib.crc32(container_bytes) & 0xFFFFFFFF:08x}",
        "containerFile": container_path.name,
        "containerFnv1a64": f"0x{content_archive.Fnv1a64(container_bytes):016x}",
        "format": "geclod",
        "pageCount": len(sorted_pages),
        "pages": manifest_pages,
        "version": kContainerVersion,
    }
    if manifest_path is not None:
        manifest_path = Path(manifest_path)
        manifest_path.parent.mkdir(parents=True, exist_ok=True)
        with manifest_path.open("w", encoding="utf-8", newline="\n") as handle:
            handle.write(json.dumps(manifest, indent=2, sort_keys=True) + "\n")
    return manifest


def read_cluster_lod_header(data: bytes) -> tuple[dict, list[dict]]:
    """Parse and validate a ClusterLOD container header and directory table."""
    if len(data) < kHeaderStruct.size:
        raise ClusterLodPackError(f"Truncated header: expected at least {kHeaderStruct.size} bytes, got {len(data)}.")
    magic, version, page_count, flags, alignment, total_bytes, index_crc32, _ = kHeaderStruct.unpack_from(data, 0)
    if magic != kContainerMagic:
        raise ClusterLodPackError(f"Invalid magic {magic!r}; expected {kContainerMagic!r}.")
    if version != kContainerVersion:
        raise ClusterLodPackError(f"Unsupported container version {version}; expected {kContainerVersion}.")
    _validate_alignment(alignment)
    if page_count == 0:
        raise ClusterLodPackError("Container has zero pages.")
    if total_bytes != len(data):
        raise ClusterLodPackError(f"Container size mismatch: header says {total_bytes} bytes, got {len(data)}.")

    dir_start = kHeaderStruct.size
    dir_end = dir_start + page_count * kEntryStruct.size
    if dir_end > len(data):
        raise ClusterLodPackError("Truncated directory table.")

    dir_bytes = data[dir_start:dir_end]
    actual_index_crc32 = zlib.crc32(dir_bytes) & 0xFFFFFFFF
    if actual_index_crc32 != index_crc32:
        raise ClusterLodPackError(
            f"Directory CRC32 mismatch: expected 0x{index_crc32:08x}, got 0x{actual_index_crc32:08x}."
        )

    entries: list[dict] = []
    seen_indices: set[int] = set()
    occupied_end = dir_end
    for i in range(page_count):
        (
            page_index,
            lod_level,
            offset,
            vertex_bytes,
            index_bytes,
            byte_length,
            crc32,
            fnv1a,
            min_x,
            min_y,
            min_z,
            max_x,
            max_y,
            max_z,
        ) = kEntryStruct.unpack_from(dir_bytes, i * kEntryStruct.size)
        if page_index in seen_indices:
            raise ClusterLodPackError(f"Duplicate directory entry for page {page_index}.")
        seen_indices.add(page_index)
        if vertex_bytes + index_bytes != byte_length or byte_length == 0:
            raise ClusterLodPackError(f"page {page_index}: invalid payload sizes.")
        if offset % alignment != 0:
            raise ClusterLodPackError(f"page {page_index}: offset {offset} is not aligned to {alignment} bytes.")
        if offset < occupied_end or offset + byte_length > len(data):
            raise ClusterLodPackError(f"page {page_index}: payload range [{offset}, {offset + byte_length}) is invalid.")
        bmin, bmax = _validate_bounds((min_x, min_y, min_z), (max_x, max_y, max_z), page_index)
        occupied_end = offset + byte_length
        entries.append(
            {
                "page_index": page_index,
                "lod_level": lod_level,
                "offset": offset,
                "vertex_bytes": vertex_bytes,
                "index_bytes": index_bytes,
                "total_bytes": byte_length,
                "crc32": crc32,
                "fnv1a64": fnv1a,
                "bounds_min": bmin,
                "bounds_max": bmax,
            }
        )

    header = {
        "magic": magic,
        "version": version,
        "page_count": page_count,
        "flags": flags,
        "alignment": alignment,
        "total_bytes": total_bytes,
        "index_crc32": index_crc32,
    }
    return header, entries


def extract_cluster_lod_page(data: bytes, page_index: int) -> tuple[bytes, bytes, dict]:
    """Extract and verify one page's `(vertex_bytes, index_bytes, entry)` from container bytes."""
    _, entries = read_cluster_lod_header(data)
    match = next((entry for entry in entries if entry["page_index"] == page_index), None)
    if match is None:
        raise ClusterLodPackError(f"page_index {page_index} is not present in container.")
    start = match["offset"]
    end = start + match["total_bytes"]
    payload = data[start:end]
    actual_crc32 = zlib.crc32(payload) & 0xFFFFFFFF
    if actual_crc32 != match["crc32"]:
        raise ClusterLodPackError(
            f"page {page_index} CRC32 mismatch: expected 0x{match['crc32']:08x}, got 0x{actual_crc32:08x}."
        )
    actual_fnv = content_archive.Fnv1a64(payload)
    if actual_fnv != match["fnv1a64"]:
        raise ClusterLodPackError(
            f"page {page_index} FNV-1a 64 mismatch: expected 0x{match['fnv1a64']:016x}, got 0x{actual_fnv:016x}."
        )
    split = match["vertex_bytes"]
    return payload[:split], payload[split:], match


def verify_cluster_lod_container(container_path: Path, manifest_path: Path | None = None) -> dict:
    """Verify container structure, every page hash, and optional manifest agreement."""
    data = Path(container_path).read_bytes()
    header, entries = read_cluster_lod_header(data)
    for entry in entries:
        extract_cluster_lod_page(data, entry["page_index"])

    container_crc = f"0x{zlib.crc32(data) & 0xFFFFFFFF:08x}"
    container_fnv = f"0x{content_archive.Fnv1a64(data):016x}"
    if manifest_path is not None:
        manifest = json.loads(Path(manifest_path).read_text(encoding="utf-8"))
        if manifest.get("format") != "geclod" or manifest.get("version") != kContainerVersion:
            raise ClusterLodPackError("Manifest format or version does not match container.")
        if manifest.get("containerBytes") != len(data):
            raise ClusterLodPackError("Manifest containerBytes does not match container file size.")
        if manifest.get("containerCrc32") != container_crc:
            raise ClusterLodPackError("Manifest containerCrc32 does not match container.")
        if manifest.get("containerFnv1a64") != container_fnv:
            raise ClusterLodPackError("Manifest containerFnv1a64 does not match container.")
        manifest_pages = manifest.get("pages", [])
        if len(manifest_pages) != len(entries):
            raise ClusterLodPackError("Manifest page count does not match container.")
        for entry, mp in zip(entries, manifest_pages):
            if mp.get("pageIndex") != entry["page_index"] or mp.get("offset") != entry["offset"]:
                raise ClusterLodPackError(f"Manifest entry mismatch for page {entry['page_index']}.")
            if mp.get("crc32") != f"0x{entry['crc32']:08x}" or mp.get("fnv1a64") != f"0x{entry['fnv1a64']:016x}":
                raise ClusterLodPackError(f"Manifest hash mismatch for page {entry['page_index']}.")
    return {
        "pageCount": header["page_count"],
        "containerBytes": len(data),
        "containerCrc32": container_crc,
        "containerFnv1a64": container_fnv,
    }


def _load_spec_pages(spec_path: Path) -> list[ClusterLodPageInput]:
    spec = json.loads(spec_path.read_text(encoding="utf-8"))
    pages: list[ClusterLodPageInput] = []
    base = spec_path.parent
    for item in spec.get("pages", []):
        vertex_path = Path(item["vertexFile"])
        index_path = Path(item["indexFile"])
        if not vertex_path.is_absolute():
            vertex_path = base / vertex_path
        if not index_path.is_absolute():
            index_path = base / index_path
        bmin = item["boundsMin"]
        bmax = item["boundsMax"]
        pages.append(
            ClusterLodPageInput(
                page_index=int(item["pageIndex"]),
                lod_level=int(item.get("lodLevel", 0)),
                vertex_data=vertex_path.read_bytes(),
                index_data=index_path.read_bytes(),
                bounds_min=(float(bmin[0]), float(bmin[1]), float(bmin[2])),
                bounds_max=(float(bmax[0]), float(bmax[1]), float(bmax[2])),
            )
        )
    return pages


def main(argv: Sequence[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Pack or verify deterministic ClusterLOD web streaming containers.")
    sub = parser.add_subparsers(dest="command", required=True)

    pack_cmd = sub.add_parser("pack", help="Pack vertex/index cluster payloads into a .gclod container.")
    pack_cmd.add_argument("--input", required=True, type=Path, help="JSON spec listing pages.")
    pack_cmd.add_argument("--output", required=True, type=Path, help="Destination .gclod container path.")
    pack_cmd.add_argument("--manifest", type=Path, default=None, help="Optional destination manifest JSON path.")
    pack_cmd.add_argument("--alignment", type=int, default=kDefaultAlignment, help="Page payload byte alignment.")

    verify_cmd = sub.add_parser("verify", help="Verify a .gclod container and optional manifest.")
    verify_cmd.add_argument("--container", required=True, type=Path, help="Container path to verify.")
    verify_cmd.add_argument("--manifest", type=Path, default=None, help="Optional manifest JSON path.")

    args = parser.parse_args(argv)
    try:
        if args.command == "pack":
            pages = _load_spec_pages(args.input)
            pack_cluster_lod(pages, args.output, args.manifest, args.alignment)
        else:
            verify_cluster_lod_container(args.container, args.manifest)
    except (ClusterLodPackError, OSError, KeyError, ValueError, json.JSONDecodeError) as error:
        print(f"pack_cluster_lod: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
