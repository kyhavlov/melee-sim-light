from __future__ import annotations

from pathlib import Path

import numpy as np
import pytest

import melee_sim as msl
from melee_sim import dtypes


ROOT = Path(__file__).resolve().parents[1]


def test_envbatch_constructs_three_and_four_player_teams(monkeypatch) -> None:
    monkeypatch.setenv("MSL_DATA_DIR", str(ROOT / "data"))
    for count in (3, 4):
        with msl.EnvBatch(batch_size=2, length=4, num_players=count) as env:
            for character in msl.Character:
                env.configure_matches([msl.MatchConfig(
                    players=tuple(msl.PlayerConfig(character, team_id=t, start_percent=p)
                                  for t, p in zip((0, 1, 1, 0)[:count], (0, 37, 100, 62))),
                    stocks=1, is_teams=True)] * 2)
                env.reset_all()
                assert np.all(env.current_frame["num_players"] == count)
                assert np.all(env.current_frame["slots"]["present"].sum(axis=1) == count)
                for row in env.current_frame:
                    slots = row['slots'][row['slots']['present'] != 0]
                    slots = slots[np.argsort(slots['source_player'])]
                    np.testing.assert_array_equal(slots['percent'], (0, 37, 100, 62)[:count])
                    np.testing.assert_array_equal(slots['stocks'], 1)
                env.step()
                assert np.all(env.current_frame["frame_id"] == -122)


@pytest.mark.parametrize("viewpoint", range(4))
def test_followers_pair_with_their_leaders_in_teams(monkeypatch, viewpoint: int) -> None:
    monkeypatch.setenv("MSL_DATA_DIR", str(ROOT / "data"))
    ics, fox = msl.Character.ICE_CLIMBERS, msl.Character.FOX
    with msl.EnvBatch(batch_size=1, length=4, num_players=4) as env:
        env.configure_matches([msl.MatchConfig(
            players=tuple(msl.PlayerConfig(c, team_id=t)
                          for c, t in ((ics, 0), (fox, 0), (ics, 1), (fox, 1))),
            is_teams=True, viewpoint_player=viewpoint)])
        env.reset_all()
        row = env.current_frame[0]
        assert row["slots"][0]["source_player"] == viewpoint
        assert sorted(row["slots"]["team_relation"]) == [0, 1, 2, 2]
        for slot, follower in zip(row["slots"], row["followers"]):
            if slot["char_id"] == ics:
                # Nana's own fighter kind; the rest is her leader's.
                assert (follower["present"], follower["char_id"]) == (1, 11)
                for field in ("source_player", "team_relation", "team_id", "stocks"):
                    assert follower[field] == slot[field], field
            else:
                assert not follower.tobytes().strip(b"\0")


@pytest.mark.parametrize("allow_wobbling", [None, True])
def test_squall_hammer_during_nana_pummel_releases_hitlag(monkeypatch, allow_wobbling) -> None:
    monkeypatch.setenv("MSL_DATA_DIR", str(ROOT / "data"))
    with msl.EnvBatch(batch_size=1, length=224) as env:
        env.configure_matches([msl.MatchConfig(
            players=(msl.PlayerConfig(msl.Character.ICE_CLIMBERS),
                     msl.PlayerConfig(msl.Character.MEWTWO)),
            seed=1, allow_wobbling=allow_wobbling)])
        env.reset_all()
        # Popo jumps over Mewtwo, who grabs the trailing Nana and pummels.
        pads = env.controller_action_view["players"][:, 0]
        pads["main_stick_x"][125:198, 0] = 1.0
        pads["buttons"]["X"][192:200, 0] = True
        pads["buttons"]["Z"][195, 1] = True
        pads["buttons"]["A"][206, 1] = True
        # Popo starts aerial side-B while Nana is still in hitlag.
        pads["main_stick_x"][220, 0] = 0.0
        pads["buttons"]["B"][220, 0] = True
        for _ in range(223):
            env.step()
        row = env.current_frame[0]
        assert tuple(row["slots"]["action_id"][:2]) == (345, 217)
        assert row["followers"][0]["hitlag"] == 1
        assert row["slots"][1]["action_frame"] == 11
        env.step()
        row = env.current_frame[0]
        assert row["followers"][0]["hitlag"] == 0
        assert row["slots"][1]["action_frame"] == 12


def _nothing_stored(stored) -> bool:
    return not stored.tobytes().strip(b"\0")


@pytest.mark.parametrize("viewpoint", range(4))
def test_stored_charges_stay_with_their_players_in_teams(monkeypatch, viewpoint: int) -> None:
    monkeypatch.setenv("MSL_DATA_DIR", str(ROOT / "data"))
    dk, fox, sheik, samus = (msl.Character.DONKEY_KONG, msl.Character.FOX,
                             msl.Character.SHEIK, msl.Character.SAMUS)
    # A full Giant Punch, no charge, six needles, a full Charge Shot.
    full = {dk: 10, fox: 0, sheik: 6, samus: 7}
    with msl.EnvBatch(batch_size=1, length=64, num_players=4) as env:
        env.configure_matches([msl.MatchConfig(
            players=tuple(msl.PlayerConfig(c, team_id=t)
                          for c, t in ((dk, 0), (fox, 0), (sheik, 1), (samus, 1))),
            is_teams=True, viewpoint_player=viewpoint)])
        env.reset_all()
        assert _nothing_stored(env.current_frame["slots"]["stored"])
        for tick in range(700):
            if env.t == env.length:
                env.reset_cursor()
            pressed = env.controller_action_view[env.t]["players"]["buttons"]["B"]
            pressed[:] = 0
            # Donkey Kong and Samus start the move and it charges by itself;
            # Sheik holds the button. Fox stands still.
            pressed[0, 0] = pressed[0, 3] = tick == 150
            pressed[0, 2] = tick >= 150
            env.step()
            row = env.current_frame[0]
            order = row["slots"]["source_player"]
            assert sorted(order) == [0, 1, 2, 3] and order[0] == viewpoint
            charges = dict(zip(row["slots"]["char_id"], row["slots"]["stored"]["charge"]))
            assert np.all(row["slots"]["stored"]["character_byte"] == 0)
            assert all(charges[c] <= full[c] for c in full), (tick, charges)
        assert charges == full
        # A reset clears them; the restored match publishes them again.
        published = env.current_frame.copy()
        snapshot = env.save(0)
        env.reset_matches([0])
        assert _nothing_stored(env.current_frame["slots"]["stored"])
        env.restore(0, snapshot)
        env.observe()
        np.testing.assert_array_equal(env.current_frame["slots"]["stored"], published["slots"]["stored"])


def test_oil_panic_stores_the_caught_damage_beside_the_count(monkeypatch) -> None:
    monkeypatch.setenv("MSL_DATA_DIR", str(ROOT / "data"))
    with msl.EnvBatch(batch_size=1, length=64) as env:
        env.configure_matches([msl.MatchConfig(
            players=(msl.PlayerConfig(msl.Character.GAMEWATCH),
                     msl.PlayerConfig(msl.Character.FALCO)),
            viewpoint_player=1)])
        env.reset_all()
        for tick in range(900):
            if env.t == env.length:
                env.reset_cursor()
            action = env.controller_action_view[env.t]["players"]
            # The bucket held out; Falco fires a laser into it now and then.
            action["main_stick_y"][0, 0] = 0.0 if tick >= 150 else 0.5
            action["buttons"]["B"][0, 0] = tick >= 150
            action["buttons"]["B"][0, 1] = tick >= 200 and tick % 60 < 2
            env.step()
            row = env.current_frame[0]
            assert tuple(row["slots"]["source_player"][:2]) == (1, 0)
            bucket = row["slots"][1]["stored"]
            # Each of Falco's lasers would have dealt 3.
            assert bucket["character_value_bits"].view("<i4") == 3 * bucket["charge"], tick
            if bucket["charge"] == 3:
                break
        else:
            pytest.fail("the bucket never filled")
        assert _nothing_stored(row["slots"][0]["stored"])


def test_judge_history_is_packed_in_one_byte(monkeypatch) -> None:
    monkeypatch.setenv("MSL_DATA_DIR", str(ROOT / "data"))
    with msl.EnvBatch(batch_size=1, length=64) as env:
        env.configure_matches([msl.MatchConfig(
            players=(msl.PlayerConfig(msl.Character.GAMEWATCH),
                     msl.PlayerConfig(msl.Character.FOX)),
            viewpoint_player=1)])
        env.reset_all()
        for tick in range(201):
            if env.t == env.length:
                env.reset_cursor()
            action = env.controller_action_view[env.t]["players"]
            action["main_stick_x"][0, 0] = 1.0 if tick == 200 else 0.5
            action["buttons"]["B"][0, 0] = tick == 200
            env.step()
            judge = int(env.current_frame[0]["slots"][1]["stored"]["character_byte"])
            if tick < 200:
                assert judge == 1
        assert judge >> 4 == 1
        assert 2 <= (judge & 15) <= 8


@pytest.mark.parametrize("viewpoint", range(4))
def test_spent_bits_stay_with_their_players_in_teams(monkeypatch, viewpoint: int) -> None:
    monkeypatch.setenv("MSL_DATA_DIR", str(ROOT / "data"))
    peach, marth, mario, luigi = (msl.Character.PEACH, msl.Character.MARTH,
                                  msl.Character.MARIO, msl.Character.LUIGI)
    # Side special lift, down special lift, float.
    side, down, floated = 2, 4, 8
    with msl.EnvBatch(batch_size=1, length=64, num_players=4) as env:
        env.configure_matches([msl.MatchConfig(
            players=tuple(msl.PlayerConfig(c, team_id=t)
                          for c, t in ((peach, 0), (marth, 0), (mario, 1), (luigi, 1))),
            is_teams=True, viewpoint_player=viewpoint)])
        env.reset_all()
        assert _nothing_stored(env.current_frame["slots"]["stored"])
        seen = {c: set() for c in (peach, marth, mario, luigi)}
        longest = 0.0
        timer_left_after_landing = False
        for tick in range(600):
            if env.t == env.length:
                env.reset_cursor()
            action = env.controller_action_view[env.t]["players"]
            action["buttons"]["X"][0] = 0
            action["buttons"]["B"][0] = 0
            action["main_stick_x"][0] = 0.5
            action["main_stick_y"][0] = 0.5
            # Everyone jumps. Peach keeps the button down and floats; at the
            # top Marth and Mario use the side special, Luigi the down one.
            action["buttons"]["X"][0, 0] = 150 <= tick < 300
            action["buttons"]["X"][0, 1:] = 150 <= tick < 156
            if tick == 172:
                action["buttons"]["B"][0, 1:] = 1
                action["main_stick_x"][0, 1:3] = 1.0
                action["main_stick_y"][0, 3] = 0.0
            if 172 < tick < 260:
                action["buttons"]["B"][0, 3] = tick % 2
            env.step()
            row = env.current_frame[0]
            order = row["slots"]["source_player"]
            assert sorted(order) == [0, 1, 2, 3] and order[0] == viewpoint
            assert not row["slots"]["stored"]["wall_jumps"].any() and np.all(row["slots"]["stored"]["character_byte"] == 0)
            for char, stored in zip(row["slots"]["char_id"], row["slots"]["stored"]):
                seen[char].add(int(stored["spent"]))
                if char == peach:
                    timer = float(stored["character_value_bits"].view("<f4"))
                    longest = max(longest, timer)
                    timer_left_after_landing |= timer > 0 and stored["spent"] == 0
                else:
                    assert stored["character_value_bits"] == 0
        assert seen[peach] == {0, floated} and longest > 100 and timer_left_after_landing
        assert seen[marth] == {0, side} and seen[mario] == {0, side}
        assert seen[luigi] == {0, down}
        # Back on the ground: only Luigi's is still spent.
        final = dict(zip(row["slots"]["char_id"], row["slots"]["stored"]["spent"]))
        assert final == {peach: 0, marth: 0, mario: 0, luigi: down}


def test_peach_pull_throw_reserves_runtime_items(monkeypatch) -> None:
    monkeypatch.setenv("MSL_DATA_DIR", str(ROOT / "data"))
    with msl.EnvBatch(batch_size=64, length=128, num_players=4) as env:
        env.configure_matches([msl.MatchConfig(
            stage=tuple(msl.Stage)[i % 6], seed=i,
            players=tuple(msl.PlayerConfig(msl.Character.PEACH, team_id=t)
                          for t in (0, 1, 1, 0)),
            is_teams=True, friendly_fire=True) for i in range(env.batch_size)])
        env.reset_all()
        peak_items = 0
        for tick in range(8000):
            if env.t == env.length:
                env.reset_cursor()
            action = env.controller_action_view[env.t]["players"]
            action["main_stick_y"] = 0.0 if tick % 80 < 40 else 0.5
            action["buttons"]["B"] = tick % 80 < 20
            action["buttons"]["A"] = 40 <= tick % 80 < 60
            env.step_and_reset()
            peak_items = max(peak_items, int(env.current_frame["items"]["exists"].sum(axis=1).max()))
        # The old JObj reserve failed near frame 300; the old item-object
        # reserve failed near 6500 even after enlarging only the JObj pool.
        assert peak_items == 15


def test_python_wire_layout_matches_public_c_api() -> None:
    assert dtypes.controller_input_dtype().itemsize == 112
    assert dtypes.input_dtype().itemsize == 32
    assert dtypes.match_config_dtype().itemsize == 52
    assert dtypes.gamestate_dtype().itemsize == 1372
    assert dtypes.gamestate_stored_dtype().itemsize == 8
    assert dtypes.gamestate_stored_dtype().fields["spent"][1] == 1
    assert dtypes.gamestate_stored_dtype().fields["wall_jumps"][1] == 2
    assert dtypes.gamestate_stored_dtype().fields["character_byte"][1] == 3
    assert dtypes.gamestate_stored_dtype().fields["character_value_bits"][1] == 4
    assert np.dtype(dtypes.gamestate_dtype().descr) == dtypes.gamestate_dtype()
    player = dtypes.gamestate_player_dtype()
    assert player.itemsize == 76
    assert player.fields["l_cancel"][1] == 55
    assert player.fields["ground_id"][1] == 56
    assert player.fields["last_attack_landed"][1] == 58
    assert player.fields["state_flags"][1] == 59
    assert player.fields["state_flags"][0].shape == (5,)
    assert player.fields["stored"][1] == 64
    assert player.fields["ledge_grabs"][1] == 72
    assert dtypes.gamestate_dtype().fields["items"][1] == 344
    assert dtypes.gamestate_dtype().fields["followers"][1] == 1064
    assert dtypes.gamestate_stage_dtype().itemsize == 24
    assert dtypes.gamestate_stage_dtype().fields["whispy"][1] == 20
    assert dtypes.terminal_dtype().itemsize == 16

    buffers = msl.Buffers.empty(length=2, batch_size=3)
    players = buffers.controller_action_view["players"]
    assert np.all(players["main_stick_x"] == 0.5)
    assert np.all(players["main_stick_y"] == 0.5)


def test_whispy_observes_live_wind_and_clears_on_reset(monkeypatch) -> None:
    monkeypatch.setenv("MSL_DATA_DIR", str(ROOT / "data"))
    wind = msl.WhispyBlowDirection
    assert (int(wind.NONE), int(wind.LEFT), int(wind.RIGHT)) == (0, 1, 2)
    with msl.EnvBatch(batch_size=2, length=128) as env:
        env.configure_matches([
            msl.MatchConfig(stage=msl.Stage.DREAM_LAND_N64, seed=1),
            msl.MatchConfig(stage=msl.Stage.FINAL_DESTINATION, seed=1),
        ])
        env.reset_all()
        assert np.all(env.current_frame["stage"]["whispy"] == wind.NONE)
        for _ in range(4000):
            if env.t == env.length:
                env.reset_cursor()
            env.step()
            directions = env.current_frame["stage"]["whispy"].copy()
            assert directions[1] == wind.NONE
            if directions[0] != wind.NONE:
                break
        else:
            pytest.fail("Whispy never started blowing")
        assert directions[0] in (wind.LEFT, wind.RIGHT)
        env.observe()
        np.testing.assert_array_equal(env.current_frame["stage"]["whispy"], directions)
        env.configure_match(stage=msl.Stage.FINAL_DESTINATION, env_ids=[0])
        env.reset_matches([0])
        assert np.all(env.current_frame["stage"]["whispy"] == wind.NONE)


@pytest.mark.parametrize("characters", [
    (msl.Character.YOSHI, msl.Character.BOWSER),
    (msl.Character.NESS, msl.Character.LINK),
    (msl.Character.YOUNG_LINK, msl.Character.SAMUS),
    (msl.Character.MEWTWO, msl.Character.FOX),
    (msl.Character.GAMEWATCH, msl.Character.FOX),
    (msl.Character.GAMEWATCH, msl.Character.MEWTWO),
])
def test_character_articles_restore_at_another_batch_index(monkeypatch, characters) -> None:
    monkeypatch.setenv("MSL_DATA_DIR", str(ROOT / "data"))
    with msl.EnvBatch(batch_size=2, length=128, num_players=4) as env:
        for stage in msl.Stage:
            config = msl.MatchConfig(stage=stage, is_teams=True, players=tuple(
                msl.PlayerConfig(character, team_id=team)
                for character, team in zip(
                    characters * 2,
                    (0, 1, 1, 0))))
            env.configure_matches([config, config])
            env.reset_all()

            def step(special=False):
                if env.t == env.length:
                    env.reset_cursor()
                actions = env.controller_action_view[env.t]["players"]
                actions["buttons"] = 0
                actions["main_stick_x"] = 0.5
                actions["main_stick_y"] = 0.5
                if special:
                    actions["buttons"]["B"] = True
                    actions["main_stick_y"][:, ::2] = 1.0
                env.step()

            for _ in range(150):
                step()
            for _ in range(30):
                step(special=True)
            assert np.any(env.current_frame[0]["items"]["exists"])
            saved = env.save(0)
            for _ in range(64):
                step()
            expected = env.current_frame[0].tobytes()
            env.restore(1, saved)
            for _ in range(64):
                step()
            assert env.current_frame[1].tobytes() == expected


ITEM_MEWTWO_SHADOW_BALL = 112


def test_mewtwo_held_shadow_ball_restores_at_another_batch_index(monkeypatch) -> None:
    monkeypatch.setenv("MSL_DATA_DIR", str(ROOT / "data"))
    with msl.EnvBatch(batch_size=2, length=128) as env:
        config = msl.MatchConfig(
            stage=msl.Stage.FINAL_DESTINATION,
            players=(msl.PlayerConfig(msl.Character.MEWTWO),
                     msl.PlayerConfig(msl.Character.FOX)))
        env.configure_matches([config, config])
        env.reset_all()

        def step(b=False):
            if env.t == env.length:
                env.reset_cursor()
            actions = env.controller_action_view[env.t]["players"]
            actions["buttons"] = 0
            actions["main_stick_x"] = 0.5
            actions["main_stick_y"] = 0.5
            actions["buttons"]["B"] = b
            env.step()

        def held_ball(index):
            items = env.current_frame[index]["items"]
            ball = items[(items["exists"] != 0) & (items["type"] == ITEM_MEWTWO_SHADOW_BALL)]
            return ball[ball["state"] == 0]

        def thrown_ball(index):
            items = env.current_frame[index]["items"]
            ball = items[(items["exists"] != 0) & (items["type"] == ITEM_MEWTWO_SHADOW_BALL)]
            return ball[(ball["state"] >= 1) & (ball["state"] <= 8)]

        for _ in range(150):
            step()
        # Tap B to start charging; Mewtwo keeps charging until B is tapped again.
        step(b=True)
        for _ in range(40):
            step()
        assert len(held_ball(0)) == 1
        saved = env.save(0)

        def fox_percent(index):
            slots = env.current_frame[index]["slots"]
            return float(slots["percent"][slots["source_player"] == 1][0])

        def fire_and_observe(index):
            step(b=True)
            thrown = False
            for _ in range(90):
                step()
                thrown |= len(thrown_ball(index)) == 1
            assert thrown
            return fox_percent(index)

        for _ in range(64):
            step()
        expected = env.current_frame[0].tobytes()
        expected_percent = fire_and_observe(0)
        assert expected_percent > 0
        expected_after_throw = env.current_frame[0].tobytes()

        env.restore(1, saved)
        for i in range(64):
            step()
            if i == 0:
                assert len(held_ball(1)) == 1
        assert env.current_frame[1].tobytes() == expected
        assert fire_and_observe(1) == expected_percent
        assert env.current_frame[1].tobytes() == expected_after_throw


def test_ledge_grab_survives_rollback_copy_and_restore(monkeypatch) -> None:
    monkeypatch.setenv("MSL_DATA_DIR", str(ROOT / "data"))
    with msl.EnvBatch(3, length=1, action_format="raw") as env:
        env.configure_match(seed=1, viewpoint_player=1, players=(msl.PlayerConfig(msl.Character.FOX),) * 2)
        env.reset_all()
        # Jump backwards off FD and drift back onto the left ledge.
        for tick in range(200):
            env.reset_cursor()
            pad = env.raw_action_view[0]["players"][0, 0]
            pad["buttons"] = msl.BUTTON_X if 123 <= tick <= 125 else 0
            pad["main_x"] = -80 if 124 <= tick < 145 else 0
            env.step()
            if env.current_frame[0]["slots"][1]["action_id"] == 252:  # CliffCatch
                break
        else:
            raise AssertionError("Fox missed the ledge")
        assert env.current_frame[0]["slots"]["ledge_grabs"].tolist() == [0, 1, 0, 0]
        checkpoint = env.checkpoint(0)
        env.copy_matches_from(env, [1], [0])
        env.restore(2, env.save(0))
        env.reset_cursor()
        env.step()
        expected = env.current_frame.copy()
        assert expected["slots"]["ledge_grabs"][:, 1].tolist() == [1, 1, 1]
        env.rollback(0, checkpoint)
        env.reset_cursor()
        env.step()
        assert env.current_frame[0].tobytes() == expected[0].tobytes()
        env.reset_all()
        assert not env.current_frame["slots"]["ledge_grabs"].any()


def test_match_winner() -> None:
    frame = np.zeros((), dtypes.gamestate_dtype())
    terminal = np.zeros((), dtypes.terminal_dtype())
    frame["num_players"] = 4
    frame["is_teams"] = 1
    slots = frame["slots"]
    slots["source_player"] = [2, 0, 1, 3]
    slots["team_id"] = [2, 2, 0, 0]
    slots["stocks"] = [3, 0, 1, 1]
    slots["percent"] = [40, 100, 10, 20]
    assert msl.match_winner(frame, terminal) is None
    terminal["done"] = terminal["truncated"] = 1
    assert msl.match_winner(frame, terminal) is None  # Scenario cutoff only.
    terminal["truncated"] = 0
    terminal["max_frame_reached"] = 1
    assert msl.match_winner(frame, terminal) == 2  # 3 stocks beat 1 + 1.
    slots["stocks"][0] = 2
    assert msl.match_winner(frame, terminal) == 0
    slots["percent"][0] = 30
    assert msl.match_winner(frame, terminal) is None
    slots["percent"][0] = 29.75
    slots["ledge_grabs"] = [60, 60, 0, 0]
    assert msl.match_winner(frame, terminal) == 2
    slots["ledge_grabs"][1] = 61  # Eliminated teammate exceeded the limit.
    assert msl.match_winner(frame, terminal) == 0
    slots["ledge_grabs"][2] = 61
    assert msl.match_winner(frame, terminal) == 2
    slots["stocks"] = [2, 0, 0, 0]
    slots["ledge_grabs"][2] = 0
    terminal["match_ended"] = 1
    assert msl.match_winner(frame, terminal) == 2  # Stockout on the last frame.


def test_stockout_latches_after_all_ports_and_freezes(monkeypatch) -> None:
    monkeypatch.setenv("MSL_DATA_DIR", str(ROOT / "data"))
    # Symmetric simultaneous KOs, then staggered KOs in both port orders.
    with msl.EnvBatch(3, length=1, action_format="raw") as env:
        env.configure_match(stocks=1, seed=1, players=(
            msl.PlayerConfig(msl.Character.FOX), msl.PlayerConfig(msl.Character.FOX)))
        env.reset_all()
        first_stockout = {}
        for tick in range(500):
            env.reset_cursor()
            pads = env.raw_action_view[0]["players"]
            pads["main_x"] = 0
            pads["main_x"][:, 0] = -80
            pads["main_x"][:, 1] = 80
            if tick < 123:
                pads["main_x"] = 0
            elif tick < 143:
                pads["main_x"][1, 1] = 0
                pads["main_x"][2, 0] = 0
            env.step()
            for lane in range(3):
                stocks = env.current_frame[lane]["slots"]["stocks"][:2]
                if np.any(stocks == 0) and lane not in first_stockout:
                    assert env.terminal_at(0)[lane]["done"]
                    assert env.terminal_at(0)[lane]["match_ended"]
                    first_stockout[lane] = env.current_frame[lane].copy()
            if len(first_stockout) == 3:
                break
        assert len(first_stockout) == 3
        assert first_stockout[0]["slots"]["stocks"][:2].tolist() == [0, 0]
        assert first_stockout[1]["slots"]["stocks"][:2].tolist() == [0, 1]
        assert first_stockout[2]["slots"]["stocks"][:2].tolist() == [1, 0]
        assert [msl.match_winner(frame, end) for frame, end in
                zip(env.current_frame, env.terminal_at(0))] == [None, 1, 0]
        frozen = env.current_frame.copy()
        snapshot = env.save(1)
        for _ in range(80):
            env.reset_cursor()
            env.step()
        assert env.current_frame.tobytes() == frozen.tobytes()
        env.restore(0, snapshot)
        env.reset_cursor()
        env.step()
        assert env.current_frame[0].tobytes() == frozen[1].tobytes()
        assert env.terminal_at(0)[0]["match_ended"]


def test_frame_cutoff_and_restore(monkeypatch) -> None:
    monkeypatch.setenv("MSL_DATA_DIR", str(ROOT / "data"))
    assert msl.MatchConfig().max_frame == 28800
    with msl.EnvBatch(3, length=1) as env:
        env.configure_matches([
            msl.MatchConfig(max_frame=60),
            msl.MatchConfig(max_frame=0),
            msl.MatchConfig(max_frame=-1),
        ])
        env.reset_all()
        for _ in range(123):
            env.reset_cursor()
            env.step()
        assert env.current_frame["frame_id"].tolist() == [0, 0, 0]
        assert env.terminal_at(0)["done"].tolist() == [0, 1, 0]
        assert env.terminal_at(0)["match_ended"].tolist() == [0, 0, 0]
        for _ in range(10):
            env.reset_cursor()
            env.step(np.array([0, 1, 1], dtype=np.uint8))
        assert env.current_frame["frame_id"].tolist() == [0, 0, 10]
        for _ in range(59):
            env.reset_cursor()
            env.step()
        assert not env.terminal_at(0)[0]["done"]
        snapshot = env.save(0)
        env.reset_cursor()
        env.step()
        assert env.current_frame["frame_id"].tolist() == [60, 0, 70]
        assert env.terminal_at(0)["done"].tolist() == [1, 1, 0]
        assert env.terminal_at(0)["match_ended"].tolist() == [0, 0, 0]
        assert env.terminal_at(0)["max_frame_reached"].tolist() == [1, 1, 0]
        final = env.current_frame[0].copy()
        env.restore(2, snapshot)
        env.reset_cursor()
        env.step()
        assert env.current_frame[0].tobytes() == final.tobytes()
        assert env.current_frame[2].tobytes() == final.tobytes()
        assert env.terminal_at(0)[2]["max_frame_reached"]


def test_doubles_continues_until_entire_team_is_eliminated(monkeypatch) -> None:
    monkeypatch.setenv("MSL_DATA_DIR", str(ROOT / "data"))
    with msl.EnvBatch(batch_size=1, length=128, num_players=4) as env:
        env.configure_matches([msl.MatchConfig(
            stage=msl.Stage.FINAL_DESTINATION,
            players=tuple(msl.PlayerConfig(msl.Character.FOX, team_id=t)
                          for t in (0, 1, 1, 0)), is_teams=True)])
        env.reset_all()
        first_elimination = None
        for tick in range(10000):
            if env.t == env.length:
                env.reset_cursor()
            actions = env.controller_action_view[env.t]["players"]
            actions["main_stick_x"] = 0.5
            target = 1 if first_elimination is None else 2
            actions[0, target]["main_stick_x"] = 1.0
            _, terminal = env.step_and_reset()
            slots = env.current_frame["slots"][0]
            stocks = slots["stocks"][np.argsort(slots["source_player"])]
            if stocks[1] == 0 and first_elimination is None:
                first_elimination = tick
            if terminal["done"][0]:
                assert stocks[1] == stocks[2] == 0
                assert stocks[0] == stocks[3] == 4
                assert terminal["alive_team_count"][0] == 1
                assert msl.match_winner(env.current_frame[0], terminal[0]) == 0
                assert tick > first_elimination + 120
                break
        else:
            raise AssertionError("scripted team stockout never completed")


def test_supported_character_and_stage_enums() -> None:
    assert [int(character) for character in msl.Character] == [
        1,
        16,
        24,
        2,
        3,
        25,
        14,
        5,
        7,
        9,
        10,
        12,
        23,
        4,
        13,
        8,
        6,
        20,
        15,
        17,
        0,
        21,
        18,
        26,
        19,
        22,
    ]
    assert [int(stage) for stage in msl.Stage] == [2, 3, 8, 28, 31, 32]


def test_envbatch_controller_step_and_arbitrary_restore(monkeypatch) -> None:
    monkeypatch.setenv("MSL_DATA_DIR", str(ROOT / "data"))
    with msl.EnvBatch(batch_size=2, length=4) as env:
        neutral = msl.neutral_controller((env.length, env.batch_size))
        msl.write_controller(env.controller_action_view, neutral, player=0)
        msl.write_controller(env.controller_action_view, neutral, player=1)

        env.reset_all()
        assert np.array_equal(env.current_frame["frame_id"], [-123, -123])
        state = env.save(0)
        env.step()
        expected = env.current_frame[0].copy()

        env.restore(1, state)
        env.observe()
        assert env.current_frame[1]["frame_id"] == -123
        env.step()
        assert env.current_frame[1].tobytes() == expected.tobytes()
        assert np.all(env.done_at(1) == 0)


def test_envbatch_checkpoint_rolls_back_in_place(monkeypatch) -> None:
    monkeypatch.setenv("MSL_DATA_DIR", str(ROOT / "data"))
    with msl.EnvBatch(batch_size=2, length=8) as env:
        neutral = msl.neutral_controller((env.length, env.batch_size))
        msl.write_controller(env.controller_action_view, neutral, player=0)
        msl.write_controller(env.controller_action_view, neutral, player=1)
        env.reset_all()
        root = env.checkpoint(0)
        assert env.changed_pages(0, root).size == 0

        def play(frames: int) -> bytes:
            env.reset_cursor()
            env.observe()
            for _ in range(frames):
                env.step()
            return env.current_frame[0].tobytes()

        expected = play(3)
        pages = env.changed_pages(0, root)
        assert 0 < pages.size < root.nbytes // (4 * 4096)

        env.rollback(0, root)
        assert env.changed_pages(0, root).size == 0
        assert play(3) == expected

        # A partial rollback restores exactly the listed pages.
        env.rollback(0, root, pages=pages)
        assert env.changed_pages(0, root).size == 0
        node = env.checkpoint(0, out=root.copy(), pages=pages)
        assert play(3) == expected
        env.rollback(0, node, pages=pages)
        assert env.changed_pages(0, root).size == 0

        with np.testing.assert_raises(RuntimeError):
            env.rollback(1, root)
        with np.testing.assert_raises(RuntimeError):
            env.rollback(0, root[:-1])


def test_envbatch_checkpoint_validates_lifetime_and_buffers(monkeypatch) -> None:
    monkeypatch.setenv("MSL_DATA_DIR", str(ROOT / "data"))
    with msl.EnvBatch(batch_size=2, length=4) as env:
        env.reset_all()
        root = env.checkpoint(0)
        state = env.save(0)
        env.reset_matches([1])
        assert env.changed_pages(0, root).size == 0

        for replace in (
            lambda: env.reset_matches([0]),
            lambda: env.restore(0, state),
            lambda: env.copy_matches_from(env, [0], [1]),
        ):
            stale = env.checkpoint(0)
            replace()
            with pytest.raises(RuntimeError, match="invalid simulator state"):
                env.rollback(0, stale)
            with pytest.raises(RuntimeError, match="invalid simulator state"):
                env.changed_pages(0, stale)

        root = env.checkpoint(0)
        state = env.save(0)
        readonly = root.view()
        readonly.flags.writeable = False
        env.rollback(0, readonly)
        with pytest.raises(ValueError, match="writable"):
            env.checkpoint(0, out=readonly)
        with pytest.raises(ValueError, match="uint8"):
            env.rollback(0, root.view(np.int8))
        unaligned = np.ndarray((1,), dtype=np.uint32, buffer=bytearray(5), offset=1)
        with pytest.raises(ValueError, match="aligned"):
            env.checkpoint(0, pages=unaligned)
        with pytest.raises(ValueError, match="uint32"):
            env.rollback(0, root, pages=np.array([0]))

        valid = np.array([0], dtype=np.uint32)
        invalid = np.array([0, 2**32 - 1], dtype=np.uint32)
        out = root.copy()
        with pytest.raises(RuntimeError, match="invalid argument"):
            env.checkpoint(0, out=out, pages=invalid)
        np.testing.assert_array_equal(out, root)
        with pytest.raises(RuntimeError, match="invalid argument"):
            env.rollback(0, root, pages=invalid)

        partial = env.checkpoint(0, pages=valid)
        env.rollback(0, partial, pages=valid)
        with pytest.raises(RuntimeError, match="invalid argument"):
            env.rollback(0, partial)
        with pytest.raises(RuntimeError, match="invalid argument"):
            env.rollback(0, partial, pages=np.array([0, 1], dtype=np.uint32))
        with pytest.raises(RuntimeError, match="invalid simulator state"):
            env.changed_pages(0, partial)
        assert env.save(0) == state


def test_match_config_preserves_per_environment_values(monkeypatch) -> None:
    monkeypatch.setenv("MSL_DATA_DIR", str(ROOT / "data"))
    with msl.EnvBatch(batch_size=2, length=1) as env:
        for percent in (-1, 151, 12.5, float('nan')):
            with np.testing.assert_raises(ValueError):
                env.configure_match(config=msl.MatchConfig(players=(
                    msl.PlayerConfig(msl.Character.FOX, start_percent=percent),
                    msl.PlayerConfig(msl.Character.FOX))))
        env.configure_matches(
            [
                msl.MatchConfig(stage=msl.Stage.BATTLEFIELD),
                msl.MatchConfig(
                    stage=msl.Stage.YOSHIS_STORY,
                    players=(
                        msl.PlayerConfig(msl.Character.PEACH),
                        msl.PlayerConfig(msl.Character.JIGGLYPUFF),
                    ),
                    seed=99,
                ),
            ]
        )
        config = env.match_config_view
        assert config[0]["stage"] == msl.Stage.BATTLEFIELD
        assert config[1]["stage"] == msl.Stage.YOSHIS_STORY
        assert config[1]["random_seed"] == 99
        assert np.array_equal(
            config[1]["players"]["character"][:2],
            [msl.Character.PEACH, msl.Character.JIGGLYPUFF],
        )


def test_reset_cursor_carries_current_frame(monkeypatch) -> None:
    # Regression test: reset_cursor used to only rewind the ring index, so a
    # masked reset right after the wrap exposed stale slot-0 rows (from
    # reset_all) for every non-reset match.
    monkeypatch.setenv("MSL_DATA_DIR", str(ROOT / "data"))
    with msl.EnvBatch(batch_size=2, length=4) as env:
        neutral = msl.neutral_controller((env.length, env.batch_size))
        msl.write_controller(env.controller_action_view, neutral, player=0)
        msl.write_controller(env.controller_action_view, neutral, player=1)

        env.reset_all()
        for _ in range(env.length):
            env.step()
        assert env.t == env.length
        before = env.current_frame.copy()
        assert np.all(before["frame_id"] == -123 + env.length)

        # A partial reset is valid even on the final ring slot and must only
        # touch the selected row.
        env.reset_matches([0])
        assert env.current_frame[0]["frame_id"] == -123
        assert env.current_frame[1].tobytes() == before[1].tobytes()

        patched = env.current_frame.copy()
        env.reset_cursor()
        assert env.t == 0
        assert env.current_frame.tobytes() == patched.tobytes()


def test_step_and_reset_defers_resets_one_step(monkeypatch) -> None:
    monkeypatch.setenv("MSL_DATA_DIR", str(ROOT / "data"))
    with msl.EnvBatch(batch_size=2, length=4) as env:
        neutral = msl.neutral_controller((env.length, env.batch_size))
        msl.write_controller(env.controller_action_view, neutral, player=0)
        msl.write_controller(env.controller_action_view, neutral, player=1)
        env.configure_matches(
            [
                msl.MatchConfig(max_frame=0),
                msl.MatchConfig(),
            ]
        )
        env.reset_all()

        # Match 0 hits max_frame after 123 steps (frame_id counts up from
        # -123); the ring wraps many times along the way.
        for _ in range(123):
            is_resetting, terminal = env.step_and_reset()
        # The terminal frame itself is published before any reset happens.
        assert not is_resetting.any()
        assert terminal["done"].tolist() == [1, 0]
        assert env.current_frame[0]["frame_id"] == 0
        assert env.current_frame[1]["frame_id"] == 0

        # The following call resets match 0 (ignoring its queued action) and
        # publishes its entry frame while match 1 steps normally.
        is_resetting, terminal = env.step_and_reset()
        assert is_resetting.tolist() == [True, False]
        assert terminal["done"].tolist() == [0, 0]
        assert env.current_frame[0]["frame_id"] == -123
        assert env.current_frame[1]["frame_id"] == 1


def test_masked_step_republishes_unstepped_matches(monkeypatch) -> None:
    monkeypatch.setenv("MSL_DATA_DIR", str(ROOT / "data"))
    with msl.EnvBatch(batch_size=2, length=4) as env:
        neutral = msl.neutral_controller((env.length, env.batch_size))
        msl.write_controller(env.controller_action_view, neutral, player=0)
        msl.write_controller(env.controller_action_view, neutral, player=1)
        env.reset_all()
        env.step()
        before = env.current_frame.copy()

        for mask in (np.array([1, 0], dtype=np.uint8),
                     np.array([False, True]), np.array([True, True, False, True])[::2]):
            env.step(mask)
            for i, active in enumerate(mask):
                if active:
                    assert env.current_frame[i]["frame_id"] == before[i]["frame_id"] + 1
                else:
                    assert env.current_frame[i].tobytes() == before[i].tobytes()
            before = env.current_frame.copy()


def test_game_data_root_identity(monkeypatch, tmp_path) -> None:
    import os

    lib = msl._native.library()
    baseline = lib.msl_game_data_references()
    monkeypatch.chdir(ROOT)
    assert lib.msl_game_data_acquire(b"data") == 0
    try:
        alias = tmp_path / "alias"
        alias.symlink_to(ROOT / "data", target_is_directory=True)
        for root in (ROOT / "data", ROOT / "data/raw", alias, "./data/", "data/raw/"):
            assert lib.msl_game_data_acquire(os.fsencode(root)) == 0
            lib.msl_game_data_release()
        monkeypatch.chdir(tmp_path)
        assert lib.msl_game_data_acquire(b"data") == 3
        (tmp_path / "data/raw").mkdir(parents=True)
        assert lib.msl_game_data_acquire(b"data") == 3
        assert lib.msl_game_data_references() == baseline + 1
    finally:
        lib.msl_game_data_release()
    assert lib.msl_game_data_references() == baseline


def test_game_data_is_shared_across_batches_and_forks(monkeypatch, tmp_path) -> None:
    import os

    monkeypatch.setenv("MSL_DATA_DIR", str(ROOT / "data"))
    lib = msl._native.library()
    baseline = lib.msl_game_data_references()
    # A preload holds one reference; repeating it is a no-op.
    assert msl.preload_game_data() == (ROOT / "data").resolve()
    assert msl.preload_game_data() == (ROOT / "data").resolve()
    assert msl.game_data_loaded()
    assert lib.msl_game_data_references() == baseline + 1
    # Batches share the loaded data instead of loading their own copy.
    with msl.EnvBatch(batch_size=1, length=32) as first:
        assert lib.msl_game_data_references() == baseline + 2
        with msl.EnvBatch(batch_size=1, length=32) as second:
            assert lib.msl_game_data_references() == baseline + 3
            for env in (first, second):
                env.configure_matches([msl.MatchConfig(seed=7)])
                env.reset_all()
                for _ in range(30):
                    env.step()
            np.testing.assert_array_equal(first.current_frame, second.current_frame)
        assert lib.msl_game_data_references() == baseline + 2
    assert lib.msl_game_data_references() == baseline + 1
    # Symlinks to the loaded raw directory identify the same data.
    (tmp_path / "raw").symlink_to(ROOT / "data" / "raw")
    assert msl.preload_game_data(tmp_path) == tmp_path.resolve()
    assert lib.msl_game_data_references() == baseline + 1
    # A forked child inherits the loaded data and can build batches on it.
    pid = os.fork()
    if pid == 0:
        code = 1
        try:
            with msl.EnvBatch(batch_size=1, length=4) as env:
                env.configure_matches([msl.MatchConfig(seed=7)])
                env.reset_all()
                env.step()
                code = 0 if int(env.current_frame["frame_id"][0]) == -122 else 2
        finally:
            os._exit(code)
    _, status = os.waitpid(pid, 0)
    assert os.waitstatus_to_exitcode(status) == 0
