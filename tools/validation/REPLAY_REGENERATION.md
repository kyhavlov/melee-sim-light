# Replay regeneration

From a source checkout with the validation dependencies and extracted game data,
run `python -m tools.regenerate_replays archive.zip`. The input ZIP can contain
`.slp`, `.slp.gz`, `.slpz`, or `.slpz.gz` members. The output defaults to
`archive.regenerated.zip` beside the input ZIP and contains verified `.slp` files and a
`regeneration.jsonl` manifest. The manifest records an outcome for each
selected replay, including parse failures, unsupported captures, and the first
validation mismatch in rejected replays.

The default processes the full ZIP with up to 16 workers and Deflate level 5.
The CLI uses the native release build. Workers validate and compress replays
in parallel, then stream the compressed entries into one output ZIP.
Use `--start` and `--limit` for a range, or `--output` to choose the output path.
`--workers` overrides the worker count. On Linux, `--cores 0,2,4,6` pins one
worker per listed CPU. `--compression-level` overrides the Deflate level.

Regenerated replays preserve metadata, notes, and finalized gameplay events.
The converter upgrades supported older recordings to Slippi 3.20.0. It records
missing stage events, item instance IDs, and placements from the validated
simulation. As in Slippi Playback, raw stick axes absent from the source are
written as zero. These replays carry the Playback scene and retain their source
scene and input layout in metadata so MSL can apply the original replay rules.
The recorded processed inputs remain intact. Missing ranked player data uses
the empty Game Start values. The manifest records the source version.
The converter preserves the recorded Game End event. If the event is missing
and a finalized singles match ends with exactly one player out of stocks, the
manifest records `game_end: "missing"` and the winning port.
If rollback repeats an identical Game End, the converter keeps the final copy.
The converter also regenerates incomplete recordings through their last
confirmed frame. These members have `complete: false` in the manifest.
Use `--complete-only` to skip them. When trimming a provisional tail, the converter records the
discarded frame count and updates the final bookend and any `lastFrame`
metadata to match the output. The converter preserves Game End while dropping
later speculative frames when the terminal bookend is finalized or a singles
last-stock KO agrees with the recorded winner and last frame.
A quit rejected for an unfinalized rollback tail can still regenerate through
its last finalized frame with the quit event preserved.
If the raw stream was cut short or its length was never written, the converter
recovers the finalized prefix when it validates exactly. It also handles zero
padding after the last event in an unclosed stream. Recognized Slippi
3.6 online captures without Game End keep only frames outside the seven-frame
rollback window. If an active player's rows are missing for the rest of an
unclosed recording or one
that ended in a quit, the prefix stops before the first missing row and
omits any quit event.
The converter can also repair a length that extends past a finalized Game
End into metadata, or a repeated sequence of split Gecko packets.
The manifest marks repaired envelopes with `repaired_envelope: true`.
An interrupted capture can use its recorded Slippi patches when platform
metadata is missing. Exact recoveries report `played_on_missing: true`.
Recognized starting-stock overrides use each port's count from the first
Post-Frame. The manifest records `starting_stocks` after exact validation.

Older captures with the recorded UCF 0.84 patch can omit raw C-stick
axes. The converter tries an input consistent with the recorded stick position
and ASDI displacement, then validates the full replay. The manifest records
the number of reconstructed snaps. The original input events are preserved.
Playback recordings use processed fighter inputs. The same C-stick recovery
applies when playback supplied zero raw C-stick bytes for that UCF profile.
Older Playback captures can use the starting positions from the first Pre-Frame.
The converter can also retry a shield or action mismatch with recorded
processed fighter inputs. This requires an exact match and adds
`recorded_leader_inputs: true` to the manifest.
The converter uses the recorded UCF 0.74 code profile and backfills missing
hitlag in older Post-Frame layouts.
Complete Slippi 3.6 captures with recognized online code use the 3.7
event layout. The manifest records their original version.

## Exactness

The converter compares the [gameplay projection](../../agent_docs/VALIDATION.md)
and verifies stored fighter state on replays that already contain it.
Pokémon Stadium follows the recorded freeze and preload patches and verifies transformation events.
If old Playback captures omitted the original preload setting, an exact retry
can select early preload and report `stadium_preload: true`.
Console and playback captures without the Slippi offscreen patch can use the
retail camera with recorded fighter visibility for the magnifier.
The manifest records `retail_camera: true`.
An exact offline retry based on the camera projection reports
`magnifier_visibility: "projected"`.
Offline network captures use the offscreen damage patch when it appears in
their recorded Gecko list.
For legacy Stadium captures, the manifest records the monitor viewport as
`stadium_monitor_view: widescreen` or `stadium_monitor_view: retail`.
The retail retry requires an exact match. Legacy screen KOs use the recorded
Pre-Frame position for the camera update and still verify the Post-Frame result.
For older Ice Climbers recordings, the converter also tries split multiply-add
arithmetic if the default run differs.
It uses that run only if every compared field matches exactly, and records
`jit_arithmetic: split-fma` in the manifest.
Regeneration also requires an exact match when a known recording platform
lacks the arithmetic provenance required for the locked replay suite.
For netplay captures with an attack-velocity mismatch, it also tries retail
`fnmsubs` arithmetic and records `fnmsubs_profile: retail` when validation passes.
Offline Dolphin or network captures with a zero-sign mismatch can retry the
legacy `fnmsubs` profile.
If the first mismatch is only the sign of zero, that retry can use the same
movement tolerances as the original run.
An Ice Climbers capture can require both settings.
For a DamageFlyRoll mismatch, netplay captures can also retry using only the
recorded frame-start RNG seeds. An exact match records `rng_profile: frame-start`.
For a Samus tether position mismatch, an exact retry can restore each
leader's Pre-Frame input and RNG seed. It records `rng_profile: leader-pre-frame`.
On Final Destination, older netplay captures can record the background freeze
code while the background animates. An exact retry with the animated background
records `fd_background_profile: animated`.
For team matches, regeneration can retry with the previous frame's RNG
carried into stock sharing. The manifest records `rng_profile: stock-share`.
A final retry can drive Nana with her recorded Pre-Frame inputs for
human-controlled Ice Climbers, including captures that need the alternate
`fnmsubs` profile. It records `recorded_follower_inputs: true`.

When filling in missing stored state, the converter allows the differences
below and counts them in the manifest. The original recorded values are
preserved. Use `--strict-exactness` to require exact matches.

| Field | Maximum difference | Conditions |
| --- | --- | --- |
| Fighter X or Y position | 0.0002 game units | Includes Nana. |
| Item X or Y position | 0.002 game units | |
| Item X or Y velocity | 0.00005 game units/frame | |
| Nana's self-induced ground X speed | 0.00005 game units/frame | |
| Grabber's self-induced ground X speed | 0.00001 game units/frame | Both grounded in the same `CatchPull`, `CatchDashPull`, `CatchWait`, or `CatchAttack` state. One speed must be zero. |
| Falco's self-induced vertical speed | 1e-20 game units/frame | Both airborne on animation frame 1 of aerial Phantasm. One speed must be zero. |
| Self-induced vertical speed during a star KO | 0.000001 game units/frame | Both in the same `DeadUpStar` or `DeadUpStarIce` state. |
| Samus's self-induced air X or vertical speed | 0.00005 game units/frame | Both airborne in `AirCatchHit`. |
| Popo's self-induced air X or vertical speed | 0.000001 game units/frame | Both in aerial Belay's throw state with Nana present. |
| Fox/Falco laser or lowest-charge Shadow Ball angle | 0.000005 radians | The sampled angle byte must agree with a value within two ULPs of the direction of travel on each side. |
| Fox/Falco laser angle after a shield bounce | 0.00001 radians | The same reconstruction check applies at the verified bounce and remains valid while both sampled angle bytes stay unchanged. |
| Sheik needle trail anchor Y | 0.00001 game units | The sampled bytes must agree with both anchors reconstructed from projectile movement and frame history. |
| Mario/Dr. Mario cape item state | States 0 and 1 compare equal | These states use the same item script and callbacks. |
| Zelda/Sheik L-cancel status | Invalid values above 2 | On the first frame after transforming, the old recorder could read the dormant fighter's byte before it was initialized. |

The numeric limits are grouped in [the native validator](native.c).
