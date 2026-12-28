"""Write the Windows distribution notices using the sources extracted for this build."""
from hashlib import sha256
from pathlib import Path
import re
import sys


def read(path):
    return Path(path).read_text(encoding="utf-8").rstrip()


def notices(tag, commit, date):
    # Stop for review if the bundled components or their license terms change.
    bundle = Path("ytdlp-interface dependencies.7z")
    if sha256(bundle.read_bytes()).hexdigest() != "6d50d1f74978cfab8e40439487d67ef21a4b43e31cfb00ee95d23aedfc791bae":
        sys.exit("Review third-party notices for the new dependency bundle")
    json_header = read("ytdlp-interface/json.hpp")
    if "version 3.12.0" not in json_header or set(re.findall(r"SPDX-License-Identifier: (.+)", json_header)) != {"MIT"}:
        sys.exit("Review the JSON for Modern C++ license")
    credits = sorted(set(re.findall(r"// SPDX-FileCopyrightText: (.+)", json_header)))
    mit = read("LICENSE")
    if not mit.startswith("MIT License\n\nCopyright (c) 2021 ErrorFlynn\n"):
        sys.exit("Review the upstream license")
    json_mit = mit.replace("Copyright (c) 2021 ErrorFlynn", "Copyright (c) 2013-2025 Niels Lohmann")
    jpeg = "libjpeg-turbo-3.1.2"
    ijg = read(f"{jpeg}/README.ijg").split("\nLEGAL ISSUES\n")[1].split("\nREFERENCES\n")[0]
    bsd = read(f"{jpeg}/LICENSE.md").split("\nThe Modified (3-clause) BSD License\n")[1].split("\nWhy Two Licenses?")[0]
    png = read("libpng/packages/libpng.static.1.6.37/build/native/png/png.h")
    zlib = read("libpng/packages/zlib.static.1.2.5/build/native/include/zlib.h")

    yield f"""ytdlp-interface {tag} | Windows x64 | unofficial fakkuyuu fork
Modified by fakkuyuu, source revision dated {date}
Based on https://github.com/ErrorFlynn/ytdlp-interface

The combined executable includes statically linked bit7z and is distributed
under the GNU General Public License, version 2 or (at your option) any
later version (GPL-2.0-or-later), without warranty. The full GPL v2 follows
the component notices. Individual components retain their own licenses.

Corresponding source code for this exact build, including build scripts
https://github.com/fakkuyuu/ytdlp-interface/archive/{commit}.zip

See .github/workflows/windows-build.yml and .github/scripts/version.py.
Extract "ytdlp-interface dependencies.7z" in the source root for the
bundled library sources. The modified fork includes changes to the queue,
live recording, local encoding and the updater."""
    yield "ytdlp-interface (upstream)\n\n" + mit
    yield "JSON for Modern C++ 3.12.0\n\n" + "\n".join("Copyright " + c for c in credits) + "\n\n" + json_mit
    yield "Nana C++ Library (modified)\nCopyright (C) 2003-2024 Jinhao and contributors\n\n" + read("nana/LICENSE")
    yield ("libjpeg-turbo 3.1.2\n"
           "This software is based in part on the work of the Independent JPEG Group.\n\n"
           "LEGAL ISSUES\n" + ijg.strip() + "\n\nThe Modified (3-clause) BSD License\n" + bsd.strip().replace("<br>", ""))
    yield "libpng 1.6.37\n\n" + png[:png.index("*/", png.index("END OF COPYRIGHT NOTICE")) + 2]
    yield "zlib 1.2.5\n\n" + zlib[:zlib.index("*/") + 2]
    yield """bit7z 3.1.3
Copyright (c) 2014-2019 Riccardo Ostani - All Rights Reserved.
Copyright (c) 2014-2021 Riccardo Ostani (bit7z README)
LZMA SDK is written and placed in the public domain by Igor Pavlov.

bit7z and the combined executable (GPL-2.0-or-later)

""" + read("bit7z/LICENSE")


if __name__ == "__main__":
    tag, commit, date = sys.argv[1:]
    text = ("\n\n" + "-" * 72 + "\n\n").join(notices(tag, commit, date))
    Path("dist/ytdlp-interface-LICENSES.txt").write_bytes((text + "\n").encode("utf-8"))
