# Tracked Blood patches

Policy (see `docs/adr/0001-decisions.md`):

- **No upstream PRs or issue filings without the maintainer's approval.**
- Serious Blood compiler/language bugs are documented as a minimal reproducer
  and reported to the maintainer first.
- Every local patch to the pinned Blood toolchain (`v0.0.22`, commit
  `0d07ddcf89721ce27cff19f8a346029fc0f28937`) lives in this directory, one
  subdirectory per patch.

Each patch directory must contain:

```text
patches/blood/<name>/
  README.md        base tag/commit, problem, rationale, status (local patch),
                   issue-ready upstream notes, test proof
  <name>.patch     exact `git diff`/`git format-patch` against the base commit
  apply.sh         optional deterministic apply script targeting a Blood checkout
  tests/           minimal reproducer and/or verification notes
```

Do not commit a modified Blood tree into bjpdict. Keep the patch text and
reproducer here, apply it to the local `/tmp/opencode/blood` checkout (or a
fresh clone at the pinned tag) for builds, and record the apply verification in
the patch README.
