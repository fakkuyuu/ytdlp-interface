"""Read the upstream tag and fork revision. Stamp only the disposable CI checkout."""
from pathlib import Path
import re
import sys

root = Path('ytdlp-interface')
major, minor, patch = re.search(r'ver_tag\s*\{"v(\d+)\.(\d+)\.(\d+)"\}', (root/'gui.hpp').read_text()).groups()
rev = re.search(r'constexpr unsigned revision = (\d+);', (root/'fork_update.hpp').read_text()).group(1)
assert 0 < int(rev) <= 65535
version = '.'.join((major, minor, patch))
tag = f'v{version}-r{rev}'
if '--stamp' in sys.argv:
    path = root/'ytdlp-interface.rc'
    text = path.read_bytes()
    nums = version.replace('.', ',').encode()
    for old, new, count in [
        (b'VERSION '+nums+b',0', b'VERSION '+nums+b','+rev.encode(), 2),
        (f'"{version}.0"'.encode(), f'"{version}.{rev} (fakkuyuu fork r{rev})"'.encode(), 2),
        (b'"ProductName", "ytdlp-interface"', b'"ProductName", "ytdlp-interface (fakkuyuu fork)"', 1),
    ]:
        if text.count(old) != count:
            sys.exit('Unexpected version resource layout for '+tag)
        text = text.replace(old, new)
    path.write_bytes(text)
print(tag)
