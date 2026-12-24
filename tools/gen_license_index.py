#!/usr/bin/env python3
"""Generate and verify the bundled licence index for bjpdict.

Reads every `licenses/*.tsv` input (components, blood, native, maven) using one
six-column schema:

    name | licence label | version | licence text files | notice file | provenance

Writes `assets/licenses/INDEX.txt`. With `--check`, verifies that the committed
index is up to date without writing it. Also copies the root `LICENSE` to
`assets/licenses/texts/agpl-3.0.txt` in write mode and checks that it is
byte-identical in check mode, so the shipped AGPL copy cannot drift from the
repository licence.
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
LICENSES = ROOT / "licenses"
ASSETS = ROOT / "assets"
INDEX = ASSETS / "licenses" / "INDEX.txt"
AGPL_TEXT = ASSETS / "licenses" / "texts" / "agpl-3.0.txt"
ROOT_LICENSE = ROOT / "LICENSE"

ORDER = [
    ("components", "licenses/components.tsv", "the app and its bundled components"),
    ("blood", "licenses/blood.tsv", "Blood compiler/runtime attribution"),
    ("native", "licenses/native.tsv", "native C/C++ libraries and runtimes"),
    ("maven", "licenses/maven.tsv", "Android Gradle/Maven runtime dependencies"),
]


def read_rows(path: Path) -> list[tuple[str, ...]]:
    rows: list[tuple[str, ...]] = []
    if not path.exists():
        return rows
    for lineno, raw in enumerate(path.read_text().splitlines(), 1):
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        cols = raw.split("\t")
        if len(cols) != 6:
            raise SystemExit(
                f"{path.relative_to(ROOT)}:{lineno}: expected 6 tab-separated columns, got {len(cols)}"
            )
        if any(not c.strip() for c in cols):
            raise SystemExit(f"{path.relative_to(ROOT)}:{lineno}: empty column")
        rows.append(tuple(c.strip() for c in cols))
    return rows


def asset_path(rel: str) -> Path:
    return ASSETS / rel


def validate_row(source: Path, row: tuple[str, ...]) -> list[str]:
    errors: list[str] = []
    name, label, version, texts, notice, provenance = row
    if texts != "-":
        for rel in texts.split(","):
            p = asset_path(rel.strip())
            if not p.is_file():
                errors.append(f"{source.relative_to(ROOT)}: {name!r}: missing licence text assets/{rel}")
            elif p.stat().st_size == 0:
                errors.append(f"{source.relative_to(ROOT)}: {name!r}: empty licence text assets/{rel}")
    if notice != "-":
        p = asset_path(notice)
        if not p.is_file():
            errors.append(f"{source.relative_to(ROOT)}: {name!r}: missing notice assets/{notice}")
        elif p.stat().st_size == 0:
            errors.append(f"{source.relative_to(ROOT)}: {name!r}: empty notice assets/{notice}")
    if not label or not provenance:
        errors.append(f"{source.relative_to(ROOT)}: {name!r}: missing licence label or provenance")
    return errors


def render() -> str:
    errors: list[str] = []
    for _, rel, _ in ORDER:
        src = ROOT / rel
        for row in read_rows(src):
            errors.extend(validate_row(src, row))
    if errors:
        raise SystemExit("\n".join(errors))

    lines = [
        "# bjpdict bundled-licence index — GENERATED, do not edit by hand.",
        "#",
        "# Everything the app bundles that carries a licence: the app itself, Blood,",
        "# native libraries and runtimes, bundled models/data/fonts and Gradle deps.",
        "#",
        "# Regenerate with:  python3 tools/gen_license_index.py",
        "# Verify with:      python3 tools/gen_license_index.py --check",
        "# Docs:             docs/licenses.md",
        "#",
        "# TAB-separated columns:",
        "#   name | licence label | version | licence text file(s) | notice file | provenance",
        "# Paths are relative to assets/. '#' starts a comment; blank lines are ignored.",
    ]
    for key, rel, title in ORDER:
        rows = read_rows(ROOT / rel)
        if not rows:
            continue
        lines.append("")
        lines.append(f"# ---- {title} ({rel}: {len(rows)} rows) " + "-" * max(4, 70 - len(title) - len(rel)))
        for row in rows:
            lines.append("\t".join(row))
    return "\n".join(lines) + "\n"


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--check", action="store_true", help="verify outputs without writing")
    args = ap.parse_args()

    if not ROOT_LICENSE.is_file():
        raise SystemExit("missing root LICENSE")
    root_bytes = ROOT_LICENSE.read_bytes()

    if args.check:
        if not AGPL_TEXT.exists() or AGPL_TEXT.read_bytes() != root_bytes:
            print("licence: assets/licenses/texts/agpl-3.0.txt differs from root LICENSE", file=sys.stderr)
            return 1
        want = render()
        if not INDEX.exists():
            print("licence: assets/licenses/INDEX.txt is missing", file=sys.stderr)
            return 1
        if INDEX.read_text() != want:
            print("licence: assets/licenses/INDEX.txt is stale; run python3 tools/gen_license_index.py", file=sys.stderr)
            return 1
        print("ok: licence index")
        return 0

    content = render()
    AGPL_TEXT.write_bytes(root_bytes)
    INDEX.parent.mkdir(parents=True, exist_ok=True)
    INDEX.write_text(content)
    print(f"wrote {INDEX.relative_to(ROOT)} ({len(content.splitlines())} lines)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
