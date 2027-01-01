#!/usr/bin/env python3
"""Reproducible graph-only fusions for the PP-OCRv6 ncnn params.

This rewrites ONLY the ncnn ``.param`` text.  No weight bytes move, so the
canonical ``det.bin`` and ``rec_dyn.bin`` are reused unchanged.

Transformations
---------------

det
  * Fuse the 13 standalone fast-GELU layers (``GELU 0=1``, tanh
    approximation) into their single-use ``Convolution`` producers as
    ncnn fused-activation ``9=7``.  Type 7 is defined in the pinned
    holopengin/ncnn fork to be exactly the same tanh formula as
    ``GELU fast_gelu=1`` (``fused_activation.h``).
  * Drop the 8 SE-branch no-op ``Reshape 0=1 1=1 2=-1`` layers: each
    turns a 1x1xC tensor into the same 1x1xC shape before a BinaryOp mul
    broadcast, and the BinaryOp handles the unshaped 1-D channel vector
    identically.

rec (``rec_dyn.param``)
  * Eliminate ``squeeze_119`` by retargeting ``transpose_123`` to the
    unsqueezed input with Permute order 5 (``c h w``): Squeeze(axis=1)
    then Transpose(h,w) on the 3-D tensor equals Permute order 5 on the
    raw 3-D tensor with the size-1 axis still present.  Bit-identical on
    CPU for every tested dynamic width.
  * Drop the 5 SE-branch no-op ``Reshape 0=1 1=1 2=-1`` layers, same
    reason as det.

The rec fusion shifts every blob id after the removed layers by 6, so
``gemm_8``'s output blob moves from 191 to 185 (reported by the script and
checked by ``--check``); keep ``ppocr_ncnn_core.cpp``'s extract id in sync.

Blob renumbering: each deleted layer removes exactly one blob.  Deleted
output blobs alias their input blobs; remaining numeric blob ids are
renumbered densely in definition order, preserving named blobs (in0/out0).
Header ``layers blobs`` is rewritten.  The graph is validated before and
after (all uses defined, no use-count surprises for fused nodes).

Usage
-----
  python3 tools/fuse_ocr_models.py --model det \
      --param path/to/unfused_det.param --out path/to/det.param
  python3 tools/fuse_ocr_models.py --model rec \
      --param path/to/unfused_rec_dyn.param --out path/to/rec_dyn.param
  python3 tools/fuse_ocr_models.py --check assets/PP-OCRv6_small_ncnn
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

TOKEN_RE = re.compile(r"^(-?\d+)=(.*)$")

# Expected asset shape after transformation (guards against a changed model
# being silently rewritten differently).
EXPECTED = {
    "det": {"layers": 196, "blobs": 234, "gelu_fused": 13, "reshapes_removed": 8},
    "rec": {"layers": 160, "blobs": 187, "squeeze_removed": 1, "reshapes_removed": 5},
}


class Layer:
    def __init__(self, raw: str):
        parts = raw.split()
        if len(parts) < 4:
            raise ValueError(f"bad layer line: {raw!r}")
        self.typ = parts[0]
        self.name = parts[1]
        self.n_in = int(parts[2])
        self.n_out = int(parts[3])
        end = 4 + self.n_in + self.n_out
        if len(parts) < end:
            raise ValueError(f"bad blob count in {raw!r}")
        self.ins = parts[4:4 + self.n_in]
        self.outs = parts[4 + self.n_in:end]
        self.params: list[tuple[int, str]] = []
        for tok in parts[end:]:
            m = TOKEN_RE.match(tok)
            if not m:
                raise ValueError(f"bad param token {tok!r} in {raw!r}")
            self.params.append((int(m.group(1)), m.group(2)))

    def param(self, key: int, default: str | None = None) -> str | None:
        for k, v in self.params:
            if k == key:
                return v
        return default

    def set_param(self, key: int, value: str) -> None:
        for i, (k, _) in enumerate(self.params):
            if k == key:
                self.params[i] = (key, value)
                return
        self.params.append((key, value))

    def render(self) -> str:
        toks = [self.typ, self.name, str(self.n_in), str(self.n_out)]
        toks += self.ins + self.outs
        toks += [f"{k}={v}" for k, v in self.params]
        return " ".join(toks)


class Model:
    def __init__(self, text: str):
        lines = text.splitlines()
        if not lines or lines[0].strip() != "7767517":
            raise ValueError("not an ncnn param file")
        header = lines[1].split()
        if len(header) != 2:
            raise ValueError("bad ncnn header")
        self.nl, self.nb = int(header[0]), int(header[1])
        self.layers = [Layer(line) for line in lines[2:] if line.strip()]
        if len(self.layers) != self.nl:
            raise ValueError(f"header says {self.nl} layers, found {len(self.layers)}")

    def validate(self) -> None:
        uses: dict[str, list[int]] = {}
        defs: dict[str, int] = {}
        for i, layer in enumerate(self.layers):
            for blob in layer.ins:
                uses.setdefault(blob, []).append(i)
            for blob in layer.outs:
                if blob in defs:
                    raise ValueError(f"blob {blob} defined more than once")
                defs[blob] = i
        known = set(defs) | {"in0"}
        for blob in uses:
            if blob not in known:
                raise ValueError(f"blob {blob} used but never defined")
        # All declared blobs: defined outputs plus any graph-input names used.
        all_blobs = set(defs) | set(uses)
        if len(all_blobs) != self.nb:
            raise ValueError(f"header says {self.nb} blobs, graph has {len(all_blobs)}")

    def find(self, name: str) -> int:
        hits = [i for i, layer in enumerate(self.layers) if layer.name == name]
        if len(hits) != 1:
            raise ValueError(f"layer {name!r} found {len(hits)} times")
        return hits[0]

    def uses(self) -> dict[str, list[int]]:
        out: dict[str, list[int]] = {}
        for i, layer in enumerate(self.layers):
            for blob in layer.ins:
                out.setdefault(blob, []).append(i)
        return out

    def renumber(self, alias: dict[str, str] | None = None) -> None:
        alias = dict(alias or {})

        def resolve(blob: str) -> str:
            seen: set[str] = set()
            while blob in alias:
                if blob in seen:
                    raise ValueError(f"alias cycle on {blob}")
                seen.add(blob)
                blob = alias[blob]
            return blob

        for layer in self.layers:
            layer.ins = [resolve(b) for b in layer.ins]
            layer.outs = [resolve(b) for b in layer.outs]

        new_ids: dict[str, int] = {}
        named: set[str] = set()
        next_id = 1
        # Assign numeric blob ids densely in layer-output definition order.
        # Named graph I/O blobs (in0/out0) keep their names.
        for layer in self.layers:
            for blob in layer.outs:
                if blob in new_ids or blob in named:
                    continue
                try:
                    int(blob)
                except ValueError:
                    named.add(blob)
                else:
                    new_ids[blob] = next_id
                    next_id += 1

        def map_blob(blob: str) -> str:
            if blob in named:
                return blob
            try:
                int(blob)
            except ValueError:
                named.add(blob)
                return blob
            if blob not in new_ids:
                raise ValueError(f"unmapped blob {blob}")
            return str(new_ids[blob])

        for layer in self.layers:
            layer.ins = [map_blob(b) for b in layer.ins]
            layer.outs = [map_blob(b) for b in layer.outs]

        all_blobs: set[str] = set()
        for layer in self.layers:
            all_blobs.update(layer.ins)
            all_blobs.update(layer.outs)
        self.nl = len(self.layers)
        self.nb = len(all_blobs)

    def render(self) -> str:
        return (
            "7767517\n"
            f"{self.nl} {self.nb}\n"
            + "\n".join(layer.render() for layer in self.layers)
            + "\n"
        )


def _single_use(model: Model, blob: str, what: str) -> list[int]:
    users = model.uses().get(blob, [])
    if len(users) != 1:
        raise ValueError(f"refusing: {what} blob {blob} used {len(users)} times")
    return users


def fuse_conv_gelu(model: Model) -> int:
    """Fold every standalone fast-GELU (0=1) into its Convolution as 9=7."""
    fused = 0
    skip: set[int] = set()
    alias: dict[str, str] = {}
    uses = model.uses()
    for i, layer in enumerate(model.layers):
        if layer.typ != "GELU":
            continue
        if layer.n_in != 1 or layer.n_out != 1:
            raise ValueError(f"{layer.name} is not 1->1")
        if layer.param(0) != "1":
            raise ValueError(f"{layer.name}: expected fast GELU 0=1, got {layer.param(0)!r}")
        gin, gout = layer.ins[0], layer.outs[0]
        if len(uses.get(gin, [])) != 1 or len(uses.get(gout, [])) != 1:
            raise ValueError(f"{layer.name}: producer/consumer blob is not single-use")
        producers = [
            j for j, other in enumerate(model.layers)
            if j != i and gin in other.outs
        ]
        if len(producers) != 1:
            raise ValueError(f"{layer.name}: expected one producer for {gin}, got {producers}")
        producer = model.layers[producers[0]]
        if producer.typ != "Convolution":
            raise ValueError(f"{layer.name}: producer {producer.name} is {producer.typ}, not Convolution")
        if producer.param(9) is not None:
            raise ValueError(f"{layer.name}: producer {producer.name} already has activation 9={producer.param(9)}")
        producer.set_param(9, "7")
        alias[gout] = gin
        skip.add(i)
        fused += 1
    if skip:
        model.layers = [l for i, l in enumerate(model.layers) if i not in skip]
        model.renumber(alias)
    return fused


def eliminate_se_reshapes(model: Model, expected: int) -> int:
    """Drop SE-branch Reshape(1,1,-1) layers that directly precede a mul."""
    removed = 0
    skip: set[int] = set()
    alias: dict[str, str] = {}
    uses = model.uses()
    for i, layer in enumerate(model.layers):
        if layer.typ != "Reshape":
            continue
        if {k: v for k, v in layer.params} != {0: "1", 1: "1", 2: "-1"}:
            continue
        if layer.n_in != 1 or layer.n_out != 1:
            continue
        gin, gout = layer.ins[0], layer.outs[0]
        users = uses.get(gout, [])
        if len(users) != 1:
            continue
        consumer = model.layers[users[0]]
        if consumer.typ != "BinaryOp" or consumer.param(0) != "2":
            continue
        producers = [p for p in model.layers if gin in p.outs]
        if len(producers) != 1 or producers[0].typ not in ("Convolution", "HardSigmoid"):
            continue
        # Consumer sees the same channel vector either way (1-D or 1x1xC).
        alias[gout] = gin
        skip.add(i)
        removed += 1
    if removed != expected:
        raise ValueError(f"expected {expected} SE no-op Reshapes, matched {removed}")
    model.layers = [l for i, l in enumerate(model.layers) if i not in skip]
    model.renumber(alias)
    return removed


def eliminate_squeeze(model: Model, squeeze_name: str, permute_name: str) -> int:
    si = model.find(squeeze_name)
    pi = model.find(permute_name)
    squeeze = model.layers[si]
    permute = model.layers[pi]
    if squeeze.typ != "Squeeze" or permute.typ != "Permute":
        raise ValueError("squeeze/permute names do not point at Squeeze/Permute layers")
    if squeeze.n_in != 1 or squeeze.n_out != 1 or permute.n_in != 1 or permute.n_out != 1:
        raise ValueError("expected single-input squeeze chain")
    if permute.ins[0] != squeeze.outs[0]:
        raise ValueError(f"{permute_name} does not consume {squeeze_name}")
    if permute.param(0) not in ("0", "1"):
        raise ValueError(f"unexpected {permute_name} order {permute.param(0)!r}")
    gin, gout = squeeze.ins[0], squeeze.outs[0]
    uses = model.uses()
    if len(uses.get(gin, [])) != 1 or len(uses.get(gout, [])) != 1:
        raise ValueError("squeeze chain blobs must be single-use")
    permute.ins[0] = gin
    permute.set_param(0, "5")
    del model.layers[si]
    model.renumber({gout: gin})
    return 1


def apply_det(model: Model) -> dict[str, int]:
    model.validate()
    fused = fuse_conv_gelu(model)
    reshapes = eliminate_se_reshapes(model, EXPECTED["det"]["reshapes_removed"])
    model.validate()
    if fused != EXPECTED["det"]["gelu_fused"]:
        raise ValueError(f"expected {EXPECTED['det']['gelu_fused']} GELU fusions, made {fused}")
    if (model.nl, model.nb) != (EXPECTED["det"]["layers"], EXPECTED["det"]["blobs"]):
        raise ValueError(f"unexpected det shape {model.nl} {model.nb}")
    return {"gelu_fused": fused, "reshapes_removed": reshapes}


def apply_rec(model: Model) -> dict[str, int]:
    model.validate()
    squeeze = eliminate_squeeze(model, "squeeze_119", "transpose_123")
    reshapes = eliminate_se_reshapes(model, EXPECTED["rec"]["reshapes_removed"])
    model.validate()
    if (model.nl, model.nb) != (EXPECTED["rec"]["layers"], EXPECTED["rec"]["blobs"]):
        raise ValueError(f"unexpected rec shape {model.nl} {model.nb}")
    gemm = model.layers[model.find("gemm_8")]
    if len(gemm.outs) != 1:
        raise ValueError("gemm_8 must have one output")
    return {"squeeze_removed": squeeze, "reshapes_removed": reshapes, "gemm_8_out": int(gemm.outs[0])}


def check_assets(asset_dir: Path) -> None:
    det = Model((asset_dir / "det.param").read_text())
    det.validate()
    if (det.nl, det.nb) != (EXPECTED["det"]["layers"], EXPECTED["det"]["blobs"]):
        raise SystemExit(f"det.param has {det.nl} {det.nb}, expected 196 234")
    if any(l.typ == "GELU" for l in det.layers):
        raise SystemExit("det.param still has a GELU layer")
    fused = sum(1 for l in det.layers if l.typ == "Convolution" and l.param(9) == "7")
    if fused != EXPECTED["det"]["gelu_fused"]:
        raise SystemExit(f"det.param has {fused} Convolution 9=7 layers, expected 13")
    if sum(1 for l in det.layers if l.typ == "Reshape") != 0:
        raise SystemExit("det.param still has Reshape layers")

    rec = Model((asset_dir / "rec_dyn.param").read_text())
    rec.validate()
    if (rec.nl, rec.nb) != (EXPECTED["rec"]["layers"], EXPECTED["rec"]["blobs"]):
        raise SystemExit(f"rec_dyn.param has {rec.nl} {rec.nb}, expected 160 187")
    if any(l.typ == "Squeeze" for l in rec.layers):
        raise SystemExit("rec_dyn.param still has a Squeeze layer")
    gemm = rec.layers[rec.find("gemm_8")]
    if gemm.outs[0] != "185":
        raise SystemExit(f"rec_dyn.param gemm_8 output blob is {gemm.outs[0]}, expected 185")
    trans = rec.layers[rec.find("transpose_123")]
    if trans.param(0) != "5":
        raise SystemExit(f"rec_dyn.param transpose_123 order is {trans.param(0)}, expected 5")
    se_reshapes = sum(
        1 for l in rec.layers
        if l.typ == "Reshape" and {k: v for k, v in l.params} == {0: "1", 1: "1", 2: "-1"}
    )
    if se_reshapes != 0:
        raise SystemExit(f"rec_dyn.param still has {se_reshapes} SE no-op Reshape layers")
    print(
        "ok: det.param 196/234 + 13 Conv→GELU(9=7), 8 SE Reshapes removed; "
        "rec_dyn.param 160/187 + Squeeze folded into Permute(0=5), 5 SE Reshapes removed, "
        "gemm_8 output=185"
    )


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--model", choices=["det", "rec"])
    ap.add_argument("--param", help="unfused input .param")
    ap.add_argument("--out", help="output .param")
    ap.add_argument("--check", metavar="ASSET_DIR", help="verify fused assets in ASSET_DIR")
    args = ap.parse_args()

    if args.check:
        check_assets(Path(args.check))
        return 0
    if not (args.model and args.param and args.out):
        ap.error("provide --model with --param/--out, or --check ASSET_DIR")

    model = Model(Path(args.param).read_text())
    stats = apply_det(model) if args.model == "det" else apply_rec(model)
    Path(args.out).write_text(model.render())
    print(f"wrote {args.out}: {model.nl} layers / {model.nb} blobs; {stats}")
    if args.model == "rec":
        print(f"NOTE: rec gemm_8 output blob id is now {stats['gemm_8_out']} (was 191)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
