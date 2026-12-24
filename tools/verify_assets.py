#!/usr/bin/env python3
"""Verify canonical asset, model and conformance-corpus provenance for bjpdict.

Checks:
  * SHA-256 sums in assets/SHA256SUMS, tests/conformance/SHA256SUMS and
    tests/data/SHA256SUMS;
  * the per-file SHA-256/size table in assets/PP-OCRv6_small_ncnn/PROVENANCE.txt;
  * the File/Size/SHA-256 records in the components, pitch and variants
    PROVENANCE.txt files;
  * the single shared native core copies and the ncnn fork pin in
    tools/build_ncnn.sh;
  * no Git LFS pointer files in shipped canonical inputs.
"""

from __future__ import annotations

import hashlib
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
errors: list[str] = []


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def check_sums(path: Path) -> None:
    if not path.is_file():
        errors.append(f"missing {path.relative_to(ROOT)}")
        return
    for lineno, line in enumerate(path.read_text().splitlines(), 1):
        if not line.strip() or line.startswith("#"):
            continue
        parts = line.split(None, 1)
        if len(parts) != 2:
            errors.append(f"{path.relative_to(ROOT)}:{lineno}: malformed checksum line")
            continue
        want, rel = parts[0], parts[1].strip()
        target = ROOT / rel
        if not target.is_file():
            errors.append(f"{path.relative_to(ROOT)}:{lineno}: missing {rel}")
            continue
        got = sha256(target)
        if got != want:
            errors.append(f"{rel}: SHA-256 {got} != {want}")


for rel in ["assets/SHA256SUMS", "tests/conformance/SHA256SUMS", "tests/data/SHA256SUMS"]:
    check_sums(ROOT / rel)

# PP-OCRv6 provenance table: "<file> <size> B <sha256>"
ocr_dir = ROOT / "assets/PP-OCRv6_small_ncnn"
prov = (ocr_dir / "PROVENANCE.txt").read_text()
seen = 0
for m in re.finditer(r"^\s{2}(\S+)\s+(\d+) B\s+([0-9a-f]{64})$", prov, re.M):
    name, size, digest = m.group(1), int(m.group(2)), m.group(3)
    p = ocr_dir / name
    if not p.is_file():
        errors.append(f"PP-OCRv6 provenance names missing file {name}")
        continue
    if p.stat().st_size != size:
        errors.append(f"{p.relative_to(ROOT)}: size {p.stat().st_size} != provenance {size}")
    if sha256(p) != digest:
        errors.append(f"{p.relative_to(ROOT)}: SHA-256 differs from PROVENANCE.txt")
    seen += 1
if seen < 6:
    errors.append(f"PP-OCRv6_PROVENANCE: expected 6 files, parsed {seen}")

# Generic "File / Size / SHA-256" PROVENANCE records for one named asset.
simple = [
    ("assets/components/PROVENANCE.txt", ROOT / "assets/components/krad_components.txt"),
    ("assets/dictionaries/PROVENANCE.txt", ROOT / "assets/dictionaries/kanjium_pitch_accents.zip"),
    ("assets/variants/PROVENANCE.txt", ROOT / "assets/variants/kanji_variants.txt"),
]
for prov_rel, asset in simple:
    text = (ROOT / prov_rel).read_text()
    f = re.search(r"^File\s*:\s*(\S+)", text, re.M)
    s = re.search(r"^Size\s*:\s*([\d,]+)\s*bytes?", text, re.M)
    h = re.search(r"^SHA-256\s*:\s*([0-9a-f]{64})", text, re.M)
    if not (f and s and h):
        errors.append(f"{prov_rel}: missing File/Size/SHA-256 record")
        continue
    if f.group(1).strip() != asset.name:
        errors.append(f"{prov_rel}: File {f.group(1)} != {asset.name}")
    if int(s.group(1).replace(",", "")) != asset.stat().st_size:
        errors.append(f"{asset.relative_to(ROOT)}: size differs from {prov_rel}")
    if sha256(asset) != h.group(1):
        errors.append(f"{asset.relative_to(ROOT)}: SHA-256 differs from {prov_rel}")

# Single shared native core copies.
cores = {
    "ppocr_ncnn_core.h": ROOT / "native/ppocr_ncnn/ppocr_ncnn_core.h",
    "ppocr_ncnn_core.cpp": ROOT / "native/ppocr_ncnn/ppocr_ncnn_core.cpp",
    "kana_size_core.h": ROOT / "native/kana_size/kana_size_core.h",
    "kana_size_core.cpp": ROOT / "native/kana_size/kana_size_core.cpp",
}
for name, path in cores.items():
    if not path.is_file() or path.stat().st_size == 0:
        errors.append(f"missing native core {path.relative_to(ROOT)}")
    hits = [p for p in ROOT.rglob(name) if ".git" not in p.parts and ".blood" not in p.parts]
    if len(hits) != 1:
        errors.append(f"expected exactly one {name}, found {[str(p.relative_to(ROOT)) for p in hits]}")

# ncnn fork pin and prebuilt arm64 archive.
build = (ROOT / "tools/build_ncnn.sh").read_text()
m = re.search(r"^FORK_PIN=([0-9a-f]{40})\b", build, re.M)
if not m:
    errors.append("tools/build_ncnn.sh: missing FORK_PIN")
else:
    pin = m.group(1)
    if pin != "44d6b00574df0112f66df7569a7620b437a25f71":
        errors.append(f"tools/build_ncnn.sh: FORK_PIN {pin} is not the documented pin")
ncnn_lib = ROOT / "native/ncnn/lib/arm64-v8a/libncnn.a"
if not ncnn_lib.is_file():
    errors.append("missing native/ncnn/lib/arm64-v8a/libncnn.a")
else:
    head = ncnn_lib.open("rb").read(64)
    if head.startswith(b"version https://git-lfs.github.com/spec"):
        errors.append("native/ncnn/lib/arm64-v8a/libncnn.a is an unmaterialised Git LFS pointer")

# No Git LFS pointers anywhere in canonical inputs.
for base in ["assets", "tests/conformance", "tests/data", "native"]:
    for p in (ROOT / base).rglob("*"):
        if p.is_file():
            try:
                head = p.open("rb").read(42)
            except OSError:
                continue
            if head.startswith(b"version https://git-lfs.github.com/spec"):
                errors.append(f"unmaterialised Git LFS pointer: {p.relative_to(ROOT)}")

if errors:
    print("\n".join(errors), file=sys.stderr)
    raise SystemExit(1)
print("ok: asset provenance and checksums")
