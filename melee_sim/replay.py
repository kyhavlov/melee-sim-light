"""Offline access to the Slippi validation input tape."""

import ctypes as ct
from functools import lru_cache

import numpy as np

from . import _native, dtypes


HEADER_BYTES = 163
FRAME_BYTES = 256
PAD_BYTES = 13


@lru_cache(maxsize=1)
def _library():
    lib = _native.library()
    ptr, u32 = ct.c_void_p, ct.c_uint32
    for name, args in (
        ('msl_python_replay_advance', [ptr, u32, ptr, ptr, u32, ptr, u32]),
        ('msl_python_replay_step', [ptr, ptr, ptr, ct.c_uint8, ptr, ptr]),
        ('msl_python_contacts', [ptr, ptr]),
        ('msl_python_replay_branch', [ptr, u32]),
    ):
        fn = getattr(lib, name)
        fn.argtypes = args
        fn.restype = ct.c_int
    return lib


def _check_range(tape, first, stop):
    count = int.from_bytes(tape[:4], 'little')
    if len(tape) != HEADER_BYTES + count * FRAME_BYTES or not 0 <= first < stop <= count:
        raise ValueError('Invalid replay tape or frame range')


def advance(env, lane, tape, first, stop, tail_count=0):
    """Reconstruct finalized frames by index, optionally returning a tail of observations."""
    _check_range(tape, first, stop)
    if not 0 <= tail_count <= stop - first:
        raise ValueError('Invalid replay observation tail length')
    fn = _library().msl_python_replay_advance
    src = np.frombuffer(tape, np.uint8)
    obs = np.empty(tail_count, dtypes.gamestate_dtype())
    _native.check(fn(env._handle, lane, _native.pointer(src) if first == 0 else None,
                     _native.pointer(src[HEADER_BYTES + first * FRAME_BYTES:]),
                     stop - first, _native.pointer(obs), tail_count), 'advance replay tape')
    return obs


def tape_frames(tape, first, stop):
    _check_range(tape, first, stop)
    return tape[HEADER_BYTES + first * FRAME_BYTES:HEADER_BYTES + stop * FRAME_BYTES]


def pads(frames):
    """View physical and processed pad bytes in a contiguous set of tape rows."""
    return np.ndarray((len(frames), 4, PAD_BYTES), np.uint8, buffer=frames,
                      offset=4, strides=(FRAME_BYTES, PAD_BYTES, 1))


def step(env, frames, active, *, replay_authority):
    if frames.shape != (env.batch_size, FRAME_BYTES) or frames.dtype != np.uint8:
        raise ValueError('Expected one validation tape row per lane')
    frames = np.ascontiguousarray(frames)
    active = np.ascontiguousarray(active, dtype=np.uint8)
    if active.shape != (env.batch_size,):
        raise ValueError('Expected one active flag per lane')
    fn = _library().msl_python_replay_step
    t = env._check_step_index(env.t)
    _native.check(fn(env._handle, _native.pointer(frames), _native.pointer(active),
                     replay_authority, _native.pointer(env.gamestate_view[t + 1]),
                     _native.pointer(env.terminal_view[t])), 'step replay starts')
    env.t += 1


def contacts(env):
    """Last hit source and combo counter, in native player order. Check for new damage too."""
    fn = _library().msl_python_contacts
    out = np.empty((env.batch_size, 2, 4), dtype=np.uint8)
    _native.check(fn(env._handle, _native.pointer(out)), 'read contacts')
    return out[:, 0], out[:, 1]


def branch(env, lane):
    """Switch a reconstructed match to free-running stage updates."""
    fn = _library().msl_python_replay_branch
    _native.check(fn(env._handle, lane), 'branch from replay')
