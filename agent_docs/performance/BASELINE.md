# Performance baseline

## Public C API

AMD Ryzen 9 9950X3D, CPU 7 on the 96 MiB V-cache CCD, performance governor,
Linux x86-64, GCC 13.3.0. Each cell is the median of five runs in match-frames
per second. The benchmark calls the same public C API through each shared
library. The installed wheel selected x86-64-v4 on this host. The checkout
build used the local CPU and automatic profile-guided optimization.

| Build | Matches | 1 frame per call | 16 frames per call |
| --- | ---: | ---: | ---: |
| Installed wheel | 256 | 190,558 | 283,343 |
| Installed wheel | 512 | 176,801 | 261,012 |
| Local build | 256 | 197,591 | 301,425 |
| Local build | 512 | 183,280 | 276,303 |

For each batch size, select evenly spaced games from the 528 human input
tapes. Reset two independent batches to the same public match configurations.
Run 12 warmup windows, then 70 timed windows of 16 frames each. Alternate
which batch runs first and compare every observation and terminal byte outside
the timer. The scalar batch makes 16 calls per window. Neither batch reached
a terminal in these prefixes. Inputs, initialization, Python and policy inference
are outside the timer. Digests including warmup were `41451cdf6d8e08f5` at 256
and `66edaaa7191e53c5` at 512 across both builds.

```sh
make -j12 native-release-benchmark python-library
make benchmark-prepare
uv build --wheel
tmp=$(mktemp -d)
uv venv "$tmp/venv"
uv pip install --python "$tmp/venv/bin/python" dist/*.whl
wheel=$(cd "$tmp" && venv/bin/python -I -c 'from melee_sim import _native; print(_native.library()._name)')
for n in 256 512; do
  for lib in "$wheel" build/melee_core/python/libmelee_core.so; do
    taskset -c 7 build/melee_core/native-release/replay-bench data/raw \
      build/melee_core/benchmark/cases.tsv --public-window 16 "$n" "$lib"
  done
done
```

Repeat with alternating build order. Keep the SMT sibling idle. Discard
runs with more than 0.5% off-CPU time in either mode, sibling load over
5%, or other load above six cores (three if more than one shares the CCD).
Use the same host, compiler and workload for comparisons.

### Comparing two builds

Use `--public-compare` to run two shared libraries on identical inputs at the
same step size. The runner alternates which library goes first each call
and checks every observation and terminal byte outside the timer. It warms
up for 192 frames and times 1,120 frames per match, rounding each duration
up to a whole call. A step size of 1 exercises `msl_batch_step`.

```sh
taskset -c 7 build/melee_core/native-release/replay-bench data/raw \
  build/melee_core/benchmark/cases.tsv --public-compare 16 256 "$base" "$candidate"
```

Use the paired gain to screen changes. Confirm gains with separate
`--public-window` runs since loading both libraries changes cache usage.

## Build selection

Linux x86-64 wheels contain FMA, x86-64-v3 and x86-64-v4 libraries. Python
selects the highest supported level once, before loading the simulator.
An explicit `MSL_CORE_LIBRARY` path takes precedence.

`make python-library` and `make python-release` build for the host CPU.
On Linux x86-64 with GCC 13.3.0 and extracted game data, both automatically
profile generated gameplay across the roster and all three player counts.
The instrumented library stays in a private build directory. An unchanged
build reuses the optimized library. Use the same binary for saving and
restoring matches.

For standalone measurements, `native-release-benchmark` and `native-pgo`
produce `replay-bench` under `build/melee_core/native-release` and
`build/melee_core/native-pgo` respectively. Omit the final library argument
to benchmark their linked implementations.

## Internal measurements

`make benchmark-native BENCHMARK_CPU=7 BENCHMARK_MATCHES=256` runs the
internal stepping benchmark. Adjust the core and batch size for the host.
It uses a different warmup and reset schedule from the public benchmark.
Use `make subsystem-profile` for a breakdown of that internal workload.

### Additional checks

Use `make pose-curve-check` for the direct decoder comparison. Run
`make native-pgo MSL_REPLAY_ARITHMETIC=1 MSL_PGO_BUILD="$PWD/build/melee_core/pgo-validation"`
to build a separate replay runner for validation.

## Memory

On the Linux host above, `preload_game_data()` added about 438 MiB of
private resident memory. Batches in one process share that game data.
Preloading before forking lets workers share its read-only pages.

| Final Destination singles | Additional KiB per match |
| --- | ---: |
| Fox vs Falco | 1,097 |
| Marth vs Sheik | 1,222 |
| Ice Climbers vs Ice Climbers | 1,233 |
| Peach vs Peach | 1,829 |
| Peach vs Ice Climbers | 1,873 |

Each row uses a fresh Python process with the local build. Sum
`Private_Clean` and `Private_Dirty` from `/proc/self/smaps_rollup` after
preloading. Create 256 matches in an `EnvBatch` with `length=16`, reset,
then run 12 neutral 16-frame windows, rewinding the buffer with
`reset_cursor()` after each call. Divide the increase by 256. These
figures include Python buffers and reflect resident pages, so longer
buffers or different matchups will change the cost.
