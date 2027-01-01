# Third-party notices and licences (bjpdict)

**bjpdict** is licensed under **AGPL-3.0-only**; see [LICENSE](LICENSE). The
bundled licence index under [`assets/licenses/`](assets/licenses/) contains the
full licence texts (`texts/`), per-component notices (`notices/`) and the
generated index (`INDEX.txt`). It is built from the hand-maintained inputs in
`licenses/` by `python3 tools/gen_license_index.py` and checked in CI.

The licence index schema is six tab-separated columns:

```text
name | licence label | version | licence text file(s) | notice file | provenance
```

## Shipped components

| Component | Licence | Notice / text |
|---|---|---|
| bjpdict application code (Blood workspace + host shells) | AGPL-3.0-only | [LICENSE](LICENSE); `assets/licenses/texts/agpl-3.0.txt` |
| Blood compiler, standard library and packages (`v0.0.29` / `e81cbcb1b714`) | MIT + incorporated third-party works | `assets/licenses/texts/mit.txt`; `assets/licenses/notices/blood.txt` and `blood-third-party.md` (from Blood's `THIRD-PARTY-NOTICES.md`) |
| BloodSpark pure-Blood tensor library (`v0.2.0` / `1893ace`) | MIT | `assets/licenses/texts/mit-bloodspark.txt`, `notices/bloodspark.txt` |
| ncnn (`holopengin/ncnn@44d6b00574df0112f66df7569a7620b437a25f71`) | BSD-3-Clause | `assets/licenses/texts/bsd-3-clause-ncnn.txt`, `notices/ncnn.txt` |
| LLVM OpenMP runtime (`libomp.so` from NDK 28.2.13676358) | Apache-2.0 WITH LLVM-exception | `assets/licenses/texts/apache-2.0-with-llvm-exception.txt`, `notices/llvm-openmp.txt` |
| Canonical fonts `assets/fonts/NotoSansJP-Regular.ttf`, `NotoSerifJP-Regular.ttf` | OFL-1.1 | `assets/licenses/texts/ofl-1.1.txt`, `notices/noto-*.txt` |
| PP-OCRv6 small detection/recognition models + vocab/remap | Apache-2.0 | `assets/licenses/texts/apache-2.0.txt`, `notices/paddleocr-pp-ocrv6.txt` |
| Kana-size model `assets/kana_size/nb_all.*` | CC BY-SA 4.0 (weights); code is app AGPL-3.0-only | `assets/licenses/texts/cc-by-sa-4.0.txt`, `notices/kana-size-model.txt` |
| Kanjium pitch accents (`assets/dictionaries/kanjium_pitch_accents.zip`) | CC BY-SA 4.0 | `assets/licenses/notices/kanjium-pitch-accents.txt` |
| KRADFILE kanji components / JMdict kana variants | CC BY-SA 4.0 (EDRDG) | `assets/licenses/notices/edrdg-kradfile-jmdict.txt` |
| Unihan kanji variants | Unicode License V3 | `assets/licenses/notices/unihan-variants.txt` |
| Character n-gram language model (`assets/lm/char_lm.bin`) | Public domain (Aozora Bunko) | `assets/licenses/notices/aozora-char-lm.txt` |
| Yomichan/Yomitan deinflection rules | GPL-3.0-only | `assets/licenses/notices/yomichan-deinflect.txt` |
| Dictionary catalog metadata | AGPL-3.0-only | `assets/licenses/notices/dictionary-catalog.txt` |

The 243-file legacy licence tree's Rust/Rune entries (`texts/rust`,
`notices/rune.txt`, `notices/nav-graph-core.txt`, `notices/jna.txt`) were removed
with the Rust rewrite. Maven/Gradle dependencies for the Android shell will be
added to `licenses/maven.tsv` and regenerated when that shell lands.

## Catalog downloads (not bundled)

Jitendex and KANJIDIC are not bundled in the repository, app or desktop package.
They are optional downloads from the pinned catalog
`assets/catalog/dictionaries.json`; their provenance notices are kept in
`assets/licenses/notices/jitendex.txt` and `kanjidic.txt`.
The Kanjium pitch dictionary is bundled and installed as a built-in once.
