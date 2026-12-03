"""Cook a closed cube, check its signed samples, and reject an open shell."""
import argparse
import math
from pathlib import Path
import struct
import subprocess
import tempfile


CUBE = """o Cube
v -0.5 -0.5 -0.5
v 0.5 -0.5 -0.5
v 0.5 0.5 -0.5
v -0.5 0.5 -0.5
v -0.5 -0.5 0.5
v 0.5 -0.5 0.5
v 0.5 0.5 0.5
v -0.5 0.5 0.5
f 1 4 3
f 1 3 2
f 5 6 7
f 5 7 8
f 1 5 8
f 1 8 4
f 2 3 7
f 2 7 6
f 1 2 6
f 1 6 5
f 4 8 7
f 4 7 3
"""


def check_cube(path, size):
    data = path.read_bytes()
    assert data[:12] == b"\xabKTX 20\xbb\r\n\x1a\n"
    assert struct.unpack_from("<4I", data, 12) == (37, 1, size * size, size)
    offset, length, raw_length = struct.unpack_from("<3Q", data, 80)
    assert length == raw_length == size**3 * 4
    extent = (size - 1) / (size - 5)
    for z in range(size):
        for y in range(size):
            for x in range(size):
                edge = [abs((axis / (size - 1) - 0.5) * extent) - 0.5 for axis in (x, y, z)]
                want = math.sqrt(sum(max(v, 0) ** 2 for v in edge)) + min(max(edge), 0)
                address = offset + ((y * size + z) * size + x) * 4
                packed = int.from_bytes(data[address:address + 2], "big")
                actual = (2 * packed / 65535 - 1) * extent
                assert abs(actual - want) < 2 * extent / 65535, (x, y, z, actual, want)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--tool", type=Path, required=True)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as work:
        root = Path(work)
        model = root / "cube.obj"
        model.write_text(CUBE)
        output = root / "cube.ktx2"
        subprocess.run([args.tool, model, "0", "16", output], check=True)
        check_cube(output, 16)
        model.write_text(CUBE.rsplit("f ", 1)[0])
        open_output = root / "open.ktx2"
        result = subprocess.run([args.tool, model, "0", "16", open_output], capture_output=True, text=True)
        assert result.returncode != 0 and "closed mesh" in result.stderr, result.stderr
        assert not open_output.exists()


if __name__ == "__main__":
    main()
