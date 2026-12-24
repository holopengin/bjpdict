# Licences and attribution

bjpdict's own code is licensed under **AGPL-3.0-only** (see the repository
`LICENSE`). Everything the app bundles that carries a licence is listed in
`assets/licenses/INDEX.txt` with full texts under `assets/licenses/texts/` and
notices under `assets/licenses/notices/`.

## Layout

```text
licenses/
  components.tsv      hand-maintained app/assets/models/fonts/data rows
  blood.tsv           Blood compiler/runtime attribution
  native.tsv          native C/C++ libraries and runtimes (ncnn, OpenMP, codecs)
  maven.tsv           Android Gradle/Maven runtime dependencies (populated with the shell)
tools/gen_license_index.py
assets/licenses/
  INDEX.txt           generated six-column index
  texts/              canonical licence texts
  notices/            attribution/provenance notes
```

`INDEX.txt` is TAB-separated with six columns:

```text
name | licence label | version | licence text file(s) | notice file | provenance
```

Paths are relative to `assets/`. `-` means absent. The generator:

1. validates every row and referenced file (missing/empty files fail);
2. copies the root `LICENSE` to `assets/licenses/texts/agpl-3.0.txt` in write
   mode and checks byte-identity in `--check` mode;
3. writes `INDEX.txt` deterministically from the TSV inputs in section order
   (`components`, `blood`, `native`, `maven`).

## Commands

```sh
python3 tools/gen_license_index.py          # regenerate
python3 tools/gen_license_index.py --check  # CI gate
python3 tools/verify_assets.py              # asset/model/corpus hash gates
```

The shared licence viewer screen consumes `assets/licenses/INDEX.txt` offline
on both Android and desktop.

## Adding a dependency or shipped component

- Add a row to the appropriate `licenses/*.tsv` (or a notice/text pair first)
  with licence label, version, text path(s), notice path and provenance.
- Add the licence text/notice under `assets/licenses/` if it is not already
  present.
- Run `python3 tools/gen_license_index.py` and commit the regenerated
  `INDEX.txt`.
- `--check` must pass in CI.

Do not re-add Rust/Rune crate rows or legacy mirror tooling; those components
are not part of bjpdict.
