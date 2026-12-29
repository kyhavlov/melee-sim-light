# Runtime API Reference

The native ABI is version 6. Rebuild both sides together when upgrading.
Check `msl_abi_version()` before passing arrays. This revision adds
`match_time` (elapsed fraction of the clock, -1 for unlimited matches),
`stage.randall.phase_offset` (frames relative to the match clock), and
`terminal.truncated` for external cutoffs.

The public native surface is declared in [`src/api.h`](src/api.h). One `MslBatch` owns its mutable environments
and initialization-only scratch; the immutable game data is loaded once per process (one data root
per process) and shared by every batch. Arrays are contiguous. A single frame has
`msl_batch_size(batch)` rows.

Different batches can run concurrently on separate threads, including creation and destruction.
Use each batch from one thread at a time; synchronize both batches when copying between them.

| call | purpose |
| --- | --- |
| `msl_game_data_acquire(data_root)` / `msl_game_data_release()` | load the process's game data ahead of any batch (e.g. before forking) and drop that hold |
| `msl_batch_create(data_root, count, out)` | load data (if not already loaded) and create independent environments |
| `msl_batch_reset(batch, configs, mask, observations)` | reset all or selected environments and write initial observations |
| `msl_batch_step(batch, inputs, observations, terminals)` | advance each unfinished environment one frame and write outputs |
| `msl_batch_step_window(batch, frame_count, inputs, observations, terminals)` | advance known consecutive inputs and write every frame |
| `msl_batch_observe(batch, observations, terminals)` | project current state without advancing |
| `msl_match_winner(observation, terminal)` | optionally score one match from its final rows |
| `msl_batch_copy(...)` | copy arbitrary environments between compatible batches |
| `msl_batch_save(...)` / `msl_batch_restore(...)` | serialize or restore one complete environment |
| `msl_batch_checkpoint(...)` / `msl_batch_rollback(...)` / `msl_batch_diff_pages(...)` | copy one environment out and back in place, whole or only chosen memory pages |

`data_root` may be the extraction root or its `raw/` directory. A `NULL` reset mask selects every
environment; otherwise each nonzero byte selects its corresponding row. Save artifacts include the
complete gameplay state plus public episode/viewpoint metadata and can restore into any index.
Save and restore with the same build and game data. The native pose layout changed,
so saves from previous builds must be regenerated.

## Python API

The main Python operations are:

```python
env.configure_match(...)
env.configure_matches(configs, env_ids=...)
env.reset_all()
env.reset_matches(env_ids)
env.step()
env.observe()
state = env.save(env_index)
env.restore(env_index, state)
env.copy_matches_from(source, destination_indices, source_indices)
```

### Stepping several frames

If the next 16 inputs are already known, fill `env.action_view[env.t:env.t + 16]`
and call `env.step_window(16)`. Any positive count that fits in the remaining buffer
works. The cursor advances by that count. As with repeated `step()`, each input
at index `t` produces a gamestate at `t + 1` and a terminal at `t`. A finished
match repeats its final outputs until reset. Use individual steps when choosing
actions from intermediate observations or resetting during the window.

In C, pass three disjoint arrays of `frame_count * batch_size` elements. Index
`t * batch_size + i` contains the input or corresponding output for match `i`
and relative step `t`. Windows use the same input and output types as `msl_batch_step`.

### Masks and automatic resets

`env.step_window(n, step_mask)` accepts a boolean mask of shape
`(n, batch_size)`. A false entry holds that match and republishes its state.
`fresh, terminal = env.step_and_reset_window(n, step_mask)` returns arrays
of that same shape. The step after a terminal publishes the new entry frame,
sets `fresh`, and ignores the queued action even when masked. The automatic
form wraps a fully exhausted buffer before stepping. A window cannot straddle
the end of a buffer. `env.truncate(ids)` cuts selected episodes at their last
published frame. Truncation alone does not determine a winner.

C callers can use `msl_batch_step_window_ex` for both modes or
`msl_batch_step_and_reset` for a single automatic step. Pass a single
configuration per match. If the next matchup depends on the result, stop at
the terminal and choose the next configuration before resetting.

### Replay handoff

The source checkout's validator can return a finalized input tape with
`return_tape=True`. Use `melee_sim.replay.advance(env, lane, tape, 0, stop)`
to reconstruct a prefix, then `replay.branch(env, lane)` and ordinary live inputs.
Recorded steps use captured RNG and stage events. Live steps use simulator
state. Treat tapes as trusted, build-specific data. See
[the handoff test](tests/test_replay_tape.py) for a working example.

### Checkpoint and rollback

Checkpoints rewind one live environment in place. A reset, restore or copy into that environment
invalidates its checkpoints.

```python
root = env.checkpoint(env_index)            # whole match, a uint8 array
env.step()
pages = env.changed_pages(env_index, root)  # uint32 indices of changed 4 KiB pages
env.rollback(env_index, root, pages=pages)
```

Omit `pages` for a full checkpoint or rollback. A partial checkpoint supports rollback of its
captured pages. For exact rollback, the list passed to rollback must cover every arena page
changed since capture. `changed_pages` compares against a full checkpoint. Pass a writable,
contiguous `uint8` array as `out` to reuse storage and a contiguous, aligned `uint32` vector for
`pages`.

## Native Input And Match Config

`msl_match_config_default()` and Python's `MatchConfig()` default to Fox/Falco on Final
Destination with four stocks, an eight-minute timer and UCF enabled.

| field | type | values / range | meaning |
| --- | --- | --- | --- |
| `stage` | `uint32_t` | `MSL_STAGE_*` | stage id |
| `random_seed` | `uint32_t` | any `uint32_t` | deterministic reset seed |
| `max_frame` | `int32_t` | `-1` or nonnegative | absolute frame cutoff. Default `28800` excludes startup frames. Use `-1` for unlimited time |
| `damage_ratio` | `float` | positive | global damage ratio |
| `num_players` | `uint8_t` | `2`, `3`, or `4` | active source players |
| `is_teams` | `uint8_t` | `0` or `1` | nonzero for teams |
| `friendly_fire` | `uint8_t` | `0` or `1` | enable team damage |
| `stocks` | `uint8_t` | `1..255` | starting stocks |
| `viewpoint_player` | `uint8_t` | active player index | player placed in observation slot zero |
| `ucf_cardinals` | `uint8_t` | `0` or `1` | enable the UCF 1.0 cardinal patch |
| `players[4]` | `MslPlayerConfig[4]` | active entries `< num_players` | per-player configuration |
| `stadium_transformations` | `uint8_t` | `0` (default) or `1` | enable Pokémon Stadium transformations |

`MslPlayerConfig` uses explicit, unpacked fields. Team and controller port accept their `*_AUTO`
constant; facing accepts `MSL_FACING_LEFT`, `MSL_FACING_RIGHT`, or `MSL_FACING_AUTO`.

| field | type | values / range | meaning |
| --- | --- | --- | --- |
| `character` | `uint8_t` | `MSL_CHARACTER_*` | supported character |
| `team` | `int8_t` | auto or `0..2` | team assignment |
| `facing` | `int8_t` | left, auto, or right | starting direction |
| `controller_port` | `int8_t` | auto or `0..3` | physical controller port |
| `costume` | `uint8_t` | character costume id | starting costume |
| `handicap` | `uint8_t` | `1..9` | starting handicap; normally `9` |

`MslInput` contains one raw controller row per source player:

| field | type | values / range | native meaning |
| --- | --- | --- | --- |
| `players[4].buttons` | `uint16_t` | OR of `MSL_BUTTON_*` | packed digital buttons |
| `players[4].main_x`, `main_y` | `int8_t` | `-80..80` | raw main stick |
| `players[4].c_x`, `c_y` | `int8_t` | `-80..80` | raw C-stick |
| `players[4].l`, `r` | `uint8_t` | `0..255` | raw analog triggers |

## Native Gamestate Output

`MslObservation` is the policy-facing state written by `msl_batch_reset()`, `msl_batch_step()`,
and `msl_batch_observe()`.

Player slots are viewpoint-relative: `slots[0]` is self, then allies by source
player index, then opponents by source player index. Eliminated leaders have
`present == 0` and zero dynamic fields; `source_player`, `team_relation`, `team_id`,
`char_id`, `stocks`, and `ledge_grabs` remain available. Unused leader slots have
`source_player == 255` and all other fields zero.

`followers[k]` is the Ice Climbers follower (Nana) of the player in `slots[k]`,
in the same `MslObservationPlayer` layout. Her `char_id` is her own fighter kind,
`11`, which is not an `MSL_CHARACTER_*` value; `source_player`, `team_relation`,
`team_id` and `stocks` repeat her leader's.
It has `present == 1` exactly while Slippi records follower rows: while her
fighter is awake, including her death animation, but not while she is eliminated
until the leader's Rebirth. Otherwise, and for every other character, it is
zeroed.

Top-level fields:

| field | type | values / range | shape |
| --- | --- | --- | --- |
| `frame_id` | `int32_t` | match frame id (starts at -123 in pre-match countdown) | scalar |
| `frame_pre_random_seed` | `uint32_t` | any `uint32_t` | scalar |
| `stage_id` | `uint32_t` | `MSL_STAGE_*` | scalar |
| `num_players` | `uint8_t` | `2`, `3`, or `4` | scalar |
| `viewpoint_player` | `uint8_t` | `0..num_players-1` | scalar |
| `is_teams` | `uint8_t` | `0` or `1` | scalar |
| `stage` | `MslObservationStage` | stage-owned state | scalar |
| `slots` | `MslObservationPlayer` | viewpoint-relative players | `[4]` |
| `items` | `MslItem` | active/inactive item slots | `[15]` |
| `followers` | `MslObservationPlayer` | follower of each slot's player | `[4]` |

`MslObservationPlayer`:

| field | type | values / range |
| --- | --- | --- |
| `present` | `uint8_t` | `0` or `1` |
| `source_player` | `uint8_t` | roster index `0..num_players-1`, or `255` for unused slots |
| `team_relation` | `uint8_t` | `0` self, `1` ally, `2` opponent |
| `team_id` | `uint8_t` | team assignment |
| `pos_x`, `pos_y` | `float` | world coordinates |
| `speed_air_x_self`, `speed_ground_x_self`, `speed_y_self` | `float` | self velocity components |
| `speed_x_attack`, `speed_y_attack` | `float` | attack/knockback velocity components |
| `percent` | `float` | damage percent, `0..999.9` |
| `shield_hp` | `float` | shield health, `0..60` |
| `action_id` | `uint16_t` | GALE01 action id |
| `action_frame` | `int16_t` | current action frame |
| `hitlag`, `hitstun` | `uint16_t` | remaining frames |
| `char_id` | `uint8_t` | `MSL_CHARACTER_*` |
| `stocks` | `uint8_t` | remaining stocks |
| `ledge_grabs` | `uint32_t` | entries into CliffCatch across all stocks this match, zero for followers |
| `facing` | `uint8_t` | `0` left, `1` right |
| `on_ground` | `uint8_t` | `0` or `1` |
| `jumps_left` | `uint8_t` | remaining air jumps |
| `hurtbox_state` | `uint8_t` | GALE01 hurtbox state id |
| `invulnerable` | `uint8_t` | `0` or `1` |
| `l_cancel` | `uint8_t` | `MSL_L_CANCEL_NONE` (`0`), `MSL_L_CANCEL_HIT` (`1`), `MSL_L_CANCEL_MISSED` (`2`) |
| `ground_id` | `uint16_t` | collision line last stood on, or `65535` if none |
| `last_attack_landed` | `uint8_t` | Slippi attack id of the last hit dealt, or `0` if none |
| `state_flags` | `uint8_t[5]` | Slippi Post-Frame state flag bytes in order |
| `stored` | `MslObservationStored` | Slippi stored state |

`l_cancel` reports success or failure on the first frame of aerial landing lag.
It is `0` on autocancels and every other frame.

The `MSL_STATE0_*` through `MSL_STATE4_*` masks match the index in `state_flags`.
For example, `state_flags[1] & MSL_STATE1_FAST_FALL` checks for fast fall.
`MSL_STATE4_OFFSCREEN` reflects the preceding render pass.
See the [Slippi Post-Frame spec](https://github.com/project-slippi/slippi-wiki/blob/master/SPEC.md#post-frame-update).

`MslObservationStored`:

| field | type | values / range |
| --- | --- | --- |
| `charge` | `uint8_t` | stored charge count |
| `spent` | `uint8_t` | OR of `MSL_SPENT_*` |
| `wall_jumps` | `uint8_t` | manual wall jumps since last grounded |
| `character_byte` | `uint8_t` | Kirby copy ID or Judge history |
| `character_value` | `float` | Fire Breath fuel or Peach float timer |
| `oil_panic_damage` | `int32_t` | Game & Watch's stored bucket damage |

`charge` reports the stored count for these moves. Kirby uses the same range when
copying Donkey Kong, Sheik, Samus, or Mewtwo. Other fighters and copies report `0`.

| fighter | move | count |
| --- | --- | --- |
| Donkey Kong | Giant Punch | `0..10` arm swings |
| Sheik | Needle Storm | `0..6` stored needles |
| Samus | Charge Shot | `0..7` charge levels |
| Mewtwo | Shadow Ball | `0..7` charge levels |
| Game & Watch | Oil Panic | absorbed projectiles (`0` empty, `3` or more full) |

`spent` is a bitmask. Test a flag with `&`, as in `stored.spent & MSL_SPENT_FLOAT`.

| flag | value | meaning when set |
| --- | --- | --- |
| `MSL_SPENT_NEUTRAL_LIFT` | `0x01` | aerial neutral special lift used |
| `MSL_SPENT_SIDE_LIFT` | `0x02` | aerial side special lift used |
| `MSL_SPENT_DOWN_LIFT` | `0x04` | aerial down special lift used |
| `MSL_SPENT_FLOAT` | `0x08` | Peach's float used |
| `MSL_SPENT_TETHER` | `0x10` | aerial tether used |
| `MSL_SPENT_AIR_ITEM_CATCH` | `0x20` | aerial item catch used |

- `character_byte` holds Kirby's internal copy ID (`4` means no copy). For Game & Watch,
  the rightmost four bits hold the latest Judge entry and the leftmost four bits hold
  the previous one. Each entry stores the hammer number minus one. For example, `0x72`
  means the latest hammer was 3 and the previous one was 8. Other fighters report `0`.
- `character_value` is Fire Breath fuel for Bowser or Kirby with Bowser's copy
  (`40..360`), or Peach's remaining float frames (`0..150`). Ending a float early
  can leave time in the timer.
- `oil_panic_damage` is the total damage stored in Game & Watch's bucket.
  `charge` counts the absorbed projectiles.

The stored record ends with one 32-bit value. Its C union exposes that value as
`oil_panic_damage` for Game & Watch and as `character_value` for the float cases above.
It contains zero for all other cases. NumPy exposes the same bits as `character_value_bits`.
Use `.view("<i4")` for Oil Panic damage or `.view("<f4")` for the float.

`MslItem` slots are fixed-capacity. Inactive slots have `exists == 0`.

| field | type | values / range |
| --- | --- | --- |
| `exists` | `uint8_t` | `0` or `1` |
| `state` | `uint8_t` | item state id |
| `type` | `uint16_t` | item kind/type id |
| `owner` | `int8_t` | source player id, or `-1` if none/unknown |
| `instance_id`, `attack_id`, `attack_instance` | `uint16_t` | attack/staling identity |
| `direction` | `float` | facing/direction scalar |
| `vel_x`, `vel_y` | `float` | world velocity |
| `pos_x`, `pos_y` | `float` | world coordinates |
| `damage` | `uint16_t` | item damage value |
| `timer` | `float` | item timer/frame counter |
| `spawn_id` | `uint32_t` | deterministic spawn identity |
| `misc0`, `misc1`, `misc2`, `misc3` | `uint8_t` | item-specific bytes |

`MslObservationStage` exposes moving platforms and Whispy's wind:

| field | type | values / range |
| --- | --- | --- |
| `randall.exists` | `uint8_t` | `0` or `1` |
| `randall.x`, `randall.y` | `float` | midpoint of the live collision floor in world coordinates |
| `fod_platforms.left`, `fod_platforms.right` | `float` | Fountain of Dreams platform heights |
| `whispy` | `uint8_t` | `MSL_WHISPY_NONE` (0), `MSL_WHISPY_LEFT` (1), `MSL_WHISPY_RIGHT` (2) |

## Terminal Output

`MslTerminal` is written by `msl_batch_step()` and `msl_batch_observe()`:

| field | type | values / range | meaning |
| --- | --- | --- | --- |
| `frame_id` | `int32_t` | current frame id | current frame |
| `stage_id` | `uint32_t` | `MSL_STAGE_*` | current stage |
| `done` | `uint8_t` | `0` or `1` | any terminal condition |
| `match_ended` | `uint8_t` | `0` or `1` | at most one player or team has stocks left |
| `stockout` | `uint8_t` | `0` or `1` | at least one player is out of stocks, even if their teammate is alive |
| `max_frame_reached` | `uint8_t` | `0` or `1` | match reached the configured frame cutoff |
| `alive_count` | `uint8_t` | `0..4` | players with stocks left |
| `alive_team_count` | `uint8_t` | `0..4` | distinct surviving team IDs |
| `team_alive_mask` | `uint8_t` | bit mask | bit `i` marks a surviving team with ID `i` |

The batch publishes `done` on the final frame after all players have acted. Further steps
keep that match frozen until reset or restore. Python's `step_and_reset()` resets it on the next call.

`msl_match_winner(&observations[i], &terminals[i])` returns the winning `team_id` in teams
or `source_player` otherwise. The Python equivalent after `env.step()` is
`melee_sim.match_winner(env.current_frame[i], env.terminal_at(env.t - 1)[i])`.
An unfinished match, simultaneous final elimination, or exact tie returns `MSL_NO_WINNER`
(`-1` in C, `None` in Python).

Elimination takes precedence on the cutoff frame. For a timeout, a side loses if any of
its players exceeded 60 ledge grabs, including an eliminated teammate. If both sides
exceeded the limit or neither did, more total stocks wins. On equal stocks, the lower
sum of surviving players' damage percentages wins. Callers using a different ruleset
can score the same final rows themselves.

## Sharing game data across worker processes

An `EnvBatch` needs the process's immutable game data, about 300 MB, which is loaded once per
process. A trainer that shards its environments over one `EnvBatch` per CPU core would pay that per
worker if each worker loaded it independently. Instead, load it once in a template process and
fork the workers from that: the game data is never written after initialization (workers stepping
thousands of frames dirty only a few MB), so the forked copies share its pages copy-on-write.

The training process itself is usually not a safe template (a JAX or CUDA context, thread pools).
Use `multiprocessing`'s `forkserver`, which is a fresh interpreter, and give it a preload module
that loads the data before any worker is forked:

```python
# myproject/sim_preload.py -- imported by the forkserver before it forks workers.
import os
os.environ.setdefault("OPENBLAS_NUM_THREADS", "1")  # workers don't need BLAS threads
import gc
import melee_sim

melee_sim.preload_game_data()  # MSL_DATA_DIR, or pass the data dir explicitly
gc.collect()
gc.freeze()  # keep the workers' first GC pass from copying the inherited heap
```

```python
import multiprocessing as mp

ctx = mp.get_context("forkserver")
ctx.set_forkserver_preload(["myproject.sim_preload"])
workers = [ctx.Process(target=step_shard, args=(i,)) for i in range(16)]
```

Each worker then builds its own `EnvBatch` as usual; `msl_batch_create` finds the data already
loaded. In C the equivalent is `msl_game_data_acquire(root)` in the template before forking, and
`msl_game_data_release()` when the template no longer needs it.

Constraints: one data root per process (a second root is `MSL_INVALID_STATE`), and the usual
one: a batch is driven from one thread at a time. Which thread does not matter; every reset and
step rebinds the runtime's thread-local context from the batch. Without a preload nothing changes:
each process loads the data on its first batch.

### Native source extensions

A project that needs match-local state or callbacks during simulation can
build its C sources alongside the native core. The default build has no
extension fields or calls.

```sh
make python-release MSL_EXTENSION="$PWD/extension" BUILD_ROOT="$PWD/build/custom"
export MSL_CORE_LIBRARY="$PWD/build/custom/python-release/libmelee_core.so"
```

The extension directory supplies `msl_extension.h` and the functions in
[`src/runtime/extension.h`](src/runtime/extension.h). All C files under
that directory are compiled. Use a separate build directory per extension
and rebuild against the same source revision. This interface follows the
internal match layout and is outside the public binary ABI.

If your extension exports its own entry points that call internal simulator
code, include `runtime/context.h` and start each with `MSL_RUNTIME_ENTRY();`.
This binds the thread's gameplay context for the call and restores the caller's
register on return. Hooks invoked by the simulator already run in that scope.

Keep persistent state in `MslExtensionState`. It is copied, saved and
restored with the match. Use `MslResetState` for values that must survive a
reset, including when two lanes share the same initial configuration.
Both types must be plain values without pointers. Hooks run on the batch
thread and must avoid allocation. A window can finish one lane before it
visits the next, so keep decisions independent across lanes.
