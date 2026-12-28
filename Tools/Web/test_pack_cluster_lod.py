"""Unit tests for Tools/Web/pack_cluster_lod.py."""

from __future__ import annotations

import json
import struct
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import content_archive  # noqa: E402
import pack_cluster_lod  # noqa: E402


def _make_sample_pages() -> list[pack_cluster_lod.ClusterLodPageInput]:
    return [
        pack_cluster_lod.ClusterLodPageInput(
            page_index=0,
            lod_level=0,
            vertex_data=b"\x01\x02\x03\x04" * 8,
            index_data=struct.pack("<6I", 0, 1, 2, 2, 1, 3),
            bounds_min=(-1.0, -2.0, -3.0),
            bounds_max=(1.0, 2.0, 3.0),
        ),
        pack_cluster_lod.ClusterLodPageInput(
            page_index=1,
            lod_level=1,
            vertex_data=b"\xAA\xBB\xCC" * 10,
            index_data=struct.pack("<3I", 0, 2, 1),
            bounds_min=(0.0, 0.0, 0.0),
            bounds_max=(4.0, 5.0, 6.0),
        ),
    ]


class PackClusterLodTests(unittest.TestCase):
    def test_round_trip_container_and_manifest(self) -> None:
        pages = _make_sample_pages()
        with tempfile.TemporaryDirectory(prefix="clod_test_") as tmp:
            root = Path(tmp)
            container = root / "asset.gclod"
            manifest_path = root / "asset.manifest.json"
            manifest = pack_cluster_lod.pack_cluster_lod(pages, container, manifest_path)

            self.assertEqual(manifest["format"], "geclod")
            self.assertEqual(manifest["version"], 1)
            self.assertEqual(manifest["pageCount"], 2)
            self.assertTrue(container.is_file())
            self.assertTrue(manifest_path.is_file())

            raw = container.read_bytes()
            self.assertEqual(manifest["containerBytes"], len(raw))
            self.assertEqual(manifest["containerCrc32"], f"0x{zlib.crc32(raw) & 0xFFFFFFFF:08x}")
            self.assertEqual(manifest["containerFnv1a64"], f"0x{content_archive.Fnv1a64(raw):016x}")

            header, entries = pack_cluster_lod.read_cluster_lod_header(raw)
            self.assertEqual(header["page_count"], 2)
            self.assertEqual(header["total_bytes"], len(raw))
            self.assertEqual(len(entries), 2)

            for expected in pages:
                vertex_bytes, index_bytes, entry = pack_cluster_lod.extract_cluster_lod_page(
                    raw, expected.page_index
                )
                self.assertEqual(vertex_bytes, expected.vertex_data)
                self.assertEqual(index_bytes, expected.index_data)
                self.assertEqual(entry["lod_level"], expected.lod_level)
                payload = expected.vertex_data + expected.index_data
                self.assertEqual(entry["crc32"], zlib.crc32(payload) & 0xFFFFFFFF)
                self.assertEqual(entry["fnv1a64"], content_archive.Fnv1a64(payload))
                self.assertEqual(entry["offset"] % header["alignment"], 0)
                for got, want in zip(entry["bounds_min"], expected.bounds_min):
                    self.assertAlmostEqual(got, want, places=5)
                for got, want in zip(entry["bounds_max"], expected.bounds_max):
                    self.assertAlmostEqual(got, want, places=5)

            verified = pack_cluster_lod.verify_cluster_lod_container(container, manifest_path)
            self.assertEqual(verified["pageCount"], 2)

    def test_deterministic_output_independent_of_input_order(self) -> None:
        pages = _make_sample_pages()
        with tempfile.TemporaryDirectory(prefix="clod_det_") as tmp:
            root = Path(tmp)
            container_a = root / "a.gclod"
            manifest_a = root / "a.json"
            container_b = root / "b.gclod"
            manifest_b = root / "b.json"

            pack_cluster_lod.pack_cluster_lod(pages, container_a, manifest_a)
            pack_cluster_lod.pack_cluster_lod(list(reversed(pages)), container_b, manifest_b)

            self.assertEqual(container_a.read_bytes(), container_b.read_bytes())
            # Compare manifests ignoring containerFile name.
            data_a = json.loads(manifest_a.read_text(encoding="utf-8"))
            data_b = json.loads(manifest_b.read_text(encoding="utf-8"))
            data_a.pop("containerFile")
            data_b.pop("containerFile")
            self.assertEqual(data_a, data_b)

    def test_rejects_malformed_and_truncated_containers(self) -> None:
        pages = _make_sample_pages()
        with tempfile.TemporaryDirectory(prefix="clod_bad_") as tmp:
            root = Path(tmp)
            container = root / "good.gclod"
            pack_cluster_lod.pack_cluster_lod(pages, container)
            raw = bytearray(container.read_bytes())

            # Truncated header
            with self.assertRaises(pack_cluster_lod.ClusterLodPackError):
                pack_cluster_lod.read_cluster_lod_header(bytes(raw[:16]))

            # Bad magic
            bad_magic = bytearray(raw)
            bad_magic[0:4] = b"NOPE"
            with self.assertRaises(pack_cluster_lod.ClusterLodPackError):
                pack_cluster_lod.read_cluster_lod_header(bytes(bad_magic))

            # Unsupported version
            bad_version = bytearray(raw)
            struct.pack_into("<I", bad_version, 8, 99)
            with self.assertRaises(pack_cluster_lod.ClusterLodPackError):
                pack_cluster_lod.read_cluster_lod_header(bytes(bad_version))

            # Truncated payload
            with self.assertRaises(pack_cluster_lod.ClusterLodPackError):
                pack_cluster_lod.read_cluster_lod_header(bytes(raw[:-4]))

            # Corrupted directory entry -> index CRC mismatch
            bad_dir = bytearray(raw)
            bad_dir[44] ^= 0x01
            with self.assertRaises(pack_cluster_lod.ClusterLodPackError):
                pack_cluster_lod.read_cluster_lod_header(bytes(bad_dir))

            # Corrupted page payload -> payload CRC32 mismatch on extract
            _, entries = pack_cluster_lod.read_cluster_lod_header(bytes(raw))
            bad_payload = bytearray(raw)
            bad_payload[entries[0]["offset"]] ^= 0xFF
            with self.assertRaises(pack_cluster_lod.ClusterLodPackError):
                pack_cluster_lod.extract_cluster_lod_page(bytes(bad_payload), 0)

            # Out-of-range page index
            with self.assertRaises(pack_cluster_lod.ClusterLodPackError):
                pack_cluster_lod.extract_cluster_lod_page(bytes(raw), 5)

    def test_rejects_invalid_pack_inputs(self) -> None:
        with tempfile.TemporaryDirectory(prefix="clod_invalid_") as tmp:
            out = Path(tmp) / "out.gclod"
            with self.assertRaises(pack_cluster_lod.ClusterLodPackError):
                pack_cluster_lod.pack_cluster_lod([], out)

            bad_bounds = pack_cluster_lod.ClusterLodPageInput(
                page_index=0,
                lod_level=0,
                vertex_data=b"abc",
                index_data=b"def",
                bounds_min=(5.0, 0.0, 0.0),
                bounds_max=(1.0, 0.0, 0.0),
            )
            with self.assertRaises(pack_cluster_lod.ClusterLodPackError):
                pack_cluster_lod.pack_cluster_lod([bad_bounds], out)

            dup = _make_sample_pages()
            dup.append(dup[0])
            with self.assertRaises(pack_cluster_lod.ClusterLodPackError):
                pack_cluster_lod.pack_cluster_lod(dup, out)

    def test_cli_pack_and_verify_round_trip(self) -> None:
        with tempfile.TemporaryDirectory(prefix="clod_cli_") as tmp:
            root = Path(tmp)
            v0 = root / "p0.vert"
            i0 = root / "p0.idx"
            v0.write_bytes(b"\x10\x20\x30\x40" * 4)
            i0.write_bytes(struct.pack("<3I", 0, 1, 2))
            spec = root / "spec.json"
            spec.write_text(
                json.dumps(
                    {
                        "pages": [
                            {
                                "pageIndex": 0,
                                "lodLevel": 0,
                                "vertexFile": str(v0),
                                "indexFile": str(i0),
                                "boundsMin": [-1, -1, -1],
                                "boundsMax": [1, 1, 1],
                            }
                        ]
                    }
                ),
                encoding="utf-8",
            )
            container = root / "cli.gclod"
            manifest = root / "cli.json"
            rc = pack_cluster_lod.main(
                ["pack", "--input", str(spec), "--output", str(container), "--manifest", str(manifest)]
            )
            self.assertEqual(rc, 0)
            rc_verify = pack_cluster_lod.main(
                ["verify", "--container", str(container), "--manifest", str(manifest)]
            )
            self.assertEqual(rc_verify, 0)

            # Corrupt manifest hash -> verify rejects
            data = json.loads(manifest.read_text(encoding="utf-8"))
            data["containerCrc32"] = "0x00000000"
            manifest.write_text(json.dumps(data), encoding="utf-8")
            self.assertNotEqual(
                pack_cluster_lod.main(
                    ["verify", "--container", str(container), "--manifest", str(manifest)]
                ),
                0,
            )


if __name__ == "__main__":
    unittest.main()
