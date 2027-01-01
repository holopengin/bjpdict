# PP-OCRv6 graph fusions

The canonical `assets/PP-OCRv6_small_ncnn/{det.param,rec_dyn.param}` are
graph-only rewrites produced by [`tools/fuse_ocr_models.py`](../tools/fuse_ocr_models.py).
No weight bytes move, so `det.bin` and `rec_dyn.bin` are unchanged. The assets
are checked by:

```sh
python3 tools/fuse_ocr_models.py --check assets/PP-OCRv6_small_ncnn
python3 tools/verify_assets.py
python3 tools/gen_license_index.py --check
```

## Shipped fusions

| Graph | Change | Result |
|---|---|---|
| `det.param` | Fold 13 standalone fast-GELU (`GELU 0=1`, tanh approximation) layers into their single-use `Convolution` producer as fused activation `9=7` | 217 -> 196 layers, 255 -> 234 blobs |
| `det.param` | Drop 8 SE-branch no-op `Reshape 0=1 1=1 2=-1` layers before `BinaryOp` mul broadcasts | included in counts above |
| `rec_dyn.param` | Fold `Squeeze squeeze_119` into `Permute transpose_123` (`0=1` on squeezed 2-D -> `0=5` on raw 3-D, `c h w`) | 166 -> 160 layers, 193 -> 187 blobs |
| `rec_dyn.param` | Drop 5 SE-branch no-op `Reshape 0=1 1=1 2=-1` layers | included in counts above |

The rec rewrite moves `gemm_8`'s output blob from `191` to `185`; the shared
native core (`native/ppocr_ncnn/ppocr_ncnn_core.cpp`) extracts blob `185` (the
`softmax_30` layer stays in the param for graph output naming but lazy extract
never executes it).

Why these are exact:

- **Type 7 GELU** in the pinned holopengin/ncnn fork is defined in
  `fused_activation.h` as `0.5*x*(1+tanh(0.79788452*(x+0.044715*x^3)))`, the
  same expression as standalone `GELU 0=1` (`fast_gelu`). All 13 det GELUs are
  immediately after a single-use `Convolution`.
- **Squeeze + transpose**: deleting a size-1 axis and transposing `(h, w)` on
  the resulting 2-D tensor is the same element mapping as `Permute` order 5
  (`c h w`) on the 3-D tensor with the size-1 axis retained. The old
  `transpose_123` consumed only that squeezed blob.
- **SE Reshapes**: each `Reshape 0=1 1=1 2=-1` only turns a 1-D/C-length SE
  vector into `1x1xC`; ncnn's `BinaryOp` mul broadcasts the same channel vector
  from either layout (producer is a single-use `Convolution` or `HardSigmoid`,
  consumer is the mul branch).

## Correctness evidence

All comparisons were done on the pinned host ncnn archive (and full Blood
0.0.30 suite) with the same bins:

- **Raw detection probability map**: baseline vs fused `bj_ppocr_det_infer`
  outputs compared bit-for-bit at `896x896`, `960x960`, and `512x384` inputs:
  `bitdiff=0`, `maxdiff=0` on all three.
- **Raw recognition logits**: baseline `gemm_8` blob `191` vs fused blob `185`
  compared bit-for-bit over every input width `32, 40, ..., 512` (61 widths,
  plus `64/128/256/400/448/480/512`): `bitdiff=0`, `maxdiff=0` at every width.
- **Headless conformance**: `PPOCR_DUMP_LINES=1` output over
  `tests/conformance/images` + `tests/conformance/images/recognition`
  (333 `[LINE]` records plus 4 root image lines) is byte-identical to the
  pre-fusion binary; `blood test` passes **354/354** on 0.0.30; `blood check`,
  `verify_assets.py` and `gen_license_index.py --check` pass.
- **Android build path**: `tools/build_ocr_native.sh android` and the Blood
  arm64 cdylib link succeed against the pinned arm64 `libncnn.a`.

## Benchmarks

Measured on the same 6-core host with baseline and fused binaries/bins both
built on Blood 0.0.30, alternating orders and taking medians:

- **Headless** (`PPOCR_DUMP_LINES=1 --headless`): the shared host was under
  load 6-10, so wall timings were noise-dominated. 5-round corpus medians were
  baseline 4307 ms detection / 4118 ms recognition vs fused 4733 / 4661 ms;
  an 11-round single-image (`tategaki-fonts.png`) run went the other way at
  baseline 1088 / 487 ms vs fused 685 / 472 ms (min detection 279 vs 282 ms,
  min recognition 407 vs 399 ms).
- **Isolated model forward** (warm, alternating, host threads 6 det / 1 rec):
  det `896x896` 265-342 ms -> 259-345 ms (min 205-262 -> 210-255 ms); rec
  medians at widths 64/128/256/480: 8.1-8.7 / 15.4-15.6 / 30.5-31.1 /
  57.5 ms -> 8.6-8.7 / 15.7-16.2 / 30.9-31.6 / 56.4-57.5 ms.

There is no measurable latency regression and no expected desktop speedup:
detection is convolution/bandwidth-bound (the 13 GELUs are <1-2% of forward
time) and rec's 6 removed shape/Squeeze dispatches are tiny next to its
conv/Gemm work. The fusions land for graph-size/dispatch and code-path
simplification, not a desktop latency win.

## Remaining unfused ops and exact blockers

These are deliberately **not** half-ported in the param because the currently
pinned ncnn fork/prebuilt cannot execute them faithfully:

- **5 `Swish` (`silu_25..29`)** after `conv_77`, `conv_78`,
  `convdw_137`, `gemm_2`, `gemm_6`. The pinned fork's `fused_activation.h` only
  defines activation types 1..7 (`7` is the GELU tanh approximation; type `5`
  is Mish, not Swish). Fusing the three conv-following Swish layers needs a new
  fused activation type 8 (`v / (1 + expf(-v))`) with scalar and SIMD paths
  for all backends plus `create_activation_layer`, and the two Gemm-following
  Swish layers need `Gemm` activation support (ncnn `Gemm` has no
  `activation_type` params). Both require changing and rebuilding
  holopengin/ncnn for host **and** the LFS-pinned Android arm64 prebuilt; the
  fork pin is fixed by `tools/build_ncnn.sh` / `tools/verify_assets.py`.
- **5 SE `HardSigmoid -> mul` branches** (the Reshapes are already removed).
  ncnn has no fused HardSigmoid epilogue on `Convolution`/`InnerProduct` and no
  fused HardSigmoid/SE block. The historical Vulkan-driven
  `swap_se_innerproduct.py` rewrite was re-tested on CPU and is **not**
  bit-exact: the five `convrelu_*` SE convs carry `int8_scale_term=102`
  (requantize output to int8 with a `top_blob_int8_scales` 4-byte record);
  `InnerProduct` has no top-scale/requantize path, so dropping that record
  changes the output to float and introduces a second rounding step in the
  following conv. Measured raw-logit mismatches at widths 400/448/480
  (`maxdiff` ~1.06-1.15), while other widths happened to match. Faithful
  fusion needs ncnn to support `InnerProduct` int8 requantize/top-scale (or a
  new fused HardSigmoid-SE kernel), i.e. a fork change.
- **5 `LayerNorm`** blocks: ncnn has no fused LayerNorm+affine/Gemm kernel, and
  folding LayerNorm's affine gamma/beta into the following Gemm is not
  bit-exact and still leaves the normalization kernel. Needs ncnn operator
  fusion support.
- **2 `SDPA`** blocks: ncnn's `SDPA` expects the existing
  `Reshape/Permute/Slice/Reshape` QKV layout; removing those changes layout,
  not a no-op like the SE Reshapes. Fusing QKV projection/attention needs a
  new/changed ncnn attention kernel (fork change).
- **9 `Gemm`** layers: ncnn `Gemm` has no activation/epilogue fusion; the
  final `softmax_30` is already skipped by extracting `gemm_8` directly, and
  the remaining Gemms are the per-token projections/attention output layers.
