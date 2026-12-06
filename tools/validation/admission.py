"""Capture eligibility for the strict replay gate (not mismatch classification)."""
from __future__ import annotations

import hashlib
import json
import math
import struct
from functools import lru_cache
from pathlib import Path

import numpy as np
import pyarrow as pa

from tools.validation.slpz import RAW_HEADER, _event_sizes


ROOT = Path(__file__).resolve().parents[2]
EVIDENCE = ROOT / "agent_docs/validation/replay_admission.json"
CSTICK_AXES = {"raw_analog_cstick_x", "raw_analog_cstick_y"}
RAW_AXES = {"raw_analog_x", "raw_analog_y"} | CSTICK_AXES
PROCESSED_INPUTS = {"joystick", "cstick", "triggers", "buttons", "random_seed"}
PHYSICAL_INPUTS = {"buttons_physical", "triggers_physical"}
REPLAY_PLATFORMS = {"dolphin", "mainline dolphin", "nintendont", "network"}
# Online/Core/BrawlOffscreenDamage.asm. The build at 8090226 predates the
# Home-Run Contest exemption (c6908d0), which does not affect VS mode.
# Later builds differ in their register-save prologue and epilogue.
OFFSCREEN_PRE_HOMERUN = "6e6ca8eecb6de177f339d5d76ea514401439cbde5d4626d3d887b840e1c72edc"
# Early Slippi 3.6 captures use Player_LoadPlayerCoords at 0x800326CC.
OFFSCREEN_PLAYER_POS = "f6faae595d05061597d1d827b9adcfeb74a52b22e1595277f51981efa5ff250a"
SCREEN_KO_FREEZE_HOOKS = (0xC20D4C1C, 0xC20D4D68, 0xC2080E80)
OFFSCREEN_BODIES = {
    OFFSCREEN_PLAYER_POS,
    OFFSCREEN_PRE_HOMERUN,
    "b000b6d61152440d954376a726377eb1411dd1fc0e117e325fbebeed96b2accf",
    "620a47b16ef11f9ac3e844ad7df1a7eece6d10526629c4e4f88f262cdc66f16c",
}


# External/PreventWobbling: four-hit singles limit and CaptureWait resets.
# Hash instruction bodies only; the Gecko return branch is relocated.
PREVENT_WOBBLING_BODIES = {
    0xC208F090: (496, "d5382be0df327bcfc7e379903064a02fd12a9b42c0d6c94917c3f1ef4df080c5"),
    0xC20DB880: (32, "db2d14ce9fed80a7a34ac9fb911097d3e6b5a624fb2c58df662accea793da60f"),
    0xC20DBBD4: (32, "db2d14ce9fed80a7a34ac9fb911097d3e6b5a624fb2c58df662accea793da60f"),
}
# The pre-3fc22e7 three-hit patch checks for Popo leading Nana.
LEGACY_PREVENT_WOBBLING_BODIES = {
    0xC20DA9DC: (32, "9c41fd80ff74e8ef644b625460b78e36da283ec3bf936f1a155a74c89b295872"),
    0xC208F090: (240, "397392b927ef5e8d004198a60f854813a9517ab4067e946a9897e3cb594a794e"),
}

# Slippi ASM 8090226, eb25950 and 9eff55f Output/Netplay/GALE01r2.ini.
# These UCF 0.8 mechanics consume raw main-stick X and processed axes.
UCF_08_BODIES = {
    0xC20C9A44: {
        "fc23f0ca27fe46320eda0ff222d35615b47bb76166e016c8e16adc424a14cc62",
        "b7df39bd809882969cfd2b464a4ae0018bf9a20e0738ef420edb17dc7ff02e0e",
    },
    0xC20998A4: {
        "253fdcdfc5b492557865d5ee73208e7ebe9ad4aa314c03f39c5a500fc6e65908",
        "f12ab1dfb51574be5bbc5e5ef7aba4e313386e94de2a3ee697eb29402224ab2e",
    },
    0xC20908F4: {
        "b54b7a8c5295b8e7167b6f049084350fe616d004e36646ee5cb5afbacdf6ed8c",
        "366450d63b99b8a454fb1c4d41ba5930af017d6c74681fcec01971f173e1697a",
    },
}
# These hooks consume raw main-stick Y or C-stick axes. The older
# processed-stick shield-drop extensions do not require those lanes.
UCF_084_RAW_INPUT_HOOKS = {0xC206B460, 0xC208E54C, 0xC2093294}
UCF_LEGACY_EXTENDED_DROP = "e1d9cb17a5d22528a13d8d712b49d301ae36b87f5cc866fdb84f062d3b60fc00"
# Slippi ASM 2e617e8, Output/Netplay/GALE01r2.ini. UCF 0.74 uses raw
# main-stick X and processed axes, with no tumble hook.
UCF_074_BODIES = {
    0xC20C9A44: "1449c21de55576f0a17e5ee335cb5e577a9aaf0adb82f20898f6b70d89874351",
    0xC20998A4: "047bfb94dad472c9c7e37929836a58973440d6e030ad9551bbebb2246d668b72",
}


def legacy_ucf_profile(codes: dict[int, bytes]) -> str | None:
    if UCF_084_RAW_INPUT_HOOKS.intersection(codes):
        return None
    extended_drop = codes.get(0xC209A0B8)
    if extended_drop is not None and (
        hashlib.sha256(extended_drop[8:-4]).hexdigest() !=
        UCF_LEGACY_EXTENDED_DROP or
        int.from_bytes(extended_drop[-4:], "big") & 0xFC000003 != 0x48000000
    ):
        return None
    bodies = {}
    for address in UCF_08_BODIES.keys() & codes.keys():
        patch = codes[address]
        if int.from_bytes(patch[-4:], "big") & 0xFC000003 == 0x48000000:
            bodies[address] = hashlib.sha256(patch[8:-4]).hexdigest()
    if all(bodies.get(address) in digests for address, digests in UCF_08_BODIES.items()):
        return "0.8"
    if 0xC20908F4 not in codes and bodies == UCF_074_BODIES:
        return "0.74"
    return None


def has_legacy_online_scene(codes: dict[int, bytes]) -> bool:
    # The 3.6 InitOnlinePlay hooks precede the Game Start scene fields.
    # refs/slippi-ssbm-asm/Online/Core/InitOnlinePlay.asm
    hook = codes.get(0xC216E748, b"")
    return (hashlib.sha256(hook[8:-4]).hexdigest() in (
        "30e9a17af5c188e8bca9aeaa8d635f63c91fa6d0316b4a863aa73e0599a8d56e",
        "1a1ad99e89d8ca543fafd1e2dd826ced36009ea00ed6508703790a7d28fddd5b",
    ) and int.from_bytes(hook[-4:], "big") & 0xFC000003 == 0x48000000)


def has_ucf_084_cardinals(codes: dict[int, bytes]) -> bool:
    # Slippi ASM 6d3e140, UCF Pad Buffer + 1.0 Cardinals. The recorded block
    # contains 48 bytes of mutable pad history after the first branch.
    patch = codes.get(0xC206B460, b"")
    return (len(patch) == 680 and
            hashlib.sha256(patch[8:12] + patch[60:-4]).hexdigest() ==
            "f1aa8cbb0b44918a5e59bdddfc233a11f206a9400c94092918ca937d0b62ea74" and
            int.from_bytes(patch[-4:], "big") & 0xFC000003 == 0x48000000)


@lru_cache(maxsize=1)
def evidence() -> dict:
    return json.loads(EVIDENCE.read_text())


def gecko_codes(raw: bytes) -> dict[int, bytes]:
    """Read direct and split Gecko events from the decoded SLP event stream."""
    return replay_events(raw)[0]


def replay_events(raw: bytes) -> tuple[dict[int, bytes], tuple[int, int] | None, list[int]]:
    """Read Gecko codes, the terminal bookend and Game End event offsets."""
    if len(raw) < 17 or raw[:11] != RAW_HEADER:
        raise ValueError("unsupported SLP event envelope")
    end = 15 + int.from_bytes(raw[11:15], "big")
    if end > len(raw):
        raise ValueError("truncated SLP event stream")
    sizes, count = _event_sizes(raw[15:min(end, 273)])
    position = 17 + 3 * count
    chunks = []
    last_bookend_end = 0
    endings = []
    while position < end:
        command = raw[position]
        size = sizes[command]
        if not size:
            raise ValueError(f"unexpected Slippi event 0x{command:02x} at byte {position}")
        next_position = position + 1 + size
        if next_position > end:
            raise ValueError("truncated SLP event stream")
        if command == 0x10:
            payload = raw[position + 1:next_position]
            if len(payload) >= 4 and payload[-2] == 0x3D:
                chunks.append(payload[:int.from_bytes(payload[-4:-2], "big")])
        elif command == 0x3D:
            chunks.append(raw[position + 1:next_position])
        elif command == 0x3C and size >= 8:
            last_bookend_end = next_position
        elif command == 0x39:
            endings.append(position)
        position = next_position
    tail = end
    for offset in reversed(endings):
        if offset + 1 + sizes[0x39] != tail:
            break
        tail = offset
    bookend = (struct.unpack_from(">ii", raw, tail - sizes[0x3C])
               if last_bookend_end == tail else None)
    codes = b"".join(chunks)
    if len(codes) % 8:
        raise ValueError("truncated Gecko block")
    result = {}
    position = 0
    while position < len(codes):
        address, value = struct.unpack_from(">II", codes, position)
        kind = (address >> 24) & 0xFE
        size = (8 + 8 * value if kind in (0xC0, 0xC2) else
                16 if kind == 8 else
                8 + (value + 7) // 8 * 8 if kind == 6 else 8)
        if position + size > len(codes):
            raise ValueError("truncated Gecko block")
        result[address] = codes[position:position + size]
        position += size
    return result, bookend, endings


def stadium_is_frozen(start: dict, codes: dict[int, bytes]) -> bool:
    # Before the toggle patch, online Slippi bypassed transformation logic
    # at 0x801d4578 while SendGameInfo still reported the console FSToggle.
    # Online/Core/PreventFileAlarms/FreezeStadium.asm (ccb59238).
    patch = codes.get(0xC21D4578, b"")
    legacy_frozen = (len(patch) == 32 and patch[8:-4] == bytes.fromhex(
        "ffe008903d80801d618c4fd87d8903a64e800420") and
        int.from_bytes(patch[-4:], "big") & 0xFC000003 == 0x48000000)
    return start.get("is_frozen_ps") is True or legacy_frozen


def has_starting_stock_override(codes: dict[int, bytes]) -> bool:
    # These hooks at the end of gmvs.c::fn_8016E730 overwrite the player
    # blocks' starting stocks after SendGameInfo records the match settings.
    patch = codes.get(0xC216E91C, b"")
    if len(patch) not in (160, 208) or int.from_bytes(patch[-4:], "big") & 0xFC000003 != 0x48000000:
        return False
    return hashlib.sha256(patch[8:-4]).hexdigest() in {
        # Fixed one stock.
        "ee53f474a2437a13378b5e81182450df322884140c3b4c351ad9310627793a5b",
        "79fd654c168900d737ef32b807ef873ddb5ab8f7d5963741c8acfbfe9a2bbf74",
        # Random per-port stocks from HSD_Randi (0x80380580).
        "934a28bd34e4002cdb26c044d2c938888d83680ccac7c6da3e8cd885539cc502",
        "c420938a93e646b43d3b0554ff99837f6c4357d44afaf22ac2e8125e4b07cc8f",
    }


# wire.h MSL_PATCH_*.
PATCH_FD_BACKGROUND_FROZEN = 1 << 0
PATCH_ALLOW_WOBBLING = 1 << 1
PATCH_RETAIL_SPAWNS = 1 << 2
PATCH_FAST_FALL_EFFECT = 1 << 3
PATCH_RESET_INTERRUPT = 1 << 5
PATCH_L_CANCEL_FLASH = 1 << 6
PATCH_STADIUM_MONITOR = 1 << 7
PATCH_UCF_08_SPOTDODGE = 1 << 8
PATCH_LEGACY_CAPTURE_START = 1 << 9
PATCH_STADIUM_PRELOAD = 1 << 10
PATCH_UCF_074 = 1 << 11
PATCH_UCF_SQUAT_REVERSE = 1 << 12
PATCH_UCF_LEGACY_EXTENDED_DROP = 1 << 13
PATCH_CROUCH_DASH_WINDOW = 1 << 14
PATCH_UCF_SQUAT_REVERSE_TWO_FRAMES = 1 << 15
PATCH_LEGACY_FD_TEAM_SPAWNS = 1 << 16
PATCH_OFFSCREEN_PLAYER_POS = 1 << 17
PATCH_FREEZE_GLITCH_FIX = 1 << 18

# External/NeutralSpawn/NeutralSpawn.asm before caf7fa3. The FD entry
# includes singles and teams, followed by the Battlefield stage ID.
LEGACY_FD_SPAWN_TABLE = struct.pack(
    ">II16fI", 0x4E800021, 32, -60, 10, 60, 10, -20, 10, 20, 10,
    -20, 10, -60, 10, 20, 10, 60, 10, 31,
)

STADIUM_MONITOR_PATCH = {
    0x041D2AC0: bytes.fromhex("041d2ac038a00000"),
    0x041D2AC8: bytes.fromhex("041d2ac838800000"),
    0x041D2B98: bytes.fromhex("041d2b9848000018"),
}

# Slippi Common/Preload Stadium Transformations.
STADIUM_PRELOAD_WRITES = {
    0x041D460C: bytes.fromhex("041d460c809f00ec"),
    0x041D4610: bytes.fromhex("041d46104800004c"),
    0x041D4724: bytes.fromhex("041d47244800003c"),
}
STADIUM_PRELOAD_HOOKS = {
    0xC21D14C8: (24, "38600000987f00f03ba00001"),
    0xC21D4F14: (24, "38600000987f00f0806db2d8"),
}
# Playback's copies of these hooks are guarded by PSPreloadToggle, which is
# restored over EXI and is absent from the recorded Game Start.
PLAYBACK_STADIUM_PRELOAD_BODIES = {
    0xC21D45EC: (224, "7aadf42f8ab05366e738c256de4a99d7bd900e3ef2975037f1de09c36641c29c"),
    0xC21D14C8: (40, "d2367fb34ab688e21d9f204b6a58d122c95b3a584e238d579137ac299e6644dc"),
    0xC21D4F14: (40, "67e996dd944260450a63f588805ebffca12d7b75cfef32d3415f271cf57a99e9"),
}


def has_playback_stadium_preload(codes: dict[int, bytes]) -> bool:
    for address, (size, digest) in PLAYBACK_STADIUM_PRELOAD_BODIES.items():
        hook = codes.get(address, b"")
        if (len(hook) != size or hashlib.sha256(hook[8:-4]).hexdigest() != digest or
                int.from_bytes(hook[-4:], "big") & 0xFC000003 != 0x48000000):
            return False
    return True


def whispy_patch(codes: dict[int, bytes]) -> int:
    """Return -1 if no Gecko list is available, otherwise the recorded setting."""
    if not codes:
        return -1
    patch = codes.get(0xC208653C)
    if patch is None:
        return 0
    # Online/Core/WhispyBlowDirFix at 0x8008653c also affects item spawn
    # direction through ftLib_800864A8.
    if (len(patch) != 56 or hashlib.sha256(patch[8:-4]).hexdigest() !=
            "af4349210f7c59046e021bda981813dd3d5ef641ec6fc9d3afd76cb63b6cc79c" or
            int.from_bytes(patch[-4:], "big") & 0xFC000003 != 0x48000000):
        raise ValueError("unsupported-whispy-direction-patch")
    return 1


def has_unfrozen_screen_ko(codes: dict[int, bytes]) -> bool:
    # The pre-c6908d0 recordings can predate bdfef2c. The three hooks in
    # Online/Core/FreezeDeadUpFallPhysics move the camera position and fall
    # velocity off the fighter's physics state.
    offscreen = codes.get(0xC206A880, b"")
    return (not any(address in codes for address in SCREEN_KO_FREEZE_HOOKS) and
            hashlib.sha256(offscreen[8:-4]).hexdigest() in {OFFSCREEN_PLAYER_POS, OFFSCREEN_PRE_HOMERUN})


def legacy_stadium_monitor_view(codes: dict[int, bytes]) -> str | None:
    # Common/PSCameraIndependentMonitor replaces the original viewport test.
    if 0xC21D24FC in codes:
        return None
    patch = codes.get(0xC236A4A8)
    if patch is None:
        return "retail"
    # These revisions of Overwrite CObj Values both scale by 320 / 219.
    if (hashlib.sha256(patch[8:-4]).hexdigest() not in {
            "0096208cb6ba84a03805e4487000148b3d727f448da5fb344d8950662d288acd",
            "1a70bb2e071bb3ac7f27c2ebc2e770ac92a94130c0419abf6fd322c4a3f8a2d6",
    } or
            int.from_bytes(patch[-4:], "big") & 0xFC000003 != 0x48000000):
        raise ValueError("unsupported-stadium-monitor-view")
    return "widescreen"


def slippi_patches(codes: dict[int, bytes], *, stage_id: int | None = None,
                   allow_unused_legacy_wobble: bool = False) -> int:
    """Identify supported Slippi patches from their recorded instructions."""
    patches = 0
    ucf_profile = legacy_ucf_profile(codes)
    if ucf_profile == "0.74":
        patches |= PATCH_UCF_074
    if ucf_profile == "0.8":
        if 0xC209A0B8 in codes:
            patches |= PATCH_UCF_LEGACY_EXTENDED_DROP
        # UCF DBOOC SquatRv Fix.asm uses two words of mutable scratch.
        squat_reverse = codes.get(0xC20D65EC, b"")
        if (len(squat_reverse) == 136 and
                int.from_bytes(squat_reverse[-4:], "big") & 0xFC000003 == 0x48000000):
            digest = hashlib.sha256(squat_reverse[8:24] + squat_reverse[32:-8]).hexdigest()
            if digest in {
                "094c0e19e97b522543bc74943df2228587f4c6a99ab0f9f7a0933b7584c5a864",
                "bb150d27da6693f0f6cce6ae381b811fd6d25c271c01cb538c7f29aec485fd34",
            }:
                patches |= PATCH_UCF_SQUAT_REVERSE
            elif digest == "08262bc5e8cd385a16cdd1d4dfc779470c616d0120d034879a59f7aee53dd651":
                patches |= PATCH_UCF_SQUAT_REVERSE_TWO_FRAMES
    spotdodge = codes.get(0xC20998A4, b"")
    # The 240-byte hook keeps the 0.8 float rim test with the newer UCF bundle.
    if (len(spotdodge) == 248 and hashlib.sha256(spotdodge[8:-4]).hexdigest() ==
            "1315df92c5a5b48e9fd424f75d1b7a32d559c728f9481c7802cc5484ff726ceb" and
            int.from_bytes(spotdodge[-4:], "big") & 0xFC000003 == 0x48000000):
        patches |= PATCH_UCF_08_SPOTDODGE
    if codes.get(0x0421AAE4, b"")[4:8] == bytes.fromhex("60000000"):
        patches |= PATCH_FD_BACKGROUND_FROZEN
    # External/FreezeGlitchFix/FreezeGlitchFix.asm, in the netplay and console
    # lists: a nop over Nana's unlink in ftNn_Init_80123954.
    if codes.get(0x041239A8, b"")[4:8] == bytes.fromhex("60000000"):
        patches |= PATCH_FREEZE_GLITCH_FIX
    crouch_dash = codes.get(0xC20CA0D0, b"")
    if (crouch_dash[8:-4] == bytes.fromhex("8006004080e500102c0700284082000838000003") and
            int.from_bytes(crouch_dash[-4:], "big") & 0xFC000003 == 0x48000000):
        patches |= PATCH_CROUCH_DASH_WINDOW
    legacy_wobble = 0xC20DA9DC in codes
    wobble_bodies = LEGACY_PREVENT_WOBBLING_BODIES if legacy_wobble else PREVENT_WOBBLING_BODIES
    if legacy_wobble and (not allow_unused_legacy_wobble or
                          0xC20DB880 in codes or 0xC20DBBD4 in codes):
        raise ValueError("unsupported-prevent-wobbling-patch")
    if any(address in codes for address in wobble_bodies):
        for address, (size, digest) in wobble_bodies.items():
            patch = codes.get(address, b"")
            if (len(patch) != size or
                    hashlib.sha256(patch[8:-4]).hexdigest() != digest or
                    int.from_bytes(patch[-4:], "big") & 0xFC000003 != 0x48000000):
                raise ValueError("unsupported-prevent-wobbling-patch")
        if legacy_wobble:
            patches |= PATCH_ALLOW_WOBBLING | PATCH_LEGACY_CAPTURE_START
    elif codes:
        patches |= PATCH_ALLOW_WOBBLING
    if codes and 0xC216E510 not in codes:
        patches |= PATCH_RETAIL_SPAWNS
    elif LEGACY_FD_SPAWN_TABLE in codes.get(0xC216E510, b"")[8:-4]:
        patches |= PATCH_LEGACY_FD_TEAM_SPAWNS
    patch = codes.get(0xC207D5A0)
    if patch is not None:
        if (len(patch) != 120 or hashlib.sha256(patch[8:-4]).hexdigest() !=
                "f4cdcc3652437230294e27613dc690913bf3615a869db1058758cc54d2678446" or
                int.from_bytes(patch[-4:], "big") & 0xFC000003 != 0x48000000):
            raise ValueError("unsupported-fast-fall-effect-patch")
        patches |= PATCH_FAST_FALL_EFFECT
    patch = codes.get(0xC2069774)
    if patch is not None:
        if (len(patch) != 32 or patch[8:-4] != bytes.fromhex(
                "981a2218881a22183880000050803e30981a2218") or
                int.from_bytes(patch[-4:], "big") & 0xFC000003 != 0x48000000):
            raise ValueError("unsupported-interrupt-reset-patch")
        patches |= PATCH_RESET_INTERRUPT
    patch = codes.get(0xC208D698, b"")
    if (len(patch) == 72 and patch[8:-4] == bytes.fromhex(
            "7c0500004080001cc06600e8ec611824fc60181ed861002880e1002c48000010"
            "fc60081ed861002880e1002c8103002c90e823407c05000060000000") and
            int.from_bytes(patch[-4:], "big") & 0xFC000003 == 0x48000000):
        patches |= PATCH_L_CANCEL_FLASH
    if any(address in codes for address in STADIUM_MONITOR_PATCH):
        if not all(codes.get(address) == patch for address, patch in STADIUM_MONITOR_PATCH.items()):
            raise ValueError("unsupported-stadium-monitor-patch")
        patches |= PATCH_STADIUM_MONITOR
    preload = codes.get(0xC21D45EC)
    if preload is not None and stage_id in (None, 3) and not has_playback_stadium_preload(codes):
        if (len(preload) != 208 or hashlib.sha256(preload[8:-4]).hexdigest() !=
                "99b2c6a916768d0465acc14d281aa3b921b917d2d6461ba734474fdb35543806" or
                int.from_bytes(preload[-4:], "big") & 0xFC000003 != 0x48000000 or
                any(codes.get(address) != write for address, write in STADIUM_PRELOAD_WRITES.items())):
            raise ValueError("unsupported-stadium-preload-patch")
        for address, (size, body) in STADIUM_PRELOAD_HOOKS.items():
            hook = codes.get(address, b"")
            if (len(hook) != size or hook[8:-4] != bytes.fromhex(body) or
                    int.from_bytes(hook[-4:], "big") & 0xFC000003 != 0x48000000):
                raise ValueError("unsupported-stadium-preload-patch")
        patches |= PATCH_STADIUM_PRELOAD
    offscreen = codes.get(0xC206A880, b"")
    if (len(offscreen) == 192 and hashlib.sha256(offscreen[8:-4]).hexdigest() == OFFSCREEN_PLAYER_POS and
            int.from_bytes(offscreen[-4:], "big") & 0xFC000003 == 0x48000000):
        patches |= PATCH_OFFSCREEN_PLAYER_POS
    return patches


def capture_issues(game, raw: bytes, *, played_on: str | None = None,
                   fnmsubs_profile: str | None = None,
                   jit_arithmetic: str | None = None,
                   codes: dict[int, bytes] | None = None,
                   allow_legacy_ucf: bool = False,
                   allow_missing_cstick: bool = False,
                   allow_missing_game_end: bool = False,
                   allow_vanilla_magnifier: bool = False,
                   allow_unused_legacy_wobble: bool = False,
                   finalized_through: int | None = None) -> list[str]:
    """Return property violations without running or consulting simulator output."""
    issues = []
    identity = hashlib.sha256(raw).hexdigest()
    record = next((r for r in evidence()["excluded"] if r["sha256_slp"] == identity), None)
    if codes is None:
        codes = gecko_codes(raw)
    legacy_profile = legacy_ucf_profile(codes) if allow_legacy_ucf else None
    legacy_ucf = legacy_profile is not None
    if record is not None:
        # Recheck these against the requested UCF profile and frame range.
        recheck = set()
        if legacy_ucf or allow_missing_cstick:
            recheck.add("missing-recorded-inputs")
        if allow_missing_game_end and game.end is None:
            recheck.add("incomplete-history")
        if allow_vanilla_magnifier:
            recheck.add("vanilla-magnifier")
        issues.extend(reason for reason in record["reasons"] if reason not in recheck)
    raw_axes = {"raw_analog_x"} if legacy_ucf else RAW_AXES
    try:
        slippi_patches(codes, stage_id=game.start.get("stage"),
                       allow_unused_legacy_wobble=allow_unused_legacy_wobble)
    except ValueError as exc:
        issues.append(str(exc))
    # This VS initialization hook sets StartMeleeRules.item_freq to 2 and
    # enables all items after Game Start records the unmodified settings.
    item_override = codes.get(0xC216E774, b"")
    if (len(item_override) == 64 and hashlib.sha256(item_override[8:-4]).hexdigest() ==
            "5ff8ff57ee49cfec0e58c44aab0178ed87a9ffa9314b73471b9564d6821689a2" and
            int.from_bytes(item_override[-4:], "big") & 0xFC000003 == 0x48000000):
        issues.append("custom-item-spawns")
    # Older VS initialization hooks at the same site can turn on items or
    # apply the retail Giant rules after the recorder captures Game Start.
    vs_override = codes.get(0xC216E750, b"")
    if int.from_bytes(vs_override[-4:], "big") & 0xFC000003 == 0x48000000:
        digest = hashlib.sha256(vs_override[8:-4]).hexdigest()
        if digest in (
            "4c38d71397669e72fe319ad9ab8fa32804d32dc951b0e4db0be6960f4e8db4e4",
            "d92d3236270125b67bb15b8d1fea416e15e55c3e0143db0c3454bde2ea186e0c",
        ):
            issues.append("custom-item-spawns")
        elif digest == "fcb3b9c07f9f7ba5f5fac2f88ab16446165b8d559fdf894288042745cae2f871":
            # refs/melee/src/melee/gm/gmgiant.c::fn_801B9060
            issues.append("giant-mode")
    offscreen = codes.get(0xC206A880)
    if offscreen is None and not allow_vanilla_magnifier:
        issues.append("vanilla-magnifier")
    elif offscreen is not None and (hashlib.sha256(offscreen[8:-4]).hexdigest() not in OFFSCREEN_BODIES or
          int.from_bytes(offscreen[-4:], "big") & 0xFC000003 != 0x48000000):
        issues.append("unreviewed-offscreen-patch")

    start = game.start
    timer = start.get("timer")
    if (start.get("stage") not in {2, 3, 8, 28, 31, 32} or
        start.get("is_pal") is not False or
        start.get("is_raining_bombs") is not False or
        start.get("item_spawn_frequency") != -1 or
        not math.isfinite(start.get("damage_ratio", float("nan"))) or
        start.get("damage_ratio", 0) <= 0 or
        start.get("bitfield") not in ([50, 0, 134, 76], [50, 0, 142, 76],
                                      [50, 1, 134, 76], [50, 1, 142, 76])):
        issues.append("unsupported-settings")
    players = start["players"]
    # These writes replace the full-charge check in ftSs_Init_UnkMotionStates4
    # with a load from special attributes and a store to Samus's charge.
    if (codes.get(0x04128660) == bytes.fromhex("0412866081e4009c") and
            codes.get(0x04128664) == bytes.fromhex("0412866491e32230") and
            any(player["character"] == 16 for player in players)):
        issues.append("custom-samus-charge")
    if len(players) not in (2, 3, 4) or (len(players) > 2 and not start.get("is_teams")):
        issues.append("unsupported-settings")
    for player in players:
        ucf = player.get("ucf")
        # UCF 0.74 checks the recorded toggle on each controller port.
        no_controller_fix = (ucf == {"dash_back": None, "shield_drop": None} and
                             (player.get("type") == "Cpu" or legacy_profile == "0.74"))
        if (player.get("character") not in range(26) or
            player.get("type") not in ("Human", "Cpu") or
            player.get("stocks") not in range(1, 256) or player.get("handicap") not in range(1, 10) or
            player.get("damage_start") not in range(256) or player.get("damage_spawn") != 0 or
            any(player.get(key) != 1 for key in ("offense_ratio", "defense_ratio", "model_scale")) or
            (not no_controller_fix and ucf != {"dash_back": "Ucf", "shield_drop": "Ucf"})):
            issues.append("unsupported-settings")
        if player.get("type") == "Cpu" and player.get("cpu_level") not in range(1, 10):
            issues.append("missing-cpu-level")
    platform = played_on or game.metadata.get("playedOn")
    if platform not in REPLAY_PLATFORMS:
        issues.append("unestablished-arithmetic")
    if fnmsubs_profile is not None:
        profiles = json.loads((ROOT / "agent_docs/validation/arithmetic_provenance.json").read_text())
        if not any(r["sha256_slp"] == identity and r.get("fnmsubs_profile") == fnmsubs_profile
                   for r in profiles["captures"]):
            issues.append("unestablished-arithmetic")
    # The recording does not encode its double-FMA semantics. An override
    # needs reviewed arithmetic evidence, not an inferred CPU identity.
    if jit_arithmetic not in (None, "fma"):
        profiles = json.loads((ROOT / "agent_docs/validation/arithmetic_provenance.json").read_text())
        if not any(r["sha256_slp"] == identity and r.get("jit_arithmetic") == jit_arithmetic
                   for r in profiles["captures"]):
            issues.append("unestablished-arithmetic")

    ids = game.frames.field("id").to_numpy(zero_copy_only=False)
    _, reversed_rows = np.unique(ids[::-1], return_index=True)
    rows = np.sort(len(ids) - 1 - reversed_rows)
    frames = ids[rows]
    last_recorded = int(frames.max()) if len(frames) else None
    valid_last_frames = {None, last_recorded, finalized_through}
    if finalized_through is not None:
        # Rollback can leave speculative frames ahead of the final bookend.
        if len(ids):
            valid_last_frames.add(int(ids[-1]))
        frames = frames[frames <= finalized_through]
    if (len(frames) < 2 or frames[0] != -123 or np.any(np.diff(frames) != 1) or
        (game.end is None and not allow_missing_game_end) or
        game.metadata.get("lastFrame") not in valid_last_frames or
        (finalized_through is not None and frames[-1] != finalized_through)):
        issues.append("incomplete-history")
    if timer != 480:
        end = game.end or {}
        method = end.get("method")
        quit_port = end.get("lras_initiator")
        if timer not in range(1, 2**32) or len(frames) < 2:
            issues.append("unsupported-settings")
        else:
            end_frame = int(frames[-1])
            ended_early = (end_frame - int(frames[0]) < 60 * timer and
                           (method == "Game" or (method == "NoContest" and
                            any(p["port"] == quit_port for p in players))))
            # NTSC singles records expiry at the configured countdown
            # in 60 Hz frames. See gmvs.c::fn_8016CD98 and gm_GetMatchOutcome.
            timed_out = (method == "Time" and end_frame == 60 * timer and
                         start.get("scene", {}).get("major") in (2, 8, 14) and
                         len(players) == 2 and not start.get("is_teams"))
            prefix = (allow_missing_game_end and game.end is None and end_frame < 60 * timer)
            if not (ended_early or timed_out or prefix):
                issues.append("unsupported-settings")
    ports = game.frames.field("ports")
    for player in players:
        port = player["port"]
        if port not in ports.type.names:
            issues.append("incomplete-history")
            continue
        entity = ports.field(port)
        for role in entity.type.names:
            fighter = entity.field(role)
            pre, post = fighter.field("pre"), fighter.field("post")
            valid = (fighter.is_valid().to_numpy(zero_copy_only=False) &
                     post.is_valid().to_numpy(zero_copy_only=False) &
                     post.field("character").is_valid().to_numpy(zero_copy_only=False))
            if finalized_through is not None:
                valid &= ids <= finalized_through
            present = np.flatnonzero(valid)
            if not len(present):
                if role == "leader":
                    issues.append("incomplete-history")
                continue
            # Match native.c::build_finalized_rows: each player takes its last
            # valid row for an ID, which may precede that ID's final global row.
            _, last = np.unique(ids[present][::-1], return_index=True)
            player_rows = np.sort(present[len(present) - 1 - last])
            if role == "leader":
                required = PROCESSED_INPUTS | (raw_axes | PHYSICAL_INPUTS if player["type"] == "Human" else set())
                if allow_missing_cstick and CSTICK_AXES.isdisjoint(pre.type.names):
                    required -= CSTICK_AXES
                if required - set(pre.type.names):
                    issues.append("missing-recorded-inputs")
                if not np.all(pre.is_valid().to_numpy(zero_copy_only=False)[player_rows]):
                    issues.append("missing-recorded-inputs")
                for name in required & set(pre.type.names):
                    field = pre.field(name)
                    columns = [field]
                    if pa.types.is_struct(field.type):
                        columns += [field.field(i) for i in range(field.type.num_fields)]
                    if any(not np.all(c.is_valid().to_numpy(zero_copy_only=False)[player_rows])
                           for c in columns):
                        issues.append("missing-recorded-inputs")
            characters = post.field("character").to_numpy(zero_copy_only=False)[player_rows]
            if np.any((characters < 0) | (characters > 26)):
                issues.append("unsupported-settings")
            # ExtendPlayerBlock allocates 0x2600 bytes; InitPlayerData clears
            # only the original fighter extent. A sleeping transform partner
            # has not run SlippiResetLCancelStatus at its first publication.
            if 7 in characters and 19 in characters:
                issues.append("uninitialized-transform-lcancel")
    return sorted(set(issues))


def require_admissible(game, path: Path, *, played_on: str | None = None,
                       fnmsubs_profile: str | None = None,
                       jit_arithmetic: str | None = None) -> None:
    issues = capture_issues(game, path.read_bytes(), played_on=played_on,
                            fnmsubs_profile=fnmsubs_profile,
                            jit_arithmetic=jit_arithmetic)
    if issues:
        raise ValueError("ineligible capture: " + ", ".join(issues))
