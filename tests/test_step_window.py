from pathlib import Path

import numpy as np
import pytest

import melee_sim as msl


@pytest.mark.parametrize("action_format", ["raw", "controller"])
def test_window_matches_steps(monkeypatch, action_format):
    monkeypatch.setenv("MSL_DATA_DIR", str(Path(__file__).resolve().parents[1] / "data"))
    with (msl.EnvBatch(2, length=193, action_format=action_format) as window,
          msl.EnvBatch(2, length=193, action_format=action_format) as single):
        players = window.action_view["players"]
        if action_format == "controller":
            players["main_stick_x"][:, 0, 0] = 0.9
            players["main_stick_y"][::4, 1, 1] = 1
        else:
            players["main_x"][:, 0, 0] = 70
            players["buttons"][::4, 1, 1] = 0x100
        single.buffers.action[:] = window.buffers.action
        for env in (window, single):
            env.configure_matches([msl.MatchConfig(max_frame=29), msl.MatchConfig()])
            env.reset_all()
            env.step()
        for count in (1, 16, 127, 16, 32):
            window.step_window(count)
            for _ in range(count):
                single.step()
            assert window.t == single.t
        for name in ("terminal", "gamestate"):
            np.testing.assert_array_equal(getattr(window.buffers, name), getattr(single.buffers, name))
        assert window.buffers.done[-1].tolist() == [1, 0]
        with pytest.raises(RuntimeError):
            window.step_window(1)
        window.reset_cursor()
        with pytest.raises(RuntimeError):
            window.step_window(194)
        with pytest.raises(ValueError):
            window.step_window(0)
        assert window.t == 0


def test_masked_window_and_deferred_resets():
    with msl.EnvBatch(2, length=160) as batched, msl.EnvBatch(2, length=160) as single:
        for env in (batched, single):
            env.configure_matches([msl.MatchConfig(max_frame=2), msl.MatchConfig()])
            env.reset_all()
        mask = np.ones((160, 2), dtype=bool)
        mask[:4, 1] = False
        batched.step_window(16, mask[:16])
        for row in mask[:16]:
            single.step(row)
        for env in (batched, single):
            env.truncate([1])
            assert env.terminal_at(15)["truncated"][1]
        mask[16, 1] = False
        fresh, _ = batched.step_and_reset_window(144, mask[16:])
        expected = np.stack([single.step_and_reset(row)[0] for row in mask[16:]])
        assert fresh[0, 1] and fresh[:, 0].any()
        np.testing.assert_array_equal(fresh, expected)
        for field in ("gamestate", "terminal"):
            np.testing.assert_array_equal(getattr(batched.buffers, field), getattr(single.buffers, field))
