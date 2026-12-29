"""The validator, native replay bridge and free-running simulator agree at handoff."""

from pathlib import Path

import numpy as np
from peppi_py import _read_slippi
import pytest

from melee_sim import EnvBatch, replay
from tools.validation.slpz import decompress_slpz
from tools.validation.validate_replay import load_native


def test_recorded_prefix_and_live_branch(tmp_path):
    root = Path(__file__).resolve().parents[1]
    recording = root / "replays/validation/aggregate_recent/BlondHardHippopotamus.slpz"
    path = tmp_path / "input.slp"
    path.write_bytes(decompress_slpz(recording.read_bytes()))
    game = _read_slippi(str(path), False)
    tape = load_native().validate_replay(
        game.frames, game.start, game.metadata, "", "", "", "",
        start_frame=128, frames_limit=1, return_tape=True)
    count = int.from_bytes(tape[:4], "little")
    split = count - 6
    wire = np.frombuffer(replay.tape_frames(tape, split, count), np.uint8)
    wire = wire.reshape(6, replay.FRAME_BYTES)
    assert replay.pads(wire).shape == (6, 4, replay.PAD_BYTES)
    with EnvBatch(1, length=8, num_players=2, action_format="raw") as env:
        frames = replay.advance(env, 0, tape, 0, count, tail_count=count)
        assert frames["frame_id"][-1] == 128
        replay.advance(env, 0, tape, 0, split)
        state = env.save(0)
        for i, row in enumerate(wire):
            replay.step(env, row[None, :], [1], replay_authority=True)
            np.testing.assert_array_equal(env.current_frame[0], frames[split + i])
        env.restore(0, state)
        replay.branch(env, 0)
        env.observe()
        np.testing.assert_array_equal(env.current_frame[0], frames[split - 1])
        replay.step(env, wire[:1], [1], replay_authority=False)
        assert env.current_frame["frame_id"][0] == frames["frame_id"][split]
        with pytest.raises(ValueError):
            replay.advance(env, 0, tape[:-1], 0, 1)
        with pytest.raises(ValueError):
            replay.tape_frames(tape[:-1], 0, count)


def test_live_step_freezes_at_cutoff_but_recorded_tails_can_advance():
    wire = np.zeros((1, replay.FRAME_BYTES), np.uint8)
    with EnvBatch(1, length=3, num_players=2, action_format="raw") as env:
        env.configure_match(max_frame=0)
        env.reset_all()
        for _ in range(123):
            env.reset_cursor()
            env.step()
        assert env.terminal_at(0)["max_frame_reached"][0]
        final = env.current_frame.copy()
        replay.step(env, wire, [1], replay_authority=False)
        np.testing.assert_array_equal(env.current_frame, final)
        replay.step(env, wire, [1], replay_authority=True)
        assert env.current_frame["frame_id"][0] == 1
