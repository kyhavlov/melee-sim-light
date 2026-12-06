"""Verify Slippi replays in the simulator and backfill stored fighter state."""

from __future__ import annotations

import argparse
import concurrent.futures
import gzip
import itertools
import json
import multiprocessing
import os
import re
import shutil
import struct
import sys
import tempfile
import time
from contextlib import closing
from multiprocessing.connection import wait
from pathlib import Path
from zipfile import BadZipFile, ZIP_DEFLATED, ZipFile, ZipInfo

from peppi_py import _read_slippi
import pyarrow.compute as pc

from tools.validation import validate_replay as validation
from tools.validation.admission import (
    PATCH_FD_BACKGROUND_FROZEN,
    PATCH_STADIUM_PRELOAD,
    REPLAY_PLATFORMS,
    SCREEN_KO_FREEZE_HOOKS,
    capture_issues,
    has_legacy_online_scene,
    has_playback_stadium_preload,
    has_starting_stock_override,
    has_ucf_084_cardinals,
    has_unfrozen_screen_ko,
    legacy_stadium_monitor_view,
    legacy_ucf_profile,
    replay_events,
    slippi_patches,
    stadium_is_frozen,
    whispy_patch,
)
from tools.validation.deflate_zip import DeflateZipFile, deflate_member
from tools.validation.reconstruct_cstick import CStickRecovery, msl_has_placeholder_cstick
from tools.validation.slpz import decompress_slpz
from tools.validation.stored import POST_FRAME, STORED_END, STORED_OFFSET, _sizes, expected_stored


REPLAY_SUFFIXES = (".slp", ".slp.gz", ".slpz", ".slpz.gz")
SLIPPI_FINAL_DESTINATION = 32
SLIPPI_ICE_CLIMBERS = 14
SLIPPI_SAMUS = 16
SLIPPI_DAMAGE_FLY_ROLL = "91"
SLIPPI_SAMUS_AIR_CATCH_HIT = 358
DEFAULT_COMPRESSION_LEVEL = 5
WORKERS_PER_PROCESS = 8
# Slippi 3.20.0 adds the stored fighter state to Post-Frame. Readers such as
# peppi select Post-Frame columns by the recorded version, so a backfilled
# replay is visible to them only when it says 3.20.0. 3.19 added no event
# fields, so a 3.18 or 3.19 replay with the backfilled Post-Frame has the
# 3.20.0 layout except Game Start's ranked fields, which readers skip by size.
STORED_STATE_VERSION = (3, 20, 0)
STAMPABLE_VERSION = (3, 18, 0)


def _legacy_netplay_layout(raw: bytes, sizes: list[int], start: int) -> bool:
    return (raw[start:start + 5] == b"\x36\x03\x06\x00\x00"
            and sizes[0x36] == 0x1A2 and sizes[0x38] == 0x48 and sizes[0x3C] == 4)


def _decode_member(archive: ZipFile, member: ZipInfo) -> tuple[str, bytes]:
    raw = archive.read(member)
    name = member.filename
    if name.lower().endswith(".gz"):
        raw = gzip.decompress(raw)
        name = name[:-3]
    if name.lower().endswith(".slpz"):
        raw = decompress_slpz(raw)
        name = name[:-1]
    return name, raw


def _finalized_prefix(raw: bytes, *, through: int | None = None) -> bytes:
    """Repair an interrupted envelope using its last complete bookend."""
    try:
        sizes, count = _sizes(raw)
    except ValueError:
        return raw
    declared_length = int.from_bytes(raw[11:15], "big")
    unclosed = declared_length == 0
    interrupted = unclosed or 15 + declared_length > len(raw)
    pos = 17 + 3 * count
    legacy_bookend = unclosed and through is None and _legacy_netplay_layout(raw, sizes, pos)
    end = 0
    while pos < len(raw):
        event = raw[pos]
        size = sizes[event]
        next_pos = pos + 1 + size
        if not size:
            if unclosed and end and event == 0 and not raw[pos:].strip(b"\x00"):
                break
            return raw
        if next_pos > len(raw):
            break
        if event == 0x3C and size >= 8:
            frame, finalized = struct.unpack_from(">ii", raw, pos + 1)
            if through is not None and -123 < through <= finalized <= frame:
                raw = raw[:pos + 5] + struct.pack(">i", through) + raw[pos + 9:next_pos]
                end = next_pos
                break
            if ((interrupted and -123 < finalized <= frame) or
                    (next_pos == len(raw) and frame == finalized)):
                end = next_pos
        elif event == 0x3C and legacy_bookend:
            end = next_pos
        elif interrupted and event == 0x39 and end == pos:
            end = next_pos
        pos = next_pos
    if not end:
        return raw
    return raw[:11] + struct.pack(">I", end - 15) + raw[15:end] + b"U\x08metadata{}}"


def _collapse_duplicate_endings(raw: bytes, endings: list[int], size: int) -> bytes:
    """Keep the final copy of a Game End repeated during rollback."""
    last = endings[-1]
    if any(raw[start:start + size] != raw[last:last + size] for start in endings[:-1]):
        raise ValueError("conflicting Game End events")
    parts = []
    position = 15
    for start in endings[:-1]:
        parts.append(raw[position:start])
        position = start + size
    parts.append(raw[position:])
    length = int.from_bytes(raw[11:15], "big") - size * (len(endings) - 1)
    return raw[:11] + struct.pack(">I", length) + b"".join(parts)


def _upgrade_legacy_netplay(raw: bytes, sizes: list[int], start: int, *, prefix=False) -> bytes:
    """Give a 3.6 online capture the 3.7 event layout."""
    end = 15 + int.from_bytes(raw[11:15], "big")
    out = bytearray(raw[:start])
    for pos in range(17, start, 3):
        if out[pos] == 0x36:
            out[pos + 2] += 2
        elif out[pos] == 0x3C:
            out[pos + 2] += 4
    previous = None
    pos = start
    while pos < end:
        command = raw[pos]
        next_pos = pos + sizes[command] + 1
        out.extend(raw[pos:next_pos])
        if command == 0x36:
            out.extend(b"\x02\x08")
        elif command == 0x3C:
            # The native writer keeps only the validated final occurrence.
            out.extend(raw[pos + 1:next_pos])
        elif command == 0x39 and (previous != 0x3C or next_pos != end):
            return raw
        previous = command
        pos = next_pos
    if previous == 0x3C and prefix:
        # Before 67f83e0, Frame Bookend omitted the finalized frame. The
        # online code could roll back at most seven frames (Online/Online.s).
        last_frame = struct.unpack_from(">i", out, len(out) - 4)[0]
        if last_frame - 7 <= -123:
            return raw
        struct.pack_into(">i", out, len(out) - 4, last_frame - 7)
    elif previous != 0x39:
        return raw
    out[start + 2] = 7
    struct.pack_into(">I", out, 11, len(out) - 15)
    out.extend(raw[end:])
    return bytes(out)


def _collapse_duplicate_gecko_packets(raw: bytes) -> bytes:
    """Remove an in-order retransmission of split Gecko packets."""
    sizes, count = _sizes(raw)
    end = 15 + int.from_bytes(raw[11:15], "big")
    position = 17 + 3 * count
    seen = {}
    last_repeat = -1
    complete = False
    parts = []
    kept_start = 15
    while position < end:
        command = raw[position]
        next_position = position + sizes[command] + 1
        if command == 0x10 and raw[next_position - 2] == 0x3D:
            packet = raw[position:next_position]
            index = seen.get(packet)
            if index is None:
                if complete:
                    return raw
                seen[packet] = len(seen)
                complete = packet[-1] == 1
            else:
                if index <= last_repeat:
                    return raw
                last_repeat = index
                parts.append(raw[kept_start:position])
                kept_start = next_position
        position = next_position
    if not complete or not parts or last_repeat != len(seen) - 1:
        return raw
    parts.append(raw[kept_start:end])
    stream = b"".join(parts)
    return raw[:11] + struct.pack(">I", len(stream)) + stream + raw[end:]


def _read_replay_events(raw: bytes):
    try:
        return raw, *replay_events(raw)
    except ValueError as exc:
        # Spectator streams can include a second copy of the same packet
        # sequence interleaved with the first. Check the repaired stream too.
        if str(exc) == "truncated Gecko block":
            repaired = _collapse_duplicate_gecko_packets(raw)
            if repaired is not raw:
                return repaired, *replay_events(repaired)
        declared_end = 15 + int.from_bytes(raw[11:15], "big")
        metadata_start = raw.find(b"U\x08metadata{", 15)
        if not 15 <= metadata_start < declared_end:
            raise
        repaired = raw[:11] + struct.pack(">I", metadata_start - 15) + raw[15:]
        codes, bookend, endings = replay_events(repaired)
        if not endings or bookend is None or bookend[0] != bookend[1]:
            raise
        # The declared event stream ran into the metadata after Game End.
        return repaired, codes, bookend, endings


def _read_replay(raw: bytes):
    with tempfile.NamedTemporaryFile(suffix=".slp") as source:
        source.write(raw)
        source.flush()
        try:
            return _read_slippi(source.name, False)
        except (OSError, ValueError):
            # Peppi expects the root to close after metadata. Replay notes
            # can follow it as a separate root object, which we keep in output.
            end = 15 + int.from_bytes(raw[11:15], "big")
            if not raw.startswith(b"U\x08metadata{", end) or not raw.endswith(b"}}"):
                raise
            notes = raw.rfind(b"}U\x05notes{", end)
            if notes < 0:
                raise
            source.seek(notes + 1)
            source.write(b"}")
            source.truncate()
            source.flush()
            return _read_slippi(source.name, False)


def _trim_last_frame(raw: bytes, last_frame: int | None, through: int) -> bytes:
    if last_frame in (None, through):
        return raw
    end = 15 + int.from_bytes(raw[11:15], "big")
    key = b"U\x09lastFramel"
    previous = key + struct.pack(">i", last_frame)
    trailer = raw[end:]
    if trailer.count(previous) != 1:
        raise ValueError("ambiguous-last-frame-metadata")
    return raw[:end] + trailer.replace(previous, key + struct.pack(">i", through))


def _last_stock_winner(game, frame: int) -> str | None:
    players = game.start["players"]
    if (len(players) != 2 or game.start["is_teams"] or
            not 0 <= frame < 60 * game.start["timer"]):
        return None
    ports = game.frames.field("ports")
    stocks = {}
    for player in players:
        port = player["port"]
        post = ports.field(port).field("leader").field("post")
        stocks[port] = post.field("stocks")[-1].as_py()
    if None in stocks.values() or list(stocks.values()).count(0) != 1:
        return None
    return next(port for port, count in stocks.items() if count > 0)


def _stamp_stored_state_version(raw: bytes) -> tuple[bytes, tuple[int, int, int] | None]:
    """Label a backfilled 3.18 or 3.19 replay 3.20.0. Return the source version when relabeled."""
    sizes, count = _sizes(raw)
    start = 17 + 3 * count
    if raw[start] != 0x36 or sizes[POST_FRAME] != STORED_END - 1:
        raise ValueError("expected a Game Start and the stored-state Post-Frame layout")
    version = tuple(raw[start + 1:start + 4])
    if not STAMPABLE_VERSION <= version < STORED_STATE_VERSION:
        return raw, None
    return raw[:start + 1] + bytes(STORED_STATE_VERSION) + raw[start + 4:], version


def _regenerate_member(archive, member, native, pool, timeout, relaxed_floats,
                       include_finalized_prefixes):
    try:
        name, raw = _decode_member(archive, member)
    except (BadZipFile, EOFError, OSError, RuntimeError, ValueError) as exc:
        return None, {"status": "error", "error": str(exc)}
    return _regenerate_replay(name, raw, native, pool, timeout, relaxed_floats,
                              include_finalized_prefixes)


def _fnmsubs_retry(detail, online, played_on):
    field = detail.get("field", "").partition("[")[0].removeprefix("follower_")
    if field not in ("speed_x_attack", "speed_y_attack"):
        return None, False
    signed_zero = {detail["expected"], detail["actual"]} == {
        "0 (0x00000000)", "-0 (0x80000000)"
    }
    if online:
        return "retail", signed_zero
    if played_on in ("dolphin", "mainline dolphin", "network") and signed_zero:
        return "dolphin-legacy", True
    return None, False


def _has_fighter_input_mismatch(details):
    return bool(details) and any(
        row["frame"] == details[0]["frame"] and
        row["field"].partition("[")[0] in ("action_id", "shield_hp")
        for row in details
    )


def _position_mismatch_action(game, detail):
    match = re.fullmatch(r"(follower_)?pos_[xy]\[([0-3])\]", detail.get("field", ""))
    if not match:
        return None
    ports = sorted(player["port"] for player in game.start["players"])
    role = "follower" if match[1] else "leader"
    actor = game.frames.field("ports").field(ports[int(match[2])]).field(role)
    actions = actor.field("post").field("state").filter(
        pc.equal(game.frames.field("id"), detail["frame"])
    ).drop_null()
    return actions[-1].as_py() if len(actions) else None


def _validate_replay_profiles(compare, game, codes, *, relaxed_floats, stored, missing_cstick,
                              has_ice_climbers, played_on, playback_preload, patches,
                              retail_camera, legacy_screen_ko, stadium_monitor_view):
    scene = game.start.get("scene", {}).get("major")
    online = scene == 8
    stage = game.start["stage"]
    teams = game.start["is_teams"]
    relaxed_floats = relaxed_floats and not playback_preload
    result, snaps = compare(relaxed_floats=relaxed_floats and not stored)
    selected = result, snaps, {}

    def attempt(**profile):
        nonlocal selected
        alternate, snaps = compare(**profile)
        if alternate["pass"]:
            selected = alternate, snaps, profile
        return alternate

    def passed():
        return selected[0]["pass"]

    if missing_cstick and not passed() and result["tolerated_values"]:
        # A tolerated displacement can hide input reconstruction needed
        # to reproduce a collision on the same frame.
        attempt(relaxed_floats=False)
    retry_fnmsubs = None
    if not passed():
        details = result["details"]
        first = next(iter(details), {})
        magnifier_detail, magnifier_fnmsubs = first, None
        input_fnmsubs = None
        field = first.get("field", "").partition("[")[0].removeprefix("follower_")
        roll_mismatch = (field == "action_id" and
                         SLIPPI_DAMAGE_FLY_ROLL in (first["expected"], first["actual"]))
        retry_fnmsubs, signed_zero = _fnmsubs_retry(first, online, played_on)
        if retry_fnmsubs is not None:
            # The zero sign is recorded, but the scene alone cannot identify
            # the JIT's fnmsubs behavior.
            alternate = attempt(fnmsubs_profile=retry_fnmsubs,
                                relaxed_floats=relaxed_floats and not stored and signed_zero)
            if not alternate["pass"] and signed_zero:
                magnifier_detail = next(iter(alternate["details"]), {})
                magnifier_fnmsubs = retry_fnmsubs
                if _has_fighter_input_mismatch(alternate["details"]):
                    details = alternate["details"]
                    input_fnmsubs = retry_fnmsubs
        elif online and not stored and roll_mismatch:
            # A fighter reseed can count earlier draws twice.
            attempt(frame_start_rng=True, relaxed_floats=False)
        if not passed() and playback_preload:
            alternate = attempt(slippi_patches=patches | PATCH_STADIUM_PRELOAD, relaxed_floats=False)
            if (not alternate["pass"] and stadium_monitor_view == "retail" and
                    alternate["details"] and alternate["details"][0]["field"] == "stadium_state"):
                # Old Playback did not preserve the source viewport hook.
                attempt(slippi_patches=patches | PATCH_STADIUM_PRELOAD,
                        stadium_monitor_view="widescreen", relaxed_floats=False)
        if (not passed() and online and not stored and stage == SLIPPI_FINAL_DESTINATION and
                patches & PATCH_FD_BACKGROUND_FROZEN and (field == "animation_index" or roll_mismatch)):
            # Historical Gecko lists can carry the freeze write while the
            # capture uses the animated background's RNG.
            attempt(slippi_patches=patches & ~PATCH_FD_BACKGROUND_FROZEN, relaxed_floats=False)
        if not passed() and scene != 0x0E and _has_fighter_input_mismatch(details):
            # Playback uses the recorded processed input, including Z and trigger.
            alternate = attempt(recorded_leader_inputs=True, fnmsubs_profile=input_fnmsubs,
                                relaxed_floats=False)
            if not alternate["pass"] and input_fnmsubs is None:
                input_fnmsubs, _ = _fnmsubs_retry(next(iter(alternate["details"]), {}), online, played_on)
                if input_fnmsubs is not None:
                    attempt(recorded_leader_inputs=True, fnmsubs_profile=input_fnmsubs,
                            relaxed_floats=False)
        if (not passed() and retail_camera and scene == 2 and
                magnifier_detail.get("field", "").startswith("percent[")):
            # Some offline recordings carry a stale visibility bit.
            attempt(projected_magnifier_visibility=True, fnmsubs_profile=magnifier_fnmsubs,
                    relaxed_floats=False)
        if (not passed() and online and not stored and
                any(player["character"] == SLIPPI_SAMUS for player in game.start["players"]) and
                _position_mismatch_action(game, first) == SLIPPI_SAMUS_AIR_CATCH_HIT):
            # Samus's grapple consumes RNG after the per-fighter callbacks.
            attempt(recorded_leader_rng=True, relaxed_floats=False)

    if not stored and has_ice_climbers and (not passed() or selected[0]["tolerated_values"]):
        # Older Dolphin builds can split a double multiply-add in Nana's blend.
        try:
            split_fnmsubs = None
            alternate = attempt(jit_arithmetic=1, relaxed_floats=False)
            if retry_fnmsubs is not None and not alternate["pass"]:
                split_fnmsubs = retry_fnmsubs
                alternate = attempt(fnmsubs_profile=split_fnmsubs, jit_arithmetic=1,
                                    relaxed_floats=False)
            if not alternate["pass"] and playback_preload:
                attempt(slippi_patches=patches | PATCH_STADIUM_PRELOAD, fnmsubs_profile=split_fnmsubs,
                        jit_arithmetic=1, relaxed_floats=False)
        except RuntimeError:
            return *selected, False
    if not passed() and teams:
        # Stock sharing initializes CPU state before Playback restores the
        # scheduler's seed.
        attempt(stock_share_rng=True, relaxed_floats=relaxed_floats and not stored)
    if (not passed() and retail_camera and not legacy_screen_ko and
            _position_mismatch_action(game, first) in range(6, 11)):
        monitor = legacy_stadium_monitor_view(codes) if stage == 3 else None
        profile = dict(legacy_screen_ko=True, stadium_monitor_view=monitor, relaxed_floats=False)
        if not attempt(**profile)["pass"] and teams:
            attempt(stock_share_rng=True, **profile)
    if not passed() and not stored and has_ice_climbers:
        alternate = attempt(recorded_follower_inputs=True, relaxed_floats=relaxed_floats)
        if not alternate["pass"] and retry_fnmsubs is not None:
            attempt(recorded_follower_inputs=True, fnmsubs_profile=retry_fnmsubs, relaxed_floats=False)
    if not passed() and stadium_monitor_view == "widescreen":
        attempt(stadium_monitor_view="retail", relaxed_floats=False)
    return *selected, True


def _regenerate_replay(name, raw, native, pool, timeout, relaxed_floats,
                       include_finalized_prefixes):
    try:
        repaired_envelope = False
        interrupted_envelope = False
        declared_length = int.from_bytes(raw[11:15], "big")
        if include_finalized_prefixes and (not declared_length or 15 + declared_length > len(raw)):
            repaired = _finalized_prefix(raw)
            repaired_envelope = interrupted_envelope = repaired is not raw
            raw = repaired
            if interrupted_envelope:
                relaxed_floats = False
        try:
            repaired, codes, bookend, endings = _read_replay_events(raw)
            if repaired is not raw:
                raw = repaired
                repaired_envelope = True
                relaxed_floats = False
            sizes, count = _sizes(raw)
            game_start = 17 + 3 * count
            stage_event_version_normalized = (
                raw[game_start:game_start + 5] == b"\x36\x03\x11\x00\x00"
                and sizes[0x3A] == 12
                and sizes[0x3F:0x42] == [9, 5, 8]
            )
            if stage_event_version_normalized:
                # Some 3.17 captures already write the 3.18 Frame Start and
                # stage events. Peppi selects their schema from Game Start.
                raw = raw[:game_start + 2] + b"\x12" + raw[game_start + 3:]
            if len(endings) > 1:
                raw = _collapse_duplicate_endings(raw, endings, sizes[0x39] + 1)
            legacy_netplay_version_normalized = (
                _legacy_netplay_layout(raw, sizes, game_start)
                and has_legacy_online_scene(codes)
            )
            if legacy_netplay_version_normalized:
                normalized = _upgrade_legacy_netplay(raw, sizes, game_start,
                                                     prefix=include_finalized_prefixes and not endings)
                if normalized is raw:
                    return None, {"status": "unsupported", "reasons": ["incomplete-history"]}
                raw = normalized
                relaxed_floats = False
                if not endings:
                    _, bookend, _ = replay_events(raw)
            # Peppi stops at the first Game End. Give it the canonical ending.
            game = _read_replay(raw)
        except (OSError, ValueError) as exc:
            return None, {"status": "parse_failed", "error": str(exc)}
        except BaseException as exc:
            # PyO3 wraps parser assertions in a BaseException subclass.
            if (type(exc).__module__, type(exc).__name__) != ("pyo3_runtime", "PanicException"):
                raise
            return None, {"status": "parse_failed", "error": str(exc)}
        post_size = sizes[POST_FRAME]
        # Backfilled replays retain the original version and use the exact
        # stored-state layout. Older, longer payloads are custom extensions.
        version = tuple(game.start["slippi"]["version"])
        if ((post_size < STORED_END - 1 and post_size not in (0x48, 0x4C, 0x50, STORED_OFFSET - 1))
                or (post_size > STORED_END - 1 and version < (3, 20, 0))):
            return None, {"status": "unsupported", "reasons": ["post-frame-layout"]}
        terminal_bookend = (
            bookend is not None and len(game.frames) > 0
            and game.frames.field("id")[-1].as_py() == bookend[0]
        )
        missing_end = game.end is None and terminal_bookend
        finalized_end = terminal_bookend and bookend[0] == bookend[1]
        game_end = game.end or {}
        player_quit = (game_end.get("method") == "NoContest" and
                       any(player["port"] == game_end.get("lras_initiator")
                           for player in game.start["players"]))
        terminal_frame = bookend[1] if terminal_bookend else None
        if (terminal_bookend and not finalized_end and game_end.get("method") == "Game" and
                game.metadata.get("lastFrame") == bookend[0]):
            # A recorded last-stock KO can end the game before the online
            # acknowledgement catches up. Keep the ending attempt and omit
            # only later frames from an earlier rollback attempt.
            winner = _last_stock_winner(game, bookend[0])
            if winner is not None and any(
                    player["port"] == winner and player["placement"] == 0
                    for player in game_end.get("players", ())):
                terminal_frame = bookend[0]
        finalized_through = None
        if ((missing_end and include_finalized_prefixes) or
                (game.end is not None and terminal_bookend and terminal_frame == bookend[0])):
            last_published = int(game.frames.field("id").to_numpy(zero_copy_only=False).max())
            if terminal_frame < last_published:
                # Rollback can leave speculative frames ahead of the last bookend.
                finalized_through = terminal_frame
        allow_missing_end = missing_end and (finalized_end or finalized_through is not None)
        ucf_profile = legacy_ucf_profile(codes)
        legacy = ucf_profile is not None
        scene = game.start.get("scene", {}).get("major")
        online = scene == 8
        # Slippi's 0x40-byte Pre-Frame payload includes raw main-stick Y but
        # predates raw C-stick X/Y (Slippi ASM c852afa).
        ports = [player["port"] for player in game.start["players"]]
        missing_cstick = False
        if has_ucf_084_cardinals(codes):
            # Playback can publish zero raw C-stick bytes when its source
            # replay only supplied the processed stick axes.
            missing_cstick = sizes[0x37] == 0x40 or (
                scene == 0x0E and msl_has_placeholder_cstick(game.frames, ports)
            )
        played_on = game.metadata.get("playedOn")
        if played_on is None and online:
            # The netplay scene still identifies the profile without metadata.
            played_on = "network"
        has_ice_climbers = any(player["character"] == SLIPPI_ICE_CLIMBERS
                              for player in game.start["players"])
        retail_camera = (bool(codes) and 0xC206A880 not in codes and (
            (scene == 2 and played_on in REPLAY_PLATFORMS)
            or (scene == 0x0E and played_on == "mainline dolphin")
        ))
        admission = dict(played_on=played_on, codes=codes, allow_legacy_ucf=True,
                         allow_missing_cstick=missing_cstick, allow_missing_game_end=allow_missing_end,
                         allow_vanilla_magnifier=retail_camera,
                         allow_unused_legacy_wobble=not has_ice_climbers)
        issues = capture_issues(game, raw, **admission, finalized_through=finalized_through)
        quit_prefix = (include_finalized_prefixes and "incomplete-history" in issues and
                       player_quit and terminal_bookend and -123 < bookend[1] < bookend[0])
        if quit_prefix:
            # A quit can be written while the last few rollback frames are
            # provisional. Keep the recorded quit and validate the confirmed prefix.
            last_published = int(game.frames.field("id").to_numpy(zero_copy_only=False).max())
            finalized_through = bookend[1]
            issues = capture_issues(game, raw, **admission, finalized_through=finalized_through)
        # Transform can publish uninitialized L-cancel data. The native comparison
        # checks the recorded byte on every frame, including the transform.
        issues = [issue for issue in issues if issue != "uninitialized-transform-lcancel"]
        # An interrupted local recording can lose playedOn while retaining the
        # netplay offscreen and screen-KO hooks in its checked Gecko list.
        missing_platform = (played_on is None and interrupted_envelope and
                            scene == 2 and 0xC206A880 in codes and
                            all(hook in codes for hook in SCREEN_KO_FREEZE_HOOKS))
        # A capture without arithmetic provenance must validate exactly.
        exact_arithmetic_retry = (issues == ["unestablished-arithmetic"] and
                                  (played_on in REPLAY_PLATFORMS or missing_platform))
        if issues and not exact_arithmetic_retry:
            return None, {"status": "unsupported", "reasons": issues}
        if exact_arithmetic_retry:
            relaxed_floats = False
        if missing_platform:
            played_on = "dolphin"
        winner = None
        if missing_end and finalized_end:
            if not repaired_envelope:
                winner = _last_stock_winner(game, bookend[0])
            if winner is None and not include_finalized_prefixes:
                return None, {"status": "unsupported", "reasons": ["missing-game-end"]}
        try:
            whispy = whispy_patch(codes)
            legacy_screen_ko = has_unfrozen_screen_ko(codes) or (retail_camera and scene == 0x0E)
            stadium_monitor_view = (legacy_stadium_monitor_view(codes)
                                    if legacy_screen_ko and game.start["stage"] == 3 else None)
        except ValueError as exc:
            return None, {"status": "unsupported", "reasons": [str(exc)]}
        metadata = dict(game.metadata, playedOn=played_on)
        start = game.start
        starting_stocks = {}
        if has_starting_stock_override(codes):
            frame_ports = game.frames.field("ports")
            stocks = {port: frame_ports.field(port).field("leader").field("post").field("stocks")[0].as_py()
                      for port in ports}
            if (all(count in range(1, 256) for count in stocks.values()) and
                    any(stocks[p["port"]] != p["stocks"] for p in start["players"])):
                starting_stocks = stocks
                start = dict(start, players=[dict(p, stocks=stocks[p["port"]]) for p in start["players"]])
                relaxed_floats = False
        last_frame = game.metadata.get("lastFrame")
        if finalized_through is not None:
            try:
                raw = _trim_last_frame(raw, last_frame, finalized_through)
            except ValueError as exc:
                return None, {"status": "unsupported", "reasons": [str(exc)]}
        stored = b""
        if post_size >= STORED_END - 1:
            stored = expected_stored(raw, None, validation.ROOT,
                                     finalized_through=finalized_through)
    except (BadZipFile, EOFError, OSError, RuntimeError, ValueError) as exc:
        return None, {"status": "error", "error": str(exc)}

    runner = pool.acquire()
    try:
        stadium_transformations = game.start["stage"] == 3 and not stadium_is_frozen(game.start, codes)
        if (stadium_transformations and scene == 0x0E and retail_camera
                and "stadium_transformation" in game.frames.type.names):
            # Playback copies can lack the original freeze code. Their
            # transformation stream still records any active transformation.
            stadium_transformations = len(game.frames.field("stadium_transformation").values) > 0
        options = dict(
            qemu=str(validation.QEMU),
            sysroot=str(validation.SYSROOT),
            binary=str(pool.binary),
            data_dir=str(pool.data_dir),
            timeout=timeout,
            native=True,
            stadium_transformations=stadium_transformations,
            # Playback copies can preserve the pre-cardinals UCF hooks. Their
            # recorded processed axes already contain the original stick input.
            ucf_cardinals_1_0_enabled=not legacy and (
                scene != 0x0E or not codes or 0xC206B460 in codes
            ),
            ucf_shield_sdi_enabled=not legacy,
            ucf_sdi_enabled=not legacy,
            ucf_shield_drop_extended_enabled=not legacy,
            ucf_shield_drop_084_enabled=not legacy,
            runner_stdin=runner.stdin_fd,
            runner_stdout=runner.stdout_fd,
            slippi_patches=slippi_patches(codes, stage_id=game.start["stage"],
                                         allow_unused_legacy_wobble=not has_ice_climbers),
            stored_expected=stored,
            regenerate_slp=b"" if stored and finalized_through is None else raw,
            whispy_dead_fighter_fix=whispy,
            legacy_screen_ko=legacy_screen_ko,
            stadium_monitor_view=stadium_monitor_view,
            retail_camera=retail_camera,
            brawl_offscreen_damage=(scene == 2 and played_on == "network" and 0xC206A880 in codes),
        )
        if finalized_through is not None:
            options["finalized_through"] = finalized_through

        def compare(**profile):
            settings = options | profile

            def run(frames):
                return native.validate_replay(frames, start, metadata, **settings)

            if missing_cstick:
                return CStickRecovery(game.frames, ports).validate(run)
            return run(game.frames), 0

        playback_preload = (scene == 0x0E and stadium_transformations and
                            has_playback_stadium_preload(codes))
        patches = options["slippi_patches"]
        result, recovered_snaps, profile, runner_usable = _validate_replay_profiles(
            compare, game, codes, relaxed_floats=relaxed_floats, stored=bool(stored),
            missing_cstick=missing_cstick, has_ice_climbers=has_ice_climbers,
            played_on=played_on, playback_preload=playback_preload, patches=patches,
            retail_camera=retail_camera, legacy_screen_ko=legacy_screen_ko,
            stadium_monitor_view=stadium_monitor_view,
        )
        if not runner_usable:
            pool.discard(runner)
            runner = None
    except RuntimeError as exc:
        detail = pool.discard(runner)
        runner = None
        return None, {"status": "error", "error": f"{exc}: {detail}" if detail else str(exc)}
    except ValueError as exc:
        loss = re.fullmatch(r"active finalized frame (-?\d+) has no (P[1-4]) pre/post row",
                            str(exc))
        if loss and include_finalized_prefixes and (
            (interrupted_envelope and missing_end)
            or (terminal_bookend and player_quit)
        ):
            frame, port = int(loss[1]), loss[2]
            fighter = game.frames.field("ports").field(port).field("leader")
            ids = game.frames.field("id").to_numpy(zero_copy_only=False)
            present = (fighter.field("pre").is_valid().to_numpy(zero_copy_only=False) |
                       fighter.field("post").is_valid().to_numpy(zero_copy_only=False))
            through = min(frame - 1, bookend[1])
            if through > -123 and not (present & (ids >= frame)).any():
                prefix = _finalized_prefix(raw, through=through)
                if prefix is not raw:
                    if game_end:
                        prefix_end = 15 + int.from_bytes(prefix[11:15], "big")
                        source_end = 15 + int.from_bytes(raw[11:15], "big")
                        try:
                            prefix = _trim_last_frame(prefix[:prefix_end] + raw[source_end:],
                                                      last_frame, through)
                        except ValueError as metadata_error:
                            return None, {"status": "unsupported", "reasons": [str(metadata_error)]}
                    pool.release(runner)
                    runner = None
                    output, report = _regenerate_replay(name, prefix, native, pool, timeout,
                                                        False, include_finalized_prefixes)
                    if output is not None:
                        report.pop("winner", None)
                        report.update(repaired_envelope=True, complete=False, finalized_through=through,
                                      discarded_tail_frames=int(ids.max()) - through)
                        return output, report
        return None, {"status": "unsupported", "reasons": [str(exc)]}
    finally:
        if runner is not None:
            pool.release(runner)
    if not result["pass"]:
        if exact_arithmetic_retry:
            return None, {"status": "unsupported", "reasons": ["unestablished-arithmetic"],
                          "details": result["details"][:1]}
        return None, {
            "status": "diverged",
            "first_mismatch_frame": result["first_mismatch_frame"],
            "details": result["details"][:1],
            "frames": result["frames"],
        }
    report = {
        "status": "already_recorded" if stored else "regenerated",
        "frames": result["frames"],
        "version": game.start["slippi"]["version"],
    }
    if stage_event_version_normalized:
        report["source_version"] = [3, 17, 0]
    elif legacy_netplay_version_normalized:
        report["source_version"] = [3, 6, 0]
    if retail_camera:
        report["retail_camera"] = True
    if profile.get("projected_magnifier_visibility"):
        report["magnifier_visibility"] = "projected"
    if profile.get("jit_arithmetic"):
        report["jit_arithmetic"] = "split-fma"
    if profile.get("fnmsubs_profile") is not None:
        report["fnmsubs_profile"] = profile["fnmsubs_profile"]
    if legacy_screen_ko or profile.get("legacy_screen_ko"):
        report["legacy_screen_ko"] = True
    monitor = profile.get("stadium_monitor_view", stadium_monitor_view)
    if monitor is not None:
        report["stadium_monitor_view"] = monitor
    if profile.get("frame_start_rng"):
        report["rng_profile"] = "frame-start"
    elif profile.get("stock_share_rng"):
        report["rng_profile"] = "stock-share"
    elif profile.get("recorded_leader_rng"):
        report["rng_profile"] = "leader-pre-frame"
    if profile.get("recorded_follower_inputs"):
        report["recorded_follower_inputs"] = True
    if profile.get("recorded_leader_inputs") or profile.get("recorded_leader_rng"):
        report["recorded_leader_inputs"] = True
    selected_patches = profile.get("slippi_patches", patches)
    if patches & ~selected_patches & PATCH_FD_BACKGROUND_FROZEN:
        report["fd_background_profile"] = "animated"
    if selected_patches & ~patches & PATCH_STADIUM_PRELOAD:
        report["stadium_preload"] = True
    if missing_cstick:
        report["reconstructed_cstick_snaps"] = recovered_snaps
    if len(endings) > 1:
        report["discarded_duplicate_game_ends"] = len(endings) - 1
    if repaired_envelope:
        report["repaired_envelope"] = True
    if missing_platform:
        report["played_on_missing"] = True
    if starting_stocks:
        report["starting_stocks"] = starting_stocks
    if quit_prefix:
        report["complete"] = False
    if game.end is None:
        report["game_end"] = "missing"
        if winner is not None:
            report["winner"] = winner
        else:
            report["complete"] = False
    if finalized_through is not None:
        report["finalized_through"] = finalized_through
        report["discarded_tail_frames"] = last_published - finalized_through
    if result["tolerated_values"]:
        report["status"] = "regenerated_with_tolerance"
        report["tolerated_values"] = result["tolerated_values"]
        for field in ("tolerated_laser_angles", "tolerated_shadow_ball_angles",
                      "tolerated_needle_anchors", "tolerated_cape_states"):
            if result[field]:
                report[field] = result[field]
    output = raw if stored and finalized_through is None else result["regenerated_slp"]
    return (name, output), report


def _selected_members(archive, start, stop):
    members = (member for member in archive.infolist()
               if not member.is_dir() and member.filename.lower().endswith(REPLAY_SUFFIXES))
    return itertools.islice(members, start, stop)


def _process_members(archive, start, stop, workers, cores, settings):
    (binary, data_dir, timeout, relaxed_floats, include_finalized_prefixes, compression_level,
     stamp_version) = settings
    native = validation.load_native()
    members = _selected_members(archive, start, stop)
    with validation._NativeRunnerPool(workers, cores, binary=binary, data_dir=data_dir) as pool, \
            concurrent.futures.ThreadPoolExecutor(max_workers=workers) as executor:
        def process(member):
            replay, report = _regenerate_member(
                archive, member, native, pool, timeout, relaxed_floats,
                include_finalized_prefixes,
            )
            if replay is None:
                return None, b"", report
            name, raw = replay
            if stamp_version:
                raw, source = _stamp_stored_state_version(raw)
                if source is not None:
                    report.setdefault("source_version", list(source))
                    report["version"] = list(STORED_STATE_VERSION)
            info, compressed = deflate_member(name, raw, compression_level)
            return info, compressed, report

        jobs = {executor.submit(process, member): member.filename
                for member in itertools.islice(members, 2 * workers)}
        while jobs:
            ready, _ = concurrent.futures.wait(jobs, return_when=concurrent.futures.FIRST_COMPLETED)
            for future in ready:
                name = jobs.pop(future)
                yield name, *future.result()
                member = next(members, None)
                if member is not None:
                    jobs[executor.submit(process, member)] = member.filename


def _archive_identity(archive):
    info = os.fstat(archive.fp.fileno())
    return info.st_dev, info.st_ino, info.st_size, info.st_mtime_ns


def _send_members(connection, source, identity, start, stop, workers, cores, settings):
    with connection, ZipFile(source) as archive, closing(
        _process_members(archive, start, stop, workers, cores, settings)
    ) as results:
        if _archive_identity(archive) != identity:
            raise RuntimeError("source archive changed while starting replay workers")
        for name, info, compressed, report in results:
            connection.send((name, info, report))
            if info is not None:
                connection.send_bytes(compressed)


def _parallel_members(source, identity, start, count, workers, cores, settings):
    # Each process has its own Python interpreter and ZIP reader. The output
    # receives bounded streams of compressed members through the pipes.
    context = multiprocessing.get_context("spawn")
    readers = {}
    try:
        for index in range(0, workers, WORKERS_PER_PROCESS):
            end = min(index + WORKERS_PER_PROCESS, workers)
            first = start + count * index // workers
            stop = start + count * end // workers
            reader, writer = context.Pipe(duplex=False)
            with writer:
                process = context.Process(
                    target=_send_members,
                    args=(writer, source, identity, first, stop, end - index, cores[index:end], settings),
                )
                try:
                    process.start()
                except BaseException:
                    reader.close()
                    raise
            readers[reader] = process

        while readers:
            for reader in wait(readers):
                try:
                    name, info, report = reader.recv()
                except EOFError:
                    process = readers.pop(reader)
                    reader.close()
                    process.join()
                    exitcode = process.exitcode
                    process.close()
                    if exitcode:
                        raise RuntimeError(f"replay worker process exited with status {exitcode}")
                    continue
                compressed = reader.recv_bytes() if info is not None else b""
                yield name, info, compressed, report
    finally:
        for reader in readers:
            reader.close()
        for process in readers.values():
            process.join(timeout=1)
            if process.is_alive():
                process.terminate()
                process.join()
            process.close()


def regenerate_zip(
    source: Path, destination: Path, *, workers: int, cores: tuple[int, ...],
    start: int = 0, limit: int | None = None, timeout: float = 60, relaxed_floats: bool = True,
    include_finalized_prefixes: bool = True, compression_level: int = DEFAULT_COMPRESSION_LEVEL,
    binary: Path | None = None, stamp_version: bool = False,
) -> dict:
    if source.resolve() == destination.resolve() or destination.exists():
        raise FileExistsError(destination)
    data_dir = validation.game_data_dir()
    started = time.monotonic()
    with ZipFile(source) as archive, tempfile.NamedTemporaryFile(
        dir=destination.parent, suffix=".zip"
    ) as pending, tempfile.TemporaryFile() as manifest:
        identity = _archive_identity(archive)
        stop = None if limit is None else start + limit
        count = sum(1 for _ in _selected_members(archive, start, stop))
        if not count:
            raise ValueError("no replay members in the selected archive range")
        workers = min(workers, count)
        settings = (binary, data_dir, timeout, relaxed_floats, include_finalized_prefixes, compression_level,
                    stamp_version)
        results = (_process_members(archive, start, start + count, workers, cores[:workers], settings)
                   if workers <= WORKERS_PER_PROCESS else
                   _parallel_members(source, identity, start, count, workers, cores, settings))
        counts: dict[str, int] = {}
        frames = 0
        output_names: set[str] = set()
        with closing(results), DeflateZipFile(
            pending.name, mode="w", compression=ZIP_DEFLATED, compresslevel=compression_level
        ) as output:
            for done, (member, info, compressed, report) in enumerate(results, 1):
                if info is not None:
                    name = info.filename
                    if name in output_names:
                        report = {"status": "error", "error": f"duplicate output member {name}"}
                    else:
                        output.write_deflated(info, compressed)
                        output_names.add(name)
                status = report["status"]
                counts[status] = counts.get(status, 0) + 1
                frames += report.get("frames", 0)
                report["member"] = member
                manifest.write((json.dumps(report) + "\n").encode())
                if done % 100 == 0:
                    print(f"{done} replays {counts}", file=sys.stderr, flush=True)
            if sum(counts.values()) != count:
                raise RuntimeError("replay workers did not return every selected member")
            manifest.seek(0)
            with output.open("regeneration.jsonl", "w") as dest:
                shutil.copyfileobj(manifest, dest)
        # Publish only a complete archive and preserve an existing destination.
        if _archive_identity(archive) != identity:
            raise RuntimeError("source archive changed during replay regeneration")
        os.link(pending.name, destination)
    return {
        "outcomes": counts,
        "compared_frames": frames,
        "seconds": round(time.monotonic() - started, 3),
        "output_bytes": destination.stat().st_size,
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path, help="ZIP archive containing Slippi replays")
    parser.add_argument("-o", "--output", type=Path,
                        help="output ZIP (default: ARCHIVE.regenerated.zip next to the input)")
    parser.add_argument("--start", type=int, default=0, help="skip this many replay members")
    parser.add_argument("--limit", type=int, help="maximum replay members to process")
    parser.add_argument("--workers", type=int, help="number of simulation workers (default: up to 16)")
    parser.add_argument("--cores", help="comma-separated logical CPUs, one per native worker (Linux)")
    parser.add_argument("--timeout", type=float, default=60, help="timeout per simulation in seconds")
    parser.add_argument("--compression-level", type=int, choices=range(1, 10),
                        default=DEFAULT_COMPRESSION_LEVEL, metavar="LEVEL",
                        help="ZIP Deflate compression level from 1 to 9 (default: %(default)s)")
    parser.add_argument("--strict-exactness", action="store_true",
                        help="require exact matches for all compared fields")
    parser.add_argument("--complete-only", action="store_true",
                        help="skip incomplete recordings")
    parser.add_argument("--stamp-version", action="store_true",
                        help="label backfilled 3.18 and 3.19 replays 3.20.0 so readers see the stored state")
    parser.add_argument("--no-build", action="store_true", help="reuse the native runner and validator")
    args = parser.parse_args()
    available_cpus = os.sched_getaffinity(0) if hasattr(os, "sched_getaffinity") else None
    cores = ()
    if args.cores:
        try:
            cores = tuple(int(core) for core in args.cores.split(","))
        except ValueError:
            parser.error("--cores must be comma-separated CPU numbers")
        if (available_cpus is None or not shutil.which("taskset") or
                len(set(cores)) != len(cores) or not set(cores) <= available_cpus):
            parser.error("--cores requires distinct available Linux CPU numbers and taskset")
        if args.workers is not None and args.workers != len(cores):
            parser.error("--workers must equal the number of pinned cores")
    cpu_count = len(available_cpus) if available_cpus is not None else os.cpu_count() or 1
    workers = args.workers if args.workers is not None else len(cores) or min(16, cpu_count)
    if workers < 1 or args.start < 0 or (args.limit is not None and args.limit < 1) or args.timeout <= 0:
        parser.error("workers, limit and timeout must be positive and start must be non-negative")
    destination = args.output or args.archive.with_suffix(".regenerated.zip")
    if not args.no_build:
        validation.build_validation(backend="native-release")
    binary = (validation.NATIVE_BINARY if "MSL_CORE_NATIVE_BINARY" in os.environ else
              validation.NATIVE_RELEASE_BINARY)
    summary = regenerate_zip(args.archive, destination, workers=workers, cores=cores,
                             start=args.start, limit=args.limit, timeout=args.timeout,
                             relaxed_floats=not args.strict_exactness,
                             include_finalized_prefixes=not args.complete_only,
                             compression_level=args.compression_level, binary=binary,
                             stamp_version=args.stamp_version)
    print(json.dumps(summary))
    return int(summary["outcomes"].get("error", 0) != 0)


if __name__ == "__main__":
    sys.exit(main())
