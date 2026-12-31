# Host setup and certification

Use a certified Linux/amd64 GNU build to record replay results or change output
locks. CI uses Ubuntu 24.04 with GCC 13. For a different default compiler,
export `HOST_CC=gcc-13` before building. For installation and dependencies,
see [Contributing](../CONTRIBUTING.md).

## Local inputs

From the checkout root, with Git LFS and uv on PATH, run

```sh
git lfs pull --include="replays/validation/**" --exclude=""
make bootstrap ISO=/path/to/SSBM.iso
```

Bootstrap creates the Python environment, extracts GALE01 revision 2 and
builds the native runner and Python library. An unsmudged LFS pointer can
appear as an unsupported Slpz version. Check the recording before rebuilding.

- The Makefile defaults to `.venv/bin/python` and `data/raw`. Set `PY` or
  `MSL_DATA_DIR` to share an interpreter or data directory between worktrees.
  The latter names the parent of `raw`. The manifest is `data/raw/manifest.json`.
  After extractor changes, rerun `make extract ISO=/path/to/SSBM.iso`.
- [Reference checkouts](../refs/README.md) supply the original code, assembly
  and Dolphin probes for gameplay investigations.
- Node and Emscripten are needed for [viewer builds](../tools/viewer/README.md).

## Certify a new host

1. Run `make source-check` and `make ppc-layout-check`.
2. Run `make validation-supported-domain` with default filters. Every admitted
   recording must pass strict comparison and the full native output lock.
   Use the committed suite and locks for counts and identities.
3. Run a focused PPC suite, for example
   `make validation-suite VALIDATION_BACKEND=ppc VALIDATION_SUITE=replays/suites/gamewatch.json`.
   The complete output locks are for native builds.
4. Run `make test` to check the native, Python and replay interfaces.

The [validation targets](VALIDATION.md) enable recording-specific arithmetic.
If running the validator manually with `--no-build`, first run
`make native validator MSL_REPLAY_ARITHMETIC=1`. Build the public Python
library separately with its default flags. Each replay worker starts a server.
Automatic selection caps workers at 16. Set `VALIDATION_WORKERS` lower on
memory-constrained hosts.

## Platform details

Native and wheel builds use the checked-in `tools/build/ppc_layout.json`.
After editing disk-layout declarations, regenerate it with `make ppc-layout`
and check the result with `make ppc-layout-check`. The PPC targets fetch the
pinned packages in `tools/build/ppc32_toolchain_packages.tsv`, verify SHA-256
and unpack them under `build/melee_core/toolchain`. Linux requires curl,
dpkg-deb and sha256sum. Copy the toolchain only between matching host
architectures.

On macOS use a case-sensitive filesystem for `src/Runtime/` and `src/runtime/`.
The PPC tools use Docker. Neither Apple Silicon nor Rosetta builds are
certified for recording replay locks.

See [benchmarks](performance/BASELINE.md) for build selection, memory usage
and performance comparisons.
