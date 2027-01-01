from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import preview_material_stages as preview
import shadercook


class StageCacheTests(unittest.TestCase):
    def test_validated_outputs_match_clean_cook_and_recover_from_damage(self):
        with tempfile.TemporaryDirectory() as work:
            folder = Path(work)
            cache = folder / 'cache'
            rows = []
            for name in ('a', 'b'):
                directory = folder / name
                directory.mkdir()
                (directory / 'stage.vert').write_text('#version 450\nvoid main(){gl_Position=vec4(0.0);}')
                (directory / 'stage.frag').write_text(
                    '#version 450\n#extension GL_GOOGLE_include_directive : require\n#include "value.inc"\n'
                    'layout(location=0) out vec4 o;void main(){o=vec4(VALUE);}')
                rows.append(dict(dir=str(directory), name=name, defines=[], roots=[str(folder)]))
            include = folder / 'value.inc'
            include.write_text('#define VALUE 0.5\n')
            tools, _ = preview.Toolchain()
            self.assertEqual(preview.Cook(rows, cache, 2), (2, 2))
            self.assertEqual(preview.Cook(rows, cache, 2), (0, 4))
            include.write_text('#define VALUE 0.7\n')
            self.assertEqual(preview.Cook(rows, cache, 2), (1, 3))
            for suffix in ('vert', 'frag'):
                source = folder / 'a' / ('stage.' + suffix)
                clean = folder / 'clean.wgsl'
                shadercook.CookFile(source, shadercook.kStageByExtension[source.suffix],
                                    *tools, True, [], [folder], clean, folder)
                self.assertEqual(clean.read_bytes(), (folder / 'b' / (suffix + '.wgsl')).read_bytes())
            for path in cache.glob('*/*'):
                path.write_bytes(b'partial')
            self.assertEqual(preview.Cook(rows, cache, 2), (2, 2))
            with patch.object(preview, 'Toolchain', return_value=(tools, b'new tools')):
                self.assertEqual(preview.Cook(rows, cache, 2), (2, 2))
            (folder / 'a' / 'value.inc').write_text('#error reject shadowed include\n')
            with self.assertRaises(shadercook.CookError):
                preview.Cook(rows, cache, 2)
