# AGENTS.md


## Working rules

- This is a Blood workspace (`workspace.blood`), pinned to Blood `0.0.30`.
  Run `blood check` and `blood test` after edits. `blood test` must pass;
  CI runs on Linux with a standard Clang/header installation.
- For the check, build, verify and artifact-delivery loop, read
  [`docs/runbook.md`](docs/runbook.md) before building or handing off builds.
- Read `README.md`, `docs/blood-port/00-porting-plan.md` and
  `docs/adr/0001-decisions.md` before changing structure.
- When adding Android JNI hooks, keep `apps/android/package.blood`
  `ffi.symbols` in sync with `@export("blood_android_...")` and
  `bj_android_*`; `blood check` does not prove the cdylib links.
- Keep the shared layer platform-free: `packages/core`, `packages/data`,
  `packages/ocr`, `packages/ui` and `packages/app` must not import Android or
  desktop host code. Host seams belong in `apps/android` and `apps/desktop`.
- Do not introduce Rust/Rune code, Cargo files or Rune vendoring into this repo.
  The legacy repos remain reference baselines only.
- Canonical assets, native cores and the conformance corpus live here once.
  Never re-add the old cross-repo mirror/sync scripts.
- Project code is `AGPL-3.0-only`. Third-party assets/libraries retain their own
  licences; update `licenses/*.tsv`, notices/texts and regenerate the index when
  adding or removing shipped components:
  `python3 tools/gen_license_index.py` and `--check`.
- Verify asset changes with `python3 tools/verify_assets.py`.

## Blood patches

- **Do not open upstream PRs or file Blood issues on your own.**
- Serious Blood language/compiler bugs: stop, document the minimal reproducer,
  and report to the maintainer; the maintainer decides whether to file upstream.
- Any local patch to Blood (including a possible `android-x86_64` target) must
  be cleanly tracked under `patches/blood/` with:
  1. the base Blood tag/commit (`v0.0.30` / `c28f09053cb2`),
  2. the exact patch/diff,
  3. why it is needed and what it blocks,
  4. tests/proof that it works,
  5. issue-ready notes for later upstream filing — never filed automatically.

## Local build notes

- Android SDK/NDK on the maintainer's machine: set `ANDROID_HOME=$HOME/android-sdk`
  and `ANDROID_NDK_HOME=$HOME/android-sdk/ndk/28.2.13676358`. The emulator path
  is an x86_64 API 35 AVD (prove Blood's android-arm64 output through Android
  NativeBridge); physical Android phone and Bazzite/KDE desktop provide real
  device/desktop validation.
- On Nix hosts, use the `BLOOD_CC` prefix wrapper described in
  `docs/dev-setup.md` so Blood's external-C header confinement sees the Nix
  glibc/linux/clang header roots.
- DB compatibility with the legacy Rust schema is not required; the new schema
  is fresh. User-facing import/export flows remain in parity scope.
