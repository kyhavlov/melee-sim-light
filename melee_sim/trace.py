"""Cold MSLTRACE1 export from the native public observation and input layouts."""

from datetime import datetime, timezone
import json
from pathlib import Path

PLAYER_FIELDS = ('charId', 'actionId', 'actionFrame', 'x', 'y', 'facing', 'grounded',
                 'percent', 'shield', 'stocks', 'jumps', 'hitlag', 'hitstun', 'hurtbox', 'dead')
INPUT_FIELDS = ('buttons', 'mainX', 'mainY', 'cX', 'cY', 'l', 'r')
ITEM_FIELDS = ('alive', 'typeId', 'state', 'owner', 'x', 'y', 'vx', 'vy', 'facing',
               'damage', 'timer', 'spawnId', 'misc0', 'misc1', 'misc2')


def _player(slot):
    return [int(slot['char_id']), int(slot['action_id']), int(slot['action_frame']),
            float(slot['pos_x']), float(slot['pos_y']), 1 if slot['facing'] else -1,
            int(slot['on_ground']), float(slot['percent']), float(slot['shield_hp']),
            int(slot['stocks']), int(slot['jumps_left']), int(slot['hitlag']),
            int(slot['hitstun']), int(slot['hurtbox_state']),
            int(slot['stocks'] == 0 or slot['action_id'] <= 10)]


def _input(controller):
    return [int(controller['buttons']),
            *[float(controller[name]) / 80 for name in ('main_x', 'main_y', 'c_x', 'c_y')],
            float(controller['l']) / 140, float(controller['r']) / 140]


def _changes(previous, current):
    return [[i, value] for i, (old, value) in enumerate(zip(previous, current)) if old != value]


def write(path, observations, inputs=None, *, metadata=None, producer_version=None):
    """Write a viewable trace; input row i produced observation row i."""
    if not len(observations):
        raise ValueError('A trace needs at least one observation')
    if inputs is not None and len(inputs) != len(observations):
        raise ValueError('Inputs must align with observations')
    first = observations[0]
    num_players = int(first['num_players'])
    sources = list(range(num_players))
    slots = first['slots']
    first_players = [slots[slots['source_player'] == source][0] for source in sources]
    interval = 60
    frames = []
    input_rows = [[] for _ in sources]
    stage_rows = []
    previous_players = previous_stage = previous_inputs = None
    previous_seed = None
    item_rows = []
    previous_items = [None] * len(first['items'])
    for index, observation in enumerate(observations):
        slots = observation['slots']
        players = [_player(slots[slots['source_player'] == source][0]) for source in sources]
        seed = int(observation['frame_pre_random_seed'])
        keyframe = index % interval == 0
        if keyframe:
            frames.append([0, index, seed, players])
        else:
            frames.append([1, index, seed if seed != previous_seed else None,
                           [_changes(old, new) for old, new in zip(previous_players, players)]])
        previous_players, previous_seed = players, seed
        randall = observation['stage']['randall']
        stage = [int(randall['exists']), float(randall['x']), float(randall['y'])]
        if keyframe:
            stage_rows.append([0, index, stage])
        elif stage != previous_stage:
            stage_rows.append([1, index, _changes(previous_stage, stage)])
        previous_stage = stage
        if inputs is not None:
            controls = [_input(inputs[index]['players'][source]) for source in sources]
            for player, control in enumerate(controls):
                if keyframe:
                    input_rows[player].append([0, index, control])
                elif control != previous_inputs[player]:
                    input_rows[player].append([1, index, _changes(previous_inputs[player], control)])
            previous_inputs = controls
        for slot_index, item in enumerate(observation['items']):
            current = [int(item['exists']), int(item['type']), int(item['state']), int(item['owner']),
                       float(item['pos_x']), float(item['pos_y']), float(item['vel_x']), float(item['vel_y']),
                       float(item['direction']), float(item['damage']), float(item['timer']),
                       int(item['spawn_id']), int(item['misc0']), int(item['misc1']), int(item['misc2'])]
            old = previous_items[slot_index]
            if current[0] and (keyframe or old is None or not old[0]):
                item_rows.append([0, index, slot_index, current])
            elif old is not None and (old[0] or current[0]) and current != old:
                item_rows.append([1, index, slot_index, _changes(old, current)])
            previous_items[slot_index] = current
    payload = dict(
        format='MSLTRACE1', schemaVersion=1,
        producer=dict(name='melee-sim-light punish capture', version=producer_version or 'working-tree'),
        createdAt=datetime.now(timezone.utc).isoformat(),
        match=dict(stageId=int(first['stage_id']), numPlayers=num_players,
                   isTeams=bool(first['is_teams']), startFrame=0,
                   players=[dict(port=source + 1, charId=int(slot['char_id']), teamId=int(slot['team_id']))
                            for source, slot in zip(sources, first_players)],
                   start=dict(mode='punish-capture', traceFrame=0,
                              simFrameId=int(first['frame_id']),
                              randomSeed=int(first['frame_pre_random_seed']))),
        frames=dict(encoding='sparse-delta-v1', keyframeInterval=interval,
                    fields=['frame', 'randomSeed', 'players'], playerFields=PLAYER_FIELDS, rows=frames),
        stage=dict(encoding='sparse-delta-v1', keyframeInterval=interval,
                   fields=['randallExists', 'randallX', 'randallY'], rows=stage_rows),
        metadata=metadata or {})
    if inputs is not None:
        payload['inputs'] = dict(encoding='sparse-delta-v1', keyframeInterval=interval,
                                 fields=INPUT_FIELDS, players=input_rows)
    if item_rows:
        payload['items'] = dict(encoding='sparse-delta-v1', keyframeInterval=interval,
                                fields=ITEM_FIELDS, rows=item_rows)
    Path(path).write_text(json.dumps(payload, separators=(',', ':'), allow_nan=False))
    return payload
