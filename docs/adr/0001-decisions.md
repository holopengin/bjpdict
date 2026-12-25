# ADR 0001 — bjpdict porting decisions

Status: accepted (2026-12-24)

## Context

The Blood porting dossier (`docs/blood-port/`) planned a unified Blood rewrite
of InstantJPDict (Android + desktop), replacing all Rust/Rune code. Before
Stage 0 the maintainer resolved the open plan decisions.

## Decisions

1. **Repository.** Create a new public repository, `bjpdict`, as the unified
   Blood workspace. The old `InstantJPDict` and `InstantJPDictPC` repositories
   stay untouched as legacy baselines until parity/cutover. No legacy history
   import is assumed; the old repos remain the source for reference and
   porting inventories.
2. **Targets.** Linux (KDE desktop) and Android only. macOS and Windows are out
   of the first port's scope.
3. **Android proving strategy.** Use the x86_64 API 35 AVD as the emulator
   target and prove Blood's `android-arm64` cdylib through Android's
   NativeBridge (`libndk_translation`/native bridge). Physical Android phone
   and the Bazzite/KDE desktop provide real-device tests. If NativeBridge
   cannot run the output acceptably, stop and re-evaluate (the maintainer can
   prepare an old phone with LineageOS) before building further on that path.
4. **Testing.** Blood's headless rendering (`ui.FakeShell`/headless `Window`/
   screenshot/`read_pixels`/pipeline tests) drives most UI/golden tests;
   instrumented/manual checks cover Android host surfaces, accessibility,
   camera, share and KDE capture/windowing.
5. **Licence.** Use `AGPL-3.0-only` for bjpdict's own code where we control the
   licensing. Third-party assets/libraries keep their own licences and notices;
   legacy repos are not relicensed as part of this port.
6. **Database.** Fresh schema; no backward compatibility with the old Rust
   database is required. User-facing import/export and dictionary/catalog
   behaviour remain in parity scope.
7. **Blood version/pinning.** Pin release tag `v0.0.23`
   (`f3fc22cb0beab5bef698feaf274a7d472deb61af`, CLI `0.0.23 #304e45c1`) in
   `workspace.blood` and `package.lock`. Track release tags rather than dev
   commits unless a change is explicitly approved.
8. **Upstream Blood policy.** Do not open upstream PRs or file issues on our
   own. Serious Blood language/compiler bugs are reported to the maintainer,
   who decides whether to file upstream. Any local Blood patch must be tracked
   under `patches/blood/` with its base commit, exact diff, rationale, tests and
   issue-ready notes, and must never be filed upstream automatically.

## Consequences

- `docs/blood-port/` is the research/planning snapshot; where it lists open
  maintainer decisions, this ADR supersedes it.
- The repository is structured for Android + Linux as thin host shells around
  shared Blood packages.
- Any `android-x86_64` Blood target support, if needed for the AVD after the
  NativeBridge spike, is a tracked local patch first, not an upstream PR.
- Licence generation starts from one canonical in-repo asset tree and index
  inputs; old cross-repo mirror scripts are retired.
