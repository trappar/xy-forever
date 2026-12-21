"""The repository's Python packages and what each module imports, read from the source (ast): every import,
a function's too, relative ones resolved. For tests that hold a set of modules to what they import."""

import ast
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PACKAGES = {'xy_forever': ROOT / 'clients/python/src/xy_forever', 'xyf_dev': ROOT / 'xyf_dev'}


def module_file(name):
    """The file of a module of the repository's packages (dotted name), or None."""
    top, _, rest = name.partition('.')
    if top not in PACKAGES:
        return None
    base = PACKAGES[top].joinpath(*rest.split('.')) if rest else PACKAGES[top]
    for path in (base.with_suffix('.py'), base / '__init__.py'):
        if path.is_file():
            return path
    return None


def module_name(path):
    """The dotted name of one of the packages' files."""
    path = Path(path).resolve()
    for top, folder in PACKAGES.items():
        if path.is_relative_to(folder):
            parts = [top, *path.relative_to(folder).with_suffix('').parts]
            return '.'.join(parts[:-1] if parts[-1] == '__init__' else parts)
    raise ValueError('%s is in no package' % path)


def imports(path):
    """The absolute names a module imports: `from P import n` names P.n when that is a module, else P."""
    path = Path(path)
    package = module_name(path) if path.name == '__init__.py' else module_name(path).rpartition('.')[0]
    found = set()
    for node in ast.walk(ast.parse(path.read_text())):
        if isinstance(node, ast.Import):
            found |= {a.name for a in node.names}
        elif isinstance(node, ast.ImportFrom):
            base = node.module or ''
            if node.level:
                parent = package.split('.')
                parent = parent[: len(parent) - node.level + 1]
                base = '.'.join(parent + ([base] if base else []))
            for a in node.names:
                found.add(base + '.' + a.name if module_file(base + '.' + a.name) else base)
    return found


def closure(name):
    """The files of module name and of every module of the packages it imports, transitively, with the __init__.py
    of each package on the way (an import runs them)."""
    files, todo = set(), [name]
    while todo:
        name = todo.pop()
        parts = name.split('.')
        for i in range(1, len(parts) + 1):
            path = module_file('.'.join(parts[:i]))
            if path and path not in files:
                files.add(path)
                todo += sorted(imports(path))
    return files
