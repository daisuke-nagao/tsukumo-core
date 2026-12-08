# SPDX-FileCopyrightText: 2026 Daisuke Nagao
#
# SPDX-License-Identifier: MIT

"""Write and check the SPDX document of this repository.

Usage:
  spdx_document.py write <reuse output> <CMakeLists.txt> <out file>
  spdx_document.py check <document> <CMakeLists.txt>

write  reads the SPDX 2.1 document that `reuse spdx` wrote, changes its version
       to SPDX-2.3 and appends two packages: tsukumo-core and Unity. Unity's
       version and download location come from its FetchContent_Declare in
       CMakeLists.txt, and its license from REVIEWED_UNITY_LICENSES. It fails
       when the first line of the input is not `SPDXVersion: SPDX-2.1`, so that
       a reuse upgrade does not go unnoticed, and when GIT_TAG has no reviewed
       license.

check  runs every check and names each one that fails:

  version    SPDXVersion is not SPDX-2.3
  unity      the document does not hold exactly one Unity package, its
             PackageVersion differs from GIT_TAG in CMakeLists.txt, GIT_TAG has
             no reviewed license, or PackageLicenseDeclared is not that license
  depends    no DEPENDS_ON relationship from tsukumo-core to Unity
  files      no File, or a File without a license or a copyright text

Exits with 0 and prints the number of files and Unity's version when all
checks pass. The syntax of the document is the job of `pyspdxtools -i`.
"""

import re
import sys
from pathlib import Path

PROJECT_ID = "SPDXRef-Package-tsukumo-core"
UNITY_ID = "SPDXRef-Package-Unity"

# The license of each Unity release whose terms someone has read. A GIT_TAG
# that is not here makes both `write` and `check` fail, so that a Unity upgrade
# waits for that review. A single license constant would let the job pass for
# a release under other terms, because `write` and `check` read the same
# CMakeLists.txt in CI.
REVIEWED_UNITY_LICENSES = {"v2.6.1": "MIT"}

UNITY_COMMENT = (
    "Fetched by CMake for the PC tests only. It is not part of the kernel "
    "and is not distributed."
)

DECLARE = re.compile(r"FetchContent_Declare\(\s*Unity\b(.*?)\)", re.DOTALL)
TAG_LINE = re.compile(r"^([A-Za-z]+):[ \t]*(.*)$")
EMPTY = {"", "NONE", "NOASSERTION"}


def unity_declaration(cmakelists):
    """Return (GIT_REPOSITORY, GIT_TAG) of the Unity FetchContent_Declare."""
    text = Path(cmakelists).read_text(encoding="utf-8")
    declarations = DECLARE.findall(text)
    if len(declarations) != 1:
        sys.exit(
            f"{cmakelists}: found {len(declarations)} FetchContent_Declare(Unity ...), expected 1"
        )
    values = []
    for key in ("GIT_REPOSITORY", "GIT_TAG"):
        found = re.findall(rf"\b{key}\s+(\S+)", declarations[0])
        if len(found) != 1:
            sys.exit(f"{cmakelists}: found {len(found)} {key} in the Unity declaration, expected 1")
        values.append(found[0])
    return tuple(values)


def write(reuse_output, cmakelists, out_file):
    lines = Path(reuse_output).read_text(encoding="utf-8").splitlines()
    if not lines or lines[0] != "SPDXVersion: SPDX-2.1":
        first = lines[0] if lines else "<empty>"
        sys.exit(f"{reuse_output}: first line is {first!r}, expected 'SPDXVersion: SPDX-2.1'")
    repository, tag = unity_declaration(cmakelists)
    if tag not in REVIEWED_UNITY_LICENSES:
        sys.exit(f"unity: no reviewed license for GIT_TAG {tag}; read that release's license and add it")
    lines[0] = "SPDXVersion: SPDX-2.3"
    lines += [
        "",
        "## Packages",
        "",
        "PackageName: tsukumo-core",
        f"SPDXID: {PROJECT_ID}",
        "PackageDownloadLocation: NOASSERTION",
        "FilesAnalyzed: false",
        "PackageLicenseConcluded: NOASSERTION",
        "PackageLicenseDeclared: MIT",
        "PackageCopyrightText: NOASSERTION",
        "",
        "PackageName: Unity",
        f"SPDXID: {UNITY_ID}",
        f"PackageVersion: {tag}",
        f"PackageDownloadLocation: git+{repository}@{tag}",
        "FilesAnalyzed: false",
        "PackageLicenseConcluded: NOASSERTION",
        f"PackageLicenseDeclared: {REVIEWED_UNITY_LICENSES[tag]}",
        "PackageCopyrightText: NOASSERTION",
        f"PackageComment: <text>{UNITY_COMMENT}</text>",
        "",
        f"Relationship: SPDXRef-DOCUMENT DESCRIBES {PROJECT_ID}",
        f"Relationship: {PROJECT_ID} DEPENDS_ON {UNITY_ID}",
        "",
    ]
    Path(out_file).write_text("\n".join(lines), encoding="utf-8")


def parse(path):
    """Return (document fields, packages, files, relationships).

    A package or file is a dict of tag to value; a tag that repeats keeps its
    first value, which is enough for the tags checked here.
    """
    document = {}
    packages = []
    files = []
    relationships = []
    current = document
    in_text = False
    last = None
    for line in Path(path).read_text(encoding="utf-8").splitlines():
        if in_text:
            current[last] += "\n" + line
            in_text = "</text>" not in line
            continue
        match = TAG_LINE.match(line)
        if not match or line.startswith("#"):
            continue
        tag, value = match.groups()
        if tag == "PackageName":
            current = {}
            packages.append(current)
        elif tag == "FileName":
            current = {}
            files.append(current)
        elif tag == "Relationship":
            relationships.append(value.split())
            continue
        current.setdefault(tag, value)
        last = tag
        in_text = value.startswith("<text>") and "</text>" not in value
    return document, packages, files, relationships


def check(path, cmakelists):
    _, tag = unity_declaration(cmakelists)
    document, packages, files, relationships = parse(path)
    failures = []

    version = document.get("SPDXVersion")
    if version != "SPDX-2.3":
        failures.append(f"version: SPDXVersion is {version}, expected SPDX-2.3")

    unity = [p for p in packages if p.get("PackageName") == "Unity"]
    if len(unity) != 1:
        failures.append(f"unity: found {len(unity)} Unity packages, expected 1")
    else:
        found = unity[0].get("PackageVersion")
        if found != tag:
            failures.append(f"unity: PackageVersion is {found}, CMakeLists.txt has GIT_TAG {tag}")
        license_ = unity[0].get("PackageLicenseDeclared")
        expected = REVIEWED_UNITY_LICENSES.get(tag)
        if expected is None:
            failures.append(f"unity: no reviewed license for GIT_TAG {tag}")
        elif license_ != expected:
            failures.append(f"unity: PackageLicenseDeclared is {license_}, expected {expected}")

    if [PROJECT_ID, "DEPENDS_ON", UNITY_ID] not in relationships:
        failures.append(f"depends: no {PROJECT_ID} DEPENDS_ON {UNITY_ID}")

    if not files:
        failures.append("files: the document has no File")
    for file in files:
        name = file["FileName"]
        if file.get("LicenseInfoInFile", "") in EMPTY:
            failures.append(f"files: {name} has no LicenseInfoInFile")
        copyright_ = re.sub(r"</?text>", "", file.get("FileCopyrightText", "")).strip()
        if copyright_ in EMPTY:
            failures.append(f"files: {name} has no FileCopyrightText")

    for failure in failures:
        print(failure)
    if failures:
        sys.exit(1)
    print(f"{len(files)} files checked, Unity {tag}")


def main():
    args = sys.argv[1:]
    if len(args) == 4 and args[0] == "write":
        write(*args[1:])
    elif len(args) == 3 and args[0] == "check":
        check(*args[1:])
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main()
