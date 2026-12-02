# SPDX-FileCopyrightText: 2026 Daisuke Nagao
#
# SPDX-License-Identifier: MIT

"""Check that a build compiles this repository's C sources with
TKERNEL_CHECK_CONST off and with warnings as errors.

Usage: check_const_off_build.py <build dir or compile_commands.json>

It reads compile_commands.json and checks every C source of the repository
except test/public_declarations/, whose checks define TKERNEL_CHECK_CONST
themselves. It runs every check and names each one that fails:

  scope   no source from kernel/ or none from test/suites/ was found
  define  a source is compiled with TKERNEL_CHECK_CONST defined
  werror  a source is compiled without -Werror

Exits with 0 and prints the number of sources checked when all checks pass.
"""

import json
import os
import re
import sys
from pathlib import Path

DEFINE = re.compile(r"-D\s*TKERNEL_CHECK_CONST\b")


def norm(path):
    return os.path.normcase(os.path.normpath(path))


def main():
    path = Path(sys.argv[1])
    if path.is_dir():
        path = path / "compile_commands.json"
    build_dir = norm(path.resolve().parent)
    with open(path, encoding="utf-8") as stream:
        entries = json.load(stream)

    root = norm(Path(__file__).resolve().parents[1]) + os.sep
    build_prefix = build_dir + os.sep
    checked = []
    failures = set()
    for entry in entries:
        file = norm(os.path.join(entry["directory"], entry["file"]))
        if not file.startswith(root) or not file.endswith(".c"):
            continue
        if build_dir != root.rstrip(os.sep) and file.startswith(build_prefix):
            continue
        rel = file[len(root):].replace(os.sep, "/")
        if any(part in ("_deps", "CMakeFiles") for part in rel.split("/")):
            continue
        if rel.startswith("test/public_declarations/"):
            continue
        args = entry.get("arguments") or entry["command"].split()
        checked.append(rel)
        if DEFINE.search(" ".join(args)):
            print(f"define: {rel}")
            failures.add("define")
        if "-Werror" not in args:
            print(f"werror: {rel}")
            failures.add("werror")

    for prefix in ("kernel/", "test/suites/"):
        if not any(rel.startswith(prefix) for rel in checked):
            print(f"scope: no source under {prefix}")
            failures.add("scope")

    if failures:
        print("FAILED: " + " ".join(sorted(failures)))
        return 1
    print(f"OK: {len(checked)} sources without TKERNEL_CHECK_CONST, with -Werror")
    return 0


if __name__ == "__main__":
    sys.exit(main())
