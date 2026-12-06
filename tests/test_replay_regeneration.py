import hashlib
import json
import struct
from pathlib import Path
from types import SimpleNamespace
import zipfile
from zipfile import ZipFile

import pyarrow as pa
import pytest
from peppi_py import _read_slippi

from tools import regenerate_replays
from tools.regenerate_replays import _finalized_prefix, regenerate_zip
from tools.validation.admission import replay_events
from tools.validation.deflate_zip import DeflateZipFile, deflate_member
from tools.validation.reconstruct_cstick import _replace_fields
from tools.validation.slpz import decompress_slpz
from tools.validation.stored import POST_FRAME, _post_rows, _sizes, expected_stored
from tools.validation.validate_replay import NATIVE, NATIVE_BINARY, load_suite


ROOT = Path(__file__).resolve().parents[1]


def test_deflated_members_with_zip64_and_manifest(tmp_path, monkeypatch):
    destination = tmp_path / "output.zip"
    members = {"é.slp": b"first" * 64, "second.slp": b"second", "regeneration.jsonl": b"{}\n"}
    monkeypatch.setattr(zipfile, "ZIP64_LIMIT", 32)
    with DeflateZipFile(destination, "w", compression=zipfile.ZIP_DEFLATED) as archive:
        for name in ("é.slp", "second.slp"):
            archive.write_deflated(*deflate_member(name, members[name], 5))
        archive.writestr("regeneration.jsonl", members["regeneration.jsonl"])

    with ZipFile(destination) as archive:
        assert archive.testzip() is None
        assert {name: archive.read(name) for name in archive.namelist()} == members


def test_split_gecko_retransmission_preserves_frame_events():
    description = b"\x35\x07\x10\x00\x0c\x3c\x00\x08"
    header = bytes.fromhex("c208001000000001")
    body = bytes.fromhex("c211111100000040")
    first = b"\x10" + header + b"\x00\x08\x3d\x00"
    last = b"\x10" + body + b"\x00\x08\x3d\x01"
    tail = b"\x3c" + struct.pack(">ii", 12, 12)
    metadata = b"U\x08metadata{}}"

    def replay(packets):
        stream = description + b"".join(packets) + tail
        return b"{U\x03raw[$U#l" + struct.pack(">I", len(stream)) + stream + metadata

    repaired, codes, bookend, endings = regenerate_replays._read_replay_events(
        replay([first, first, last, last])
    )
    assert repaired == replay([first, last])
    assert codes == {0xC2080010: header + body}
    assert bookend == (12, 12) and endings == []
    with pytest.raises(ValueError, match="truncated Gecko block"):
        regenerate_replays._read_replay_events(replay([first, last, last, first]))


def test_legacy_netplay_bookends():
    description = b"\x35\x0d\x36\x01\xa2\x38\x00\x48\x3c\x00\x04\x39\x00\x02"
    start = b"\x36\x03\x06\x00\x00" + bytes(0x1A2 - 4)
    bookend = b"\x3c" + struct.pack(">i", -123)
    ending = b"\x39\x07\x00"
    metadata = b"U\x08metadata{}}"

    def replay(body):
        stream = description + body
        return b"{U\x03raw[$U#l" + struct.pack(">I", len(stream)) + stream + metadata

    original = replay(start + bookend + ending)
    sizes, count = _sizes(original)
    position = 17 + 3 * count
    normalized = regenerate_replays._upgrade_legacy_netplay(original, sizes, position)
    assert normalized[position:position + 5] == b"\x36\x03\x07\x00\x00"
    assert normalized[position + len(start):position + len(start) + 2] == b"\x02\x08"
    assert normalized.endswith(bookend + bookend[1:] + ending + metadata)
    assert replay_events(normalized)[1] == (-123, -123)
    unclosed = replay(start + bookend)
    assert regenerate_replays._upgrade_legacy_netplay(unclosed, sizes, position) is unclosed

    terminal = b"\x3c" + struct.pack(">i", 12)
    interrupted = original[:11] + bytes(4) + description + start + terminal + b"\x38\x00"
    repaired = _finalized_prefix(interrupted)
    prefix = regenerate_replays._upgrade_legacy_netplay(repaired, sizes, position, prefix=True)
    assert replay_events(prefix)[1:] == ((12, 5), [])


@pytest.fixture
def falcon_recording():
    if not NATIVE.is_file() or not NATIVE_BINARY.is_file():
        pytest.skip("native replay validation artifacts are unavailable")
    suite = load_suite(ROOT / "replays/suites/falcon.json")
    case = next(case for case in suite.replays if Path(case.replay).stem == "Game_20260505T114745")
    return decompress_slpz((ROOT / case.replay).read_bytes()), case.stored_sidecar


@pytest.mark.parametrize("workers_per_process", [1, 8])
def test_regenerated_zip_preserves_legacy_rows_and_matches_dolphin(
    tmp_path, falcon_recording, monkeypatch, workers_per_process
):
    monkeypatch.setattr(regenerate_replays, "WORKERS_PER_PROCESS", workers_per_process)
    raw, sidecar = falcon_recording
    old_sizes, old_count = _sizes(raw)
    old_rows = _post_rows(raw, old_sizes, old_count)
    version_offset = 18 + 3 * old_count
    mislabeled = raw[:version_offset] + b"\x03\x11\x00" + raw[version_offset + 3:]
    original_end = 15 + int.from_bytes(raw[11:15], "big")
    events = raw[15:original_end]
    concatenated = raw[:11] + struct.pack(">I", 2 * len(events)) + events * 2 + raw[original_end:]
    overlong = raw[:11] + struct.pack(">I", len(events) + 8) + raw[15:]
    notes = b"U\x05notes{U\x05countl\x00\x00\x00\x01}"

    source = tmp_path / "original.zip"
    destination = tmp_path / "regenerated.zip"
    with ZipFile(source, "w") as archive:
        archive.writestr("original.slp", raw)
        archive.writestr("truncated.slp", raw[:original_end - 60])
        archive.writestr("concatenated.slp", concatenated)
        archive.writestr("overlong.slp", overlong)
        archive.writestr("mislabeled.slp", mislabeled)
        archive.writestr("annotated.slp", raw[:-1] + notes + raw[-1:])

    result = regenerate_zip(source, destination, workers=2, cores=())
    assert result["outcomes"] == {"regenerated": 5, "parse_failed": 1}
    with ZipFile(destination) as archive:
        assert set(archive.namelist()) == {
            "original.slp", "truncated.slp", "overlong.slp", "mislabeled.slp",
            "annotated.slp", "regeneration.jsonl",
        }
        manifest = {row["member"]: row
                    for row in map(json.loads, archive.read("regeneration.jsonl").splitlines())}
        truncated = manifest["truncated.slp"]
        assert truncated["complete"] is False and truncated["repaired_envelope"]
        truncated_raw = archive.read("truncated.slp")
        truncated_rows = _post_rows(truncated_raw, *_sizes(truncated_raw))
        _, bookend, endings = replay_events(truncated_raw)
        assert not endings and bookend[0] == bookend[1]
        assert truncated_rows.keys() == {key for key in old_rows if key[0] <= bookend[1]}
        assert all(row.startswith(old_rows[key]) for key, row in truncated_rows.items())
        assert "unexpected Slippi event 0x35" in manifest["concatenated.slp"]["error"]
        assert manifest["overlong.slp"]["repaired_envelope"]
        assert manifest["mislabeled.slp"]["source_version"] == [3, 17, 0]
        assert manifest["mislabeled.slp"]["version"] == [3, 18, 0]
        new_raw = archive.read("original.slp")
        assert archive.read("annotated.slp") == new_raw[:-1] + notes + new_raw[-1:]
        assert archive.read("overlong.slp") == new_raw
        assert archive.read("mislabeled.slp") == (
            new_raw[:version_offset] + b"\x03\x12\x00" + new_raw[version_offset + 3:]
        )

    new_sizes, new_count = _sizes(new_raw)
    assert new_sizes[POST_FRAME] == 92
    new_rows = _post_rows(new_raw, new_sizes, new_count)
    assert old_rows.keys() == new_rows.keys()
    assert all(new_rows[key].startswith(old) for key, old in old_rows.items())
    assert new_raw[15 + int.from_bytes(new_raw[11:15], "big"):] == raw[original_end:]
    actual = expected_stored(new_raw, None, ROOT)
    dolphin = expected_stored(raw, sidecar, ROOT)
    assert actual == dolphin

    replay = tmp_path / "regenerated.slp"
    replay.write_bytes(new_raw)
    game = _read_slippi(str(replay), False)
    assert game.end is not None
    assert game.frames.field("id").to_pylist() == sorted({frame for frame, _, _ in old_rows})
    with pytest.raises(FileExistsError):
        regenerate_zip(source, destination, workers=1, cores=())


@pytest.mark.parametrize("post_size", [0x48, 0x4C])
def test_regenerate_legacy_post_frame(tmp_path, falcon_recording, monkeypatch, post_size):
    raw, _ = falcon_recording
    recording = tmp_path / "recording.slp"
    recording.write_bytes(raw)
    game = _read_slippi(str(recording), False)
    ports = game.frames.field("ports")
    players = {}
    missing = {"animation_index", "last_hit_by_instance", "instance_id"}
    if post_size == 0x48:
        missing.add("hitlag")
    for name in ports.type.names:
        port = ports.field(name)
        leader = port.field("leader")
        post = leader.field("post")
        fields = [name for name in post.type.names if name not in missing]
        legacy_post = pa.StructArray.from_arrays([post.field(name) for name in fields],
                                                names=fields, mask=post.is_null())
        players[name] = _replace_fields(port, leader=_replace_fields(leader, post=legacy_post))
    legacy_frames = _replace_fields(game.frames, ports=_replace_fields(ports, **players))
    legacy_game = SimpleNamespace(frames=legacy_frames, start=game.start,
                                  metadata=game.metadata, end=game.end)
    # Peppi uses the declared recording version to select columns. Supply
    # the older Post-Frame schema while keeping the fixture's raw inputs.
    monkeypatch.setattr(regenerate_replays, "_read_slippi", lambda *_: legacy_game)

    sizes, count = _sizes(raw)
    pos = 17 + 3 * count
    end = 15 + int.from_bytes(raw[11:15], "big")
    legacy = bytearray(raw[:pos])
    for index in range(17, pos, 3):
        if legacy[index] == POST_FRAME:
            struct.pack_into(">H", legacy, index + 1, post_size)
    while pos < end:
        command = raw[pos]
        event = raw[pos:pos + 1 + sizes[command]]
        legacy.extend(event[:post_size + 1] if command == POST_FRAME else event)
        pos += 1 + sizes[command]
    struct.pack_into(">I", legacy, 11, len(legacy) - 15)
    legacy.extend(raw[end:])

    source = tmp_path / "source.zip"
    destination = tmp_path / "output.zip"
    with ZipFile(source, "w") as archive:
        archive.writestr("legacy.slp", legacy)
    result = regenerate_zip(source, destination, workers=1, cores=(), relaxed_floats=False)
    assert result["outcomes"] == {"regenerated": 1}
    with ZipFile(destination) as archive:
        output = archive.read("legacy.slp")
    old_rows = _post_rows(raw, sizes, count)
    new_rows = _post_rows(output, *_sizes(output))
    assert old_rows.keys() == new_rows.keys()
    assert all(new_rows[key].startswith(row) for key, row in old_rows.items())
    rechecked = tmp_path / "rechecked.zip"
    result = regenerate_zip(destination, rechecked, workers=1, cores=(), relaxed_floats=False)
    assert result["outcomes"] == {"already_recorded": 1}
    with ZipFile(rechecked) as archive:
        assert archive.read("legacy.slp") == output


def test_regenerate_rejects_custom_legacy_post_frame(tmp_path, falcon_recording):
    raw, _ = falcon_recording
    sizes, count = _sizes(raw)
    start = 17 + 3 * count
    end = 15 + int.from_bytes(raw[11:15], "big")
    custom = bytearray(raw[:start])
    for index in range(17, start, 3):
        if custom[index] == POST_FRAME:
            struct.pack_into(">H", custom, index + 1, 120)
    pos = start
    while pos < end:
        command = raw[pos]
        next_event = pos + 1 + sizes[command]
        custom.extend(raw[pos:next_event])
        if command == POST_FRAME:
            custom.extend(bytes(120 - sizes[command]))
        pos = next_event
    struct.pack_into(">I", custom, 11, len(custom) - 15)
    custom.extend(raw[end:])

    source = tmp_path / "source.zip"
    destination = tmp_path / "output.zip"
    with ZipFile(source, "w") as archive:
        archive.writestr("custom.slp", custom)
    result = regenerate_zip(source, destination, workers=1, cores=())
    assert result["outcomes"] == {"unsupported": 1}
    with ZipFile(destination) as archive:
        row = json.loads(archive.read("regeneration.jsonl"))
        assert row["reasons"] == ["post-frame-layout"]


def test_regenerate_finalized_prefix_without_game_end(tmp_path, falcon_recording):
    raw, _ = falcon_recording
    sizes, count = _sizes(raw)
    pos = 17 + 3 * count
    raw_end = 15 + int.from_bytes(raw[11:15], "big")
    while pos < raw_end:
        event = raw[pos]
        end = pos + 1 + sizes[event]
        if event == 0x3A:
            frame_start = pos
        if event == 0x3C:
            frame, finalized = struct.unpack_from(">ii", raw, pos + 1)
            if frame >= 0 and frame == finalized:
                break
        pos = end
    else:
        pytest.fail("fixture has no finalized frame bookend")

    source = tmp_path / "truncated.zip"
    unfinalized = bytearray(raw[:end])
    struct.pack_into(">i", unfinalized, pos + 5, frame - 1)
    full_file = unfinalized[:11] + struct.pack(">I", end - 15) + unfinalized[15:]
    full_file += (b"U\x08metadata{U\x09lastFramel" + struct.pack(">i", frame)
                  + b"U\x08playedOnSU\x07dolphin}}")
    next_end = end
    while raw[next_end] != 0x3C:
        next_end += 1 + sizes[raw[next_end]]
    assert struct.unpack_from(">i", raw, next_end + 1) == (frame + 1,)
    next_end += 1 + sizes[0x3C]
    interrupted = raw[:11] + bytes(4) + raw[15:next_end - 1]
    repaired = _finalized_prefix(interrupted)
    assert _finalized_prefix(raw[:next_end - 1]) == repaired
    assert repaired[15:end] == raw[15:end]
    assert replay_events(repaired)[1:] == ((frame, frame), [])
    padded = raw[:11] + bytes(4) + raw[15:end] + bytes(64)
    assert _finalized_prefix(padded) == repaired
    assert _finalized_prefix(padded + b"\x01") == padded + b"\x01"
    # An interrupted recording can stop publishing one active fighter first.
    pos = end
    dropout = bytearray(raw[15:end])
    while pos < next_end:
        event = raw[pos]
        stop = pos + 1 + sizes[event]
        if event == 0x3C:
            dropout.extend(struct.pack(">Bii", event, frame + 1, frame + 1))
        elif event not in (0x37, 0x38) or raw[pos + 5] != 0:
            dropout.extend(raw[pos:stop])
        pos = stop

    def closed_recording(events, end_frame, method):
        game_end = bytes((0x39, method, 1)) + b"\xff" * (sizes[0x39] - 2)
        trailer = (b"U\x08metadata{U\x09lastFramel" + struct.pack(">i", end_frame)
                   + b"U\x08playedOnSU\x07dolphin}}")
        return raw[:11] + struct.pack(">I", len(events) + len(game_end)) + events + game_end + trailer

    pos = next_end
    while raw[pos] != 0x3C:
        pos += 1 + sizes[raw[pos]]
    assert struct.unpack_from(">i", raw, pos + 1) == (frame + 2,)
    resumed = dropout + raw[next_end:pos] + struct.pack(">Bii", 0x3C, frame + 2, frame + 2)
    # A rollback at the end leaves frame + 1 in the file after frame is finalized.
    events = raw[15:next_end] + raw[frame_start:end]
    rolled_back = raw[:11] + struct.pack(">I", len(events)) + events + full_file[end:]
    provisional_tail = raw[15:next_end] + full_file[frame_start:end]
    quit_with_tail = closed_recording(provisional_tail, frame, 7)
    provisional_dropout = dropout[:-4] + struct.pack(">i", frame)
    with ZipFile(source, "w") as archive:
        archive.writestr("finalized.slp", raw[:end])
        archive.writestr("mid-bookend.slp", raw[:end - 1])
        archive.writestr("unfinalized.slp", unfinalized)
        archive.writestr("unfinalized-with-metadata.slp", full_file)
        archive.writestr("rolled-back.slp", rolled_back)
        archive.writestr("quit-with-tail.slp", quit_with_tail)
        archive.writestr("game-with-tail.slp", closed_recording(provisional_tail, frame, 2))
        archive.writestr("dropout.slp", raw[:11] + bytes(4) + dropout)
        archive.writestr("quit-after-dropout.slp", closed_recording(dropout, frame + 1, 7))
        archive.writestr("quit-with-provisional-dropout.slp",
                         closed_recording(provisional_dropout, frame + 1, 7))
        archive.writestr("game-after-dropout.slp", closed_recording(dropout, frame + 1, 2))
        archive.writestr("quit-after-gap.slp", closed_recording(resumed, frame + 2, 7))

    complete = regenerate_zip(source, tmp_path / "complete.zip", workers=1, cores=(),
                              include_finalized_prefixes=False)
    assert complete["outcomes"] == {"parse_failed": 4, "unsupported": 8}

    output = tmp_path / "prefixes.zip"
    result = regenerate_zip(source, output, workers=1, cores=(), relaxed_floats=False)
    assert result["outcomes"] == {"regenerated": 9, "unsupported": 3}
    with ZipFile(output) as archive:
        reports = {r["member"]: r for r in map(json.loads, archive.read("regeneration.jsonl").splitlines())}
        assert reports["finalized.slp"]["complete"] is False
        new_raw = archive.read("finalized.slp")
        for member in ("mid-bookend.slp", "unfinalized.slp"):
            prefix = reports[member]
            assert prefix["complete"] is False and prefix["repaired_envelope"]
            assert replay_events(archive.read(member))[1:] == ((frame - 1, frame - 1), [])
        assert reports["dropout.slp"]["complete"] is False
        assert reports["dropout.slp"]["finalized_through"] == frame
        assert reports["dropout.slp"]["discarded_tail_frames"] == 1
        assert archive.read("dropout.slp") == new_raw
        quit_prefix = reports["quit-after-dropout.slp"]
        assert quit_prefix["complete"] is False and "winner" not in quit_prefix
        assert quit_prefix["finalized_through"] == frame
        assert quit_prefix["discarded_tail_frames"] == 1
        assert reports["game-after-dropout.slp"]["status"] == "unsupported"
        assert reports["quit-after-gap.slp"]["status"] == "unsupported"
        quit_result = archive.read("quit-after-dropout.slp")
        provisional = reports["quit-with-provisional-dropout.slp"]
        assert provisional["complete"] is False and provisional["finalized_through"] == frame
        assert provisional["discarded_tail_frames"] == 1
        assert archive.read("quit-with-provisional-dropout.slp") == quit_result
        assert reports["unfinalized-with-metadata.slp"]["complete"] is False
        assert reports["unfinalized-with-metadata.slp"]["finalized_through"] == frame - 1
        assert reports["unfinalized-with-metadata.slp"]["discarded_tail_frames"] == 1
        trimmed = archive.read("unfinalized-with-metadata.slp")
        assert reports["rolled-back.slp"]["complete"] is False
        assert reports["rolled-back.slp"]["finalized_through"] == frame
        assert reports["rolled-back.slp"]["discarded_tail_frames"] == 1
        rolled_back_result = archive.read("rolled-back.slp")
        quit_prefix = reports["quit-with-tail.slp"]
        assert quit_prefix["complete"] is False
        assert quit_prefix["finalized_through"] == frame - 1
        assert quit_prefix["discarded_tail_frames"] == 2
        assert reports["game-with-tail.slp"]["status"] == "unsupported"
        quit_with_tail_result = archive.read("quit-with-tail.slp")

    replay = tmp_path / "prefix.slp"
    replay.write_bytes(new_raw)
    game = _read_slippi(str(replay), False)
    assert game.end is None
    assert game.frames.field("id").to_pylist() == list(range(-123, frame + 1))
    old_rows = _post_rows(raw, sizes, count)
    new_rows = _post_rows(new_raw, *_sizes(new_raw))
    assert new_rows.keys() == {key for key in old_rows if key[0] <= frame}
    assert all(row.startswith(old_rows[key]) for key, row in new_rows.items())

    replay.write_bytes(quit_result)
    game = _read_slippi(str(replay), False)
    assert game.end is None
    assert game.metadata == {"lastFrame": frame, "playedOn": "dolphin"}
    assert game.frames.field("id").to_pylist() == list(range(-123, frame + 1))
    assert _post_rows(quit_result, *_sizes(quit_result)) == new_rows

    replay.write_bytes(rolled_back_result)
    game = _read_slippi(str(replay), False)
    assert game.end is None
    assert game.metadata == {"lastFrame": frame, "playedOn": "dolphin"}
    assert game.frames.field("id").to_pylist() == list(range(-123, frame + 1))
    assert _post_rows(rolled_back_result, *_sizes(rolled_back_result)) == new_rows

    replay.write_bytes(trimmed)
    game = _read_slippi(str(replay), False)
    assert game.end is None
    assert game.metadata == {"lastFrame": frame - 1, "playedOn": "dolphin"}
    assert game.frames.field("id").to_pylist() == list(range(-123, frame))
    trimmed_rows = _post_rows(trimmed, *_sizes(trimmed))
    assert trimmed_rows == {key: row for key, row in new_rows.items() if key[0] < frame}
    replay.write_bytes(quit_with_tail_result)
    game = _read_slippi(str(replay), False)
    assert game.end["method"] == "NoContest" and game.end["lras_initiator"] == "P2"
    assert game.metadata["lastFrame"] == frame - 1
    assert game.frames.field("id").to_pylist() == list(range(-123, frame))
    assert _post_rows(quit_with_tail_result, *_sizes(quit_with_tail_result)) == trimmed_rows
    original_end = replay_events(quit_with_tail)[2][0]
    regenerated_end = replay_events(quit_with_tail_result)[2][0]
    size = 1 + sizes[0x39]
    assert quit_with_tail_result[regenerated_end:regenerated_end + size] == (
        quit_with_tail[original_end:original_end + size]
    )
    trimmed_end = 15 + int.from_bytes(trimmed[11:15], "big")
    assert struct.unpack_from(">Bii", trimmed, trimmed_end - 9) == (0x3C, frame - 1, frame - 1)

    recorded_end = 15 + int.from_bytes(new_raw[11:15], "big")
    already_recorded = bytearray(new_raw[:recorded_end])
    struct.pack_into(">i", already_recorded, recorded_end - 4, frame - 1)
    already_recorded.extend(full_file[end:])
    source = tmp_path / "stored.zip"
    output = tmp_path / "stored-prefix.zip"
    with ZipFile(source, "w") as archive:
        archive.writestr("stored.slp", already_recorded)
    result = regenerate_zip(source, output, workers=1, cores=())
    assert result["outcomes"] == {"already_recorded": 1}
    with ZipFile(output) as archive:
        assert archive.read("stored.slp") == trimmed


def test_regenerate_last_stock_ko_without_game_end(tmp_path, falcon_recording, monkeypatch):
    raw, _ = falcon_recording
    sizes, count = _sizes(raw)
    end = 15 + int.from_bytes(raw[11:15], "big")
    last_bookend = end - 1 - sizes[0x39]
    assert raw[last_bookend] == 0x39
    assert struct.unpack_from(">Bii", raw, last_bookend - 9) == (0x3C, 10597, 10597)
    missing_end = (raw[:11] + struct.pack(">I", last_bookend - 15)
                   + raw[15:last_bookend] + raw[end:])
    record = {"sha256_slp": hashlib.sha256(missing_end).hexdigest(),
              "reasons": ["incomplete-history"]}
    monkeypatch.setattr("tools.validation.admission.evidence", lambda: {"excluded": [record]})

    # The last completed frame may be re-recorded after a speculative frame.
    pos = 17 + 3 * count
    while pos < last_bookend:
        if raw[pos] == 0x3A:
            start = pos
        pos += 1 + sizes[raw[pos]]
    future = (b"\x3a" + struct.pack(">i", 10598) + bytes(sizes[0x3A] - 4)
              + struct.pack(">Bii", 0x3C, 10598, 10597))
    first_end = raw[last_bookend:end]
    rolled_back = (raw[:11] + struct.pack(">I", end - 15 + len(future) + len(first_end))
                   + raw[15:start] + first_end + future + raw[start:])
    bookend_ack = len(rolled_back) - (len(raw) - last_bookend) - 4
    delayed_ack = (rolled_back[:bookend_ack] + struct.pack(">i", 10595)
                   + rolled_back[bookend_ack + 4:])

    source, output = tmp_path / "source.zip", tmp_path / "output.zip"
    with ZipFile(source, "w") as archive:
        archive.writestr("missing-end.slp", missing_end)
        archive.writestr("rolled-back.slp", rolled_back)
        archive.writestr("delayed-ack.slp", delayed_ack)

    assert regenerate_zip(source, output, workers=1, cores=())["outcomes"] == {"regenerated": 3}
    with ZipFile(output) as archive:
        missing, complete, unacknowledged = map(json.loads, archive.read("regeneration.jsonl").splitlines())
        assert missing["game_end"] == "missing" and missing["winner"] == "P2"
        assert complete["finalized_through"] == 10597 and complete["discarded_tail_frames"] == 1
        assert complete["discarded_duplicate_game_ends"] == 1
        assert unacknowledged["finalized_through"] == 10597
        assert unacknowledged["discarded_tail_frames"] == 1 and unacknowledged.get("complete", True)
        updated = archive.read("missing-end.slp")
        ended = archive.read("rolled-back.slp")
        assert archive.read("delayed-ack.slp") == ended
    replay = tmp_path / "missing-end.slp"
    replay.write_bytes(updated)
    game = _read_slippi(str(replay), False)
    assert game.end is None
    assert game.frames.field("id")[-1].as_py() == 10597
    updated_end = 15 + int.from_bytes(updated[11:15], "big")
    assert updated[updated_end:] == raw[end:]

    assert ended[15:] == updated[15:updated_end] + raw[last_bookend:]
    replay.write_bytes(ended)
    game = _read_slippi(str(replay), False)
    assert game.end["method"] == "Game" and game.frames.field("id")[-1].as_py() == 10597


def test_movement_tolerance_only_accepts_small_movement_differences(tmp_path, falcon_recording):
    raw, _ = falcon_recording
    sizes, count = _sizes(raw)
    small_move = bytearray(raw)
    large_move = bytearray(raw)
    stock_change = bytearray(raw)
    action_change = bytearray(raw)
    pos = 17 + count * 3
    end = 15 + int.from_bytes(raw[11:15], "big")
    while pos < end:
        cmd = raw[pos]
        if cmd == POST_FRAME and struct.unpack_from(">iBB", raw, pos + 1) == (0, 0, 0):
            x = struct.unpack_from(">f", raw, pos + 0x0A)[0]
            struct.pack_into(">f", small_move, pos + 0x0A, x + 0.0001)
            struct.pack_into(">f", large_move, pos + 0x0A, x + 0.0004)
            stock_change[pos + 0x21] -= 1
            action = struct.unpack_from(">H", raw, pos + 8)[0]
            struct.pack_into(">H", action_change, pos + 8, action + 1)
        pos += 1 + sizes[cmd]

    source = tmp_path / "movement.zip"
    with ZipFile(source, "w") as archive:
        archive.writestr("small-move.slp", small_move)
        archive.writestr("large-move.slp", large_move)
        archive.writestr("stock-change.slp", stock_change)
        archive.writestr("action-change.slp", action_change)
    strict = regenerate_zip(source, tmp_path / "strict.zip", workers=2, cores=(), relaxed_floats=False)
    assert strict["outcomes"] == {"diverged": 4}

    destination = tmp_path / "relaxed.zip"
    relaxed = regenerate_zip(source, destination, workers=2, cores=())
    assert relaxed["outcomes"] == {"regenerated_with_tolerance": 1, "diverged": 3}
    with ZipFile(destination) as archive:
        assert set(archive.namelist()) == {"small-move.slp", "regeneration.jsonl"}
        manifest = {row["member"]: row
                    for row in map(json.loads, archive.read("regeneration.jsonl").splitlines())}
        assert manifest["small-move.slp"]["tolerated_values"] == 1
        output = archive.read("small-move.slp")
    new_sizes, new_count = _sizes(output)
    assert _post_rows(output, new_sizes, new_count)[0, 0, 0].startswith(
        _post_rows(small_move, sizes, count)[0, 0, 0]
    )


def test_split_fma_regeneration_requires_an_exact_replay(tmp_path):
    if not NATIVE.is_file() or not NATIVE_BINARY.is_file():
        pytest.skip("native replay validation artifacts are unavailable")
    recording = ROOT / "replays/validation/icies/master-diamond-52318ed052aa47b823e4d641.slpz"
    raw = decompress_slpz(recording.read_bytes())
    end = 15 + int.from_bytes(raw[11:15], "big")
    # The anonymized online recording has an empty metadata object.
    assert raw[end:] == b"U\x08metadata{}}"
    sizes, count = _sizes(raw)
    action_change = bytearray(raw)
    pos = 17 + count * 3
    while pos < end:
        cmd = raw[pos]
        if cmd == POST_FRAME and struct.unpack_from(">iBB", raw, pos + 1) == (0, 0, 0):
            action = struct.unpack_from(">H", raw, pos + 8)[0]
            struct.pack_into(">H", action_change, pos + 8, action + 1)
        pos += 1 + sizes[cmd]
    assert action_change != raw

    source = tmp_path / "source.zip"
    destination = tmp_path / "regenerated.zip"
    with ZipFile(source, "w") as archive:
        archive.writestr("original.slp", raw)
        archive.writestr("action-change.slp", action_change)
    result = regenerate_zip(source, destination, workers=2, cores=())
    assert result["outcomes"] == {"regenerated": 1, "diverged": 1}
    with ZipFile(destination) as archive:
        assert set(archive.namelist()) == {"original.slp", "regeneration.jsonl"}
        manifest = {row["member"]: row
                    for row in map(json.loads, archive.read("regeneration.jsonl").splitlines())}
        assert manifest["original.slp"]["jit_arithmetic"] == "split-fma"
        assert "tolerated_values" not in manifest["original.slp"]


def test_uninitialized_lcancel_only_on_transform_frame(tmp_path):
    if not NATIVE.is_file() or not NATIVE_BINARY.is_file():
        pytest.skip("native replay validation artifacts are unavailable")
    replay = ROOT / "replays/validation/ness/2025-11_Game_20251124T141214.slpz"
    raw = decompress_slpz(replay.read_bytes())
    sizes, count = _sizes(raw)
    uninitialized = bytearray(raw)
    valid_status = bytearray(raw)
    next_frame = bytearray(raw)
    pos = 17 + count * 3
    end = 15 + int.from_bytes(raw[11:15], "big")
    while pos < end:
        cmd = raw[pos]
        if cmd == POST_FRAME:
            frame, port, follower, character = struct.unpack_from(">iBBB", raw, pos + 1)
            if (frame, port, follower, character) == (5491, 0, 0, 19):
                uninitialized[pos + 0x33] = 80
                valid_status[pos + 0x33] = 1
            elif (frame, port, follower, character) == (5492, 0, 0, 19):
                next_frame[pos + 0x33] = 80
        pos += 1 + sizes[cmd]

    source = tmp_path / "source.zip"
    with ZipFile(source, "w") as archive:
        archive.writestr("uninitialized.slp", uninitialized)
        archive.writestr("valid-status.slp", valid_status)
        archive.writestr("next-frame.slp", next_frame)
    strict = regenerate_zip(source, tmp_path / "strict.zip", workers=2, cores=(), relaxed_floats=False)
    assert strict["outcomes"] == {"diverged": 3}

    destination = tmp_path / "relaxed.zip"
    relaxed = regenerate_zip(source, destination, workers=2, cores=())
    assert relaxed["outcomes"] == {"regenerated_with_tolerance": 1, "diverged": 2}
    with ZipFile(destination) as archive:
        output = archive.read("uninitialized.slp")
    new_sizes, new_count = _sizes(output)
    post = _post_rows(output, new_sizes, new_count)[5491, 0, 0]
    assert post[0x33] == 80


def _stamp_fixture(version, post_size=92):
    payloads = bytes([0x35, 7, 0x36, 0, 8, 0x38, 0, post_size])
    events = payloads + bytes([0x36, *version, 0, 1, 2, 3, 4])
    return b"{U\x03raw[$U#l" + struct.pack(">I", len(events)) + events + b"U\x08metadata{}}"


@pytest.mark.parametrize("version", [(3, 18, 0), (3, 19, 0), (3, 19, 1)])
def test_stamp_version_labels_backfilled_318_and_319(version):
    raw = _stamp_fixture(version)
    stamped, source = regenerate_replays._stamp_stored_state_version(raw)
    assert source == version
    start = 17 + 3 * 2
    assert stamped[start + 1:start + 4] == bytes((3, 20, 0))
    assert stamped[:start + 1] == raw[:start + 1] and stamped[start + 4:] == raw[start + 4:]


@pytest.mark.parametrize("version", [(3, 9, 0), (3, 17, 0), (3, 20, 0)])
def test_stamp_version_keeps_other_versions(version):
    raw = _stamp_fixture(version)
    assert regenerate_replays._stamp_stored_state_version(raw) == (raw, None)


def test_stamp_version_requires_the_stored_state_layout():
    with pytest.raises(ValueError, match="stored-state Post-Frame layout"):
        regenerate_replays._stamp_stored_state_version(_stamp_fixture((3, 19, 0), post_size=84))
