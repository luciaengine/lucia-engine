"""Pack the package's static ES modules for native hosts without a filesystem loader."""
import re
import sys
from pathlib import Path

modules = {}
source = ['"use strict";']


def emit(path):
    path = path.resolve()
    if path in modules:
        return modules[path]
    name = f'module{len(modules)}'
    modules[path] = name
    body = path.read_text(encoding="utf-8")

    def require(match):
        spec, relative = match.groups()
        dep = emit(path.parent / relative)
        if not spec:
            return ''
        return f'const {spec} = {dep}' + ('' if spec.startswith('{') else '.default') + ';'

    body = re.sub(r"^import (?:(.+?) from )?'(\..+?)';", require, body, flags=re.M)
    exports = re.findall(r"^export (?:const|function|class) (\w+)", body, flags=re.M)
    if 'export default function create(' in body:
        exports.append('default: create')
        body = body.replace('export default function create(', 'function create(')
    body = re.sub(r'^export (?=const |function |class )', '', body, flags=re.M)
    if re.search(r'^(?:export|import) ', body, re.M):
        raise ValueError(f'Unsupported module declaration in {path}')
    source.append(f'const {name} = (() => {{\n{body}\nreturn {{{", ".join(exports)}}};\n}})();')
    return name


emit(Path(__file__).parent / 'src/native.js')
data = '\n'.join(source).encode()
with Path(sys.argv[1]).open('w', encoding='ascii') as out:
    out.write('static constexpr unsigned char kIslandScript[] = {\n')
    for start in range(0, len(data), 32):
        out.write(','.join(map(str, data[start:start+32])) + ',\n')
    out.write('0};\n')
    for name in sys.argv[2:]:
        data = Path(name).read_bytes()
        out.write(f'static constexpr unsigned char k{Path(name).stem}[] = {{')
        out.write(','.join(map(str, data)) + '};\n')
