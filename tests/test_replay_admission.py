from __future__ import annotations

import copy
import json
from pathlib import Path
from types import SimpleNamespace

import numpy as np
import pytest
from peppi_py import _read_slippi

from tools.validation import admission, validate_replay
from tools.validation.slpz import replay_path_for_peppi
from tools.validation.suite_io import load_suite

ROOT = Path(__file__).resolve().parents[1]
VALID = "replays/validation/aggregate_recent/PutridJoyousOryx.slpz"


def read_game(name):
    with replay_path_for_peppi(ROOT / name) as path:
        original = _read_slippi(str(path), False)
        game = SimpleNamespace(frames=original.frames, start=copy.deepcopy(original.start),
                               metadata=dict(original.metadata), end=original.end)
        return game, path.read_bytes()


@pytest.fixture
def properties_only(monkeypatch):
    # Exercise the rule, not the saved exclusion identity for the same fixture.
    monkeypatch.setattr(admission, "evidence", lambda: {"excluded": []})


def test_exact_recording_is_admissible():
    game, raw = read_game(VALID)
    assert admission.capture_issues(game, raw) == []


def test_team_attack_off_is_admissible(properties_only):
    game, raw = read_game("replays/validation/doubles_recent/Game_20260704T205449.slpz")
    assert game.start["is_teams"]
    assert game.start["bitfield"][1] == 1
    game.start["bitfield"][1] = 0
    assert admission.capture_issues(game, raw) == []


def test_cpu_can_omit_controller_fix(properties_only):
    game, raw = read_game(VALID)
    player = game.start["players"][1]
    player["ucf"] = {"dash_back": None, "shield_drop": None}
    assert "unsupported-settings" in admission.capture_issues(game, raw)
    player.update(type="Cpu", cpu_level=5)
    assert admission.capture_issues(game, raw) == []


def test_legacy_final_destination_team_spawn_table():
    _, raw = read_game(VALID)
    codes = admission.gecko_codes(raw)
    address = 0xC216E510
    hook = codes[address]
    table = admission.LEGACY_FD_SPAWN_TABLE
    current = table[:40] + table[48:56] + table[40:48] + table[64:72] + table[56:64] + table[72:]
    assert current in hook
    assert not admission.slippi_patches(codes) & admission.PATCH_LEGACY_FD_TEAM_SPAWNS
    codes[address] = hook.replace(current, table)
    assert admission.slippi_patches(codes) & admission.PATCH_LEGACY_FD_TEAM_SPAWNS


def test_stadium_preload_hook_is_scoped_to_stadium():
    codes = {0xC21D45EC: b"\xc2\x1d\x45\xec"}
    assert not admission.slippi_patches(codes, stage_id=32) & admission.PATCH_STADIUM_PRELOAD
    with pytest.raises(ValueError, match="unsupported-stadium-preload-patch"):
        admission.slippi_patches(codes, stage_id=3)


@pytest.mark.parametrize("address,patch,reason", [
    (0xC216E774,
     "c216e7740000000738600002987f000b4800001d7c8802a680640000907f002080640004"
     "907f0024480000104e800021ffffffffffffffffc022a8c84bb0640c", "custom-item-spawns"),
    (0xC216E750,
     "c216e7500000000c3e20804882319d305631443e2c110202418200388a2dafa02c110000"
     "4182003c2c110001418200343e20804882319d305631443e2c110208418200102c11010e"
     "41820008480000143a4000023e8080486294053b9a5400003c8080174bb04820", "custom-item-spawns"),
    (0xC216E750,
     "c216e750000000087c741b783abf00603ac000001ef600247c75ba143d80801b618c9060"
     "7d8903a64e8004212c1600034182000c3ad600014bffffdc7e83a3783c8080174bb04278", "giant-mode"),
])
def test_vs_override_applies_after_game_start(properties_only, address, patch, reason):
    game, raw = read_game(VALID)
    codes = admission.gecko_codes(raw)
    codes[address] = bytes.fromhex(patch)
    assert game.start["item_spawn_frequency"] == -1
    assert admission.capture_issues(game, raw, codes=codes) == [reason]


def test_custom_samus_charge_requires_samus(properties_only):
    game, raw = read_game(VALID)
    assert all(player["character"] != 16 for player in game.start["players"])
    codes = admission.gecko_codes(raw)
    codes[0x04128660] = bytes.fromhex("0412866081e4009c")
    codes[0x04128664] = bytes.fromhex("0412866491e32230")
    assert admission.capture_issues(game, raw, codes=codes) == []
    game.start["players"][0]["character"] = 16
    assert admission.capture_issues(game, raw, codes=codes) == ["custom-samus-charge"]


@pytest.mark.parametrize("name,reason", [
    ("replays/validation/aggregate_recent/HungryImportantSnake.slpz", "vanilla-magnifier"),
    ("replays/validation/marios/64303_master-platinum-f57bf677ef721a6e844c0398.slpz", "missing-recorded-inputs"),
    ("replays/validation/aggregate_recent/Game_20260514T181413.slpz", "incomplete-history"),
])
def test_capture_rules_apply_independently_of_exclusion_identity(properties_only, name, reason):
    game, raw = read_game(name)
    assert reason in admission.capture_issues(game, raw)


def test_legacy_cstick_requires_explicit_admission(properties_only):
    game, raw = read_game("replays/validation/marios/64303_master-platinum-f57bf677ef721a6e844c0398.slpz")
    codes = admission.gecko_codes(raw)
    assert admission.has_ucf_084_cardinals(codes)
    assert "missing-recorded-inputs" in admission.capture_issues(game, raw, codes=codes)
    assert "missing-recorded-inputs" not in admission.capture_issues(
        game, raw, codes=codes, allow_missing_cstick=True
    )
    patch = bytearray(codes[0xC206B460])
    patch[12] ^= 1
    codes[0xC206B460] = bytes(patch)
    assert admission.has_ucf_084_cardinals(codes)
    patch[60] ^= 1
    codes[0xC206B460] = bytes(patch)
    assert not admission.has_ucf_084_cardinals(codes)


def test_recorded_interrupt_reset_and_l_cancel_flash():
    reset = bytes.fromhex("c206977400000003981a2218881a22183880000050803e30981a22184b9fe38c")
    flash = bytes.fromhex(
        "c208d698000000087c0500004080001cc06600e8ec611824fc60181ed861002880e1002c48000010"
        "fc60081ed861002880e1002c8103002c90e823407c050000600000004ba222d0"
    )
    codes = {0xC2069774: reset, 0xC208D698: flash}
    mask = admission.PATCH_RESET_INTERRUPT | admission.PATCH_L_CANCEL_FLASH
    assert admission.slippi_patches({}) & mask == 0
    assert admission.slippi_patches(codes) & mask == mask
    codes[0xC2069774] = reset[:8] + b"\x00" + reset[9:]
    with pytest.raises(ValueError, match="unsupported-interrupt-reset-patch"):
        admission.slippi_patches(codes)


@pytest.mark.parametrize("replay,has_residue", [
    ("sheik/PaleMajorEchidna.slpz", False),
    ("bowser/MildMurkyNewt.slpz", True),
])
def test_chain_audio_residue_does_not_exclude_a_capture(replay, has_residue):
    game, raw = read_game("replays/validation/" + replay)
    items = game.frames.field("item").values
    selected = ((items.field("type").to_numpy() == 97) &
                (items.field("state").to_numpy() < 3))
    assert np.any(selected)
    assert bool(np.any(items.field("misc").field("3").to_numpy()[selected] != 0)) == has_residue
    assert admission.capture_issues(game, raw) == []


def test_zero_transform_lcancel_is_still_uninitialized(properties_only):
    game, raw = read_game("replays/validation/ness/2025-11_Game_20251124T141214.slpz")
    found = False
    ports = game.frames.field("ports")
    for port in ports.type.names:
        post = ports.field(port).field("leader").field("post")
        chars = post.field("character").to_pylist()
        initial = next(c for c in chars if c is not None)
        changes = [i for i, c in enumerate(chars) if c in (7, 19) and c != initial]
        if initial in (7, 19) and changes:
            assert post.field("l_cancel")[changes[0]].as_py() == 0
            found = True
    assert found
    assert "uninitialized-transform-lcancel" in admission.capture_issues(game, raw)


def test_legacy_stadium_patch_establishes_frozen_play(properties_only, monkeypatch):
    game, raw = read_game("replays/validation/peach/ScaryFrankPorcupine.slpz")
    assert game.start["stage"] == 3 and game.start["is_frozen_ps"] is False
    assert admission.stadium_is_frozen(game.start, admission.gecko_codes(raw))
    codes = admission.gecko_codes(raw)
    del codes[0xC21D4578]
    monkeypatch.setattr(admission, "gecko_codes", lambda _raw: codes)
    assert not admission.stadium_is_frozen(game.start, admission.gecko_codes(raw))


def test_unreviewed_offscreen_body_is_rejected(properties_only, monkeypatch):
    game, raw = read_game(VALID)
    codes = admission.gecko_codes(raw)
    patch = bytearray(codes[0xC206A880])
    patch[40] ^= 1
    codes[0xC206A880] = bytes(patch)
    monkeypatch.setattr(admission, "gecko_codes", lambda _raw: codes)
    assert "unreviewed-offscreen-patch" in admission.capture_issues(game, raw)


def test_fast_fall_effect_uses_the_recorded_patch():
    address = 0xC207D5A0
    patch = bytes.fromhex(
        "c207d5a00000000e7f83e378388003f338a0000338c0000038e000003821ff94"
        "3901002039210014801f002c2c0000004181000c3c004100480000083c00c100"
        "900100203800000090010014900100189001001c90010024900100283dc08009"
        "61cef8347dc903a64e8004213821006c386000014ba130e8"
    )
    flag = admission.PATCH_FAST_FALL_EFFECT
    assert not admission.slippi_patches({}) & flag
    assert admission.slippi_patches({address: patch}) & flag
    with pytest.raises(ValueError, match="unsupported-fast-fall-effect-patch"):
        admission.slippi_patches({address: patch[:16] + b"\0" + patch[17:]})


def test_freeze_glitch_fix_uses_the_recorded_nop():
    address = 0x041239A8
    flag = admission.PATCH_FREEZE_GLITCH_FIX
    assert not admission.slippi_patches({}) & flag
    assert admission.slippi_patches({address: bytes.fromhex("041239a860000000")}) & flag
    # The retail store is not the fix.
    assert not admission.slippi_patches({address: bytes.fromhex("041239a8901f1a5c")}) & flag


def test_stadium_monitor_requires_all_three_patch_instructions():
    codes = {
        0x041D2AC0: bytes.fromhex("041d2ac038a00000"),
        0x041D2AC8: bytes.fromhex("041d2ac838800000"),
        0x041D2B98: bytes.fromhex("041d2b9848000018"),
    }
    flag = admission.PATCH_STADIUM_MONITOR
    assert not admission.slippi_patches({}) & flag
    assert admission.slippi_patches(codes) & flag
    del codes[0x041D2B98]
    with pytest.raises(ValueError, match="unsupported-stadium-monitor-patch"):
        admission.slippi_patches(codes)


@pytest.mark.parametrize("key,value", [("is_pal", True), ("item_spawn_frequency", 1),
                                        ("damage_ratio", float("nan")), ("is_raining_bombs", True)])
def test_unsupported_settings_are_rejected(properties_only, key, value):
    game, raw = read_game(VALID)
    game.start[key] = value
    assert "unsupported-settings" in admission.capture_issues(game, raw)


def test_missing_seed_and_frame_gap_are_rejected(properties_only):
    game, raw = read_game(VALID)
    frames = game.frames
    game.frames = frames.slice(1)
    assert "incomplete-history" in admission.capture_issues(game, raw)
    game.frames = frames.filter(np.arange(len(frames)) != 100)
    assert "incomplete-history" in admission.capture_issues(game, raw)


def test_known_unestablished_arithmetic_cannot_be_renamed(tmp_path):
    game, raw = read_game("replays/validation/aggregate_recent/PositiveRevolvingHyena.slpz")
    path = tmp_path / "renamed.slp"
    path.write_bytes(raw)
    with pytest.raises(ValueError, match="unestablished-arithmetic"):
        admission.require_admissible(game, path)


def test_unreviewed_arithmetic_override_is_rejected(properties_only):
    game, raw = read_game(VALID)
    assert "unestablished-arithmetic" in admission.capture_issues(game, raw, fnmsubs_profile="retail")


def test_unreviewed_host_arithmetic_is_rejected(properties_only):
    game, raw = read_game(VALID)
    assert admission.capture_issues(game, raw, jit_arithmetic="fma") == []
    assert "unestablished-arithmetic" in admission.capture_issues(
        game, raw, jit_arithmetic="split-fma")


def test_excluded_captures_are_absent_from_every_suite():
    excluded = {r["replay"] for r in admission.evidence()["excluded"]}
    for path in (ROOT / "replays/suites").glob("*.json"):
        data = json.loads(path.read_text())
        assert not excluded.intersection(r["replay"] for r in data.get("replays", []))
    aggregate = load_suite(ROOT / "replays/suites/melee_core_aggregate.json")
    pairs = {(c, r.stage_id) for r in aggregate.replays for c in r.characters.values()}
    expected = {(c, stage) for c, stages in admission.evidence()["minimum_coverage"].items()
                for stage in stages}
    assert len(expected) == 148
    assert expected <= pairs
    for entry in admission.evidence()["coverage_replacements"]:
        assert tuple(entry["replaces_pair"]) in pairs
        selected = next(r for r in aggregate.replays if r.replay == entry["replay"])
        game, _ = read_game(entry["replay"])
        # Replay Game Start uses CSS IDs; post rows use internal fighter IDs.
        internal = {5: "Bowser", 21: "Dr. Mario", 24: "Game & Watch", 17: "Luigi",
                    16: "Mewtwo", 23: "Pichu", 18: "Marth", 13: "Samus",
                    22: "Falco", 14: "Yoshi", 1: "Fox", 19: "Zelda"}
        for port, label in selected.characters.items():
            post = game.frames.field("ports").field("P" + port).field("leader").field("post")
            assert internal[post.field("character")[0].as_py()] == label


@pytest.mark.parametrize("arguments", [["--diagnostic"], ["--frames", "10"],
                                       ["--diagnostic-signed-zero-equal"]])
def test_suite_cannot_bypass_strict_admission(monkeypatch, capsys, arguments):
    monkeypatch.setattr("sys.argv", ["validate_replay", "--suite", "unused.json", *arguments])
    with pytest.raises(SystemExit):
        validate_replay.main()
    assert "suite acceptance requires complete strict admitted replays" in capsys.readouterr().err


@pytest.mark.parametrize("method", ["Game", "NoContest"])
def test_supported_rule_values_do_not_become_capture_bans(properties_only, method):
    game, raw = read_game(VALID)
    game.start["damage_ratio"] = 1.2
    game.start["timer"] = 900
    game.end = {"method": method, "lras_initiator": game.start["players"][0]["port"]}
    for index, player in enumerate(game.start["players"]):
        player["stocks"] = 2 + index
        player["damage_start"] = 108 * index
        player["handicap"] = 8
    assert "unsupported-settings" not in admission.capture_issues(game, raw)

    game.start["players"][-1]["damage_start"] = 256
    assert "unsupported-settings" in admission.capture_issues(game, raw)


@pytest.mark.parametrize("timer,method", [(900, "Time"), (1, "Game"), (900, "NoContest")])
def test_custom_timer_requires_an_independent_end_before_expiry(properties_only, timer, method):
    game, raw = read_game(VALID)
    game.start["timer"] = timer
    game.end = {"method": method}
    assert "unsupported-settings" in admission.capture_issues(game, raw)


@pytest.mark.parametrize("scene", [2, 8, 14])
def test_custom_timeout_requires_the_clock_expiry_frame(properties_only, scene):
    game, raw = read_game(VALID)
    game.start["scene"] = {"major": scene}
    game.start["timer"] = 30
    game.end = {"method": "Time"}
    game.metadata.pop("lastFrame", None)
    ids = game.frames.field("id").to_numpy()
    frames = game.frames
    game.frames = frames.slice(0, int(np.flatnonzero(ids == 1800)[-1]) + 1)
    assert admission.capture_issues(game, raw) == []

    game.frames = frames.slice(0, int(np.flatnonzero(ids == 1799)[-1]) + 1)
    assert "unsupported-settings" in admission.capture_issues(game, raw)
