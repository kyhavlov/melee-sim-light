# Simulator architecture

## Ownership

- `src/api.{c,h}` is the only public API.
- `src/runtime/` owns shared game data, per-match state, scheduling, projections, and savestates.
- `src/platform/` owns native/PPC/Wasm hosting and raw DAT translation.
- `src/melee/` and `src/sysdolphin/` retain source-shaped gameplay ownership.
- `src/stubs/ledger.tsv` records explicit headless exclusions.
- `tools/data/` extracts the minimal supported retail profile consumed directly by the runtime,
  without depending on a second simulator or generated gameplay metadata.
- `tools/validation/` loads replays once through Peppi and performs per-frame work in C.
- `tools/viewer/` builds the public API to Wasm for live play.

Immutable `MslCoreGameData` is shared by every match in a batch. Mutable state is match-owned and
can be copied or serialized from one batch index and restored into any compatible index. Normal
runtime paths allocate nothing after initialization.

## Correctness

The canonical gate is the `melee_core_aggregate` suite. Every admitted recording must
pass strict comparison and its output lock; there is no classified-as-success path.
Validation uses replay RNG/stage-event authority where Slippi playback does, while free-running
runtime semantics remain source-owned.

```bash
make validation-suite
make validation-supported-domain
```

Use `validation-suite` for focused checks and `validation-supported-domain` with
default filters for the full native gate. Native validation checks every output
lock. PPC provides an independent check on individual suites.

## Source synchronization

`tools/build/source_sync.sh` compares canonical imported source against the commit pinned in
`src/upstream.lock` while accounting for the flattened canonical layout.

```bash
make source-check
tools/build/source_sync.sh diff > /tmp/melee-source.patch
```

Local gameplay deltas are classified in `src/upstream_delta_ledger.tsv`.

## Performance

The [public benchmark](../agent_docs/performance/BASELINE.md) measures single-frame
and 16-frame calls on the same recorded controller inputs. Both paths write every
observation and terminal flag. The runner compares those outputs outside the timed loop.
