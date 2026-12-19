#!/usr/bin/env python3
"""Reads Recoil demos (.sdfz) as input for the native simulation.

  demo.py info FILE [--frames]          what is in it (and the packets by kind)
  demo.py scenario FILE OUT.json        a native scenario (barsim.scenario.v1) whose
         [--frames N] [--force]         "net" block holds the match's packets, frame by
                                        frame; sim/build.nosync/barsim_run plays it
  demo.py sync FILE [--json OUT]         the checksums the match's clients answered
                                        (see sync_responses), and who sent how many
  demo.py selftest [FILE ...]           the reader against damaged input

A demo holds the start script and every network packet of a match, the frames
among them (System/LoadSave/demofile.h, Net/Protocol/NetMessageTypes.h of Recoil
2026.06.08). The file comes from someone else: every length is checked, nothing
in it is executed, and a file that does not add up is refused (DemoError).

What a match must be for its replay to be the same match: the engine version and
the game version the definitions under sim/data.nosync were exported from
(GAME_VERSION below), and a map exported with export_map.py. Anything else is
refused without --force. Standard library only."""
import argparse
import json
import math
import os
import random
import re
import struct
import sys
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DATA = os.path.join(ROOT, "sim/data.nosync")
ENGINE_VERSION = "2026.06.08"
GAME_VERSION = "Beyond All Reason test-30013-3ca00a0"

MAGIC = b"spring demofile\0"
VERSION = 5
HEADER = struct.Struct("<16sii256s16sQ12i")
MAX_FILE = 64 << 20                 # compressed
MAX_DATA = 512 << 20                # decompressed
MAX_SCRIPT = 4 << 20
MAX_PACKET = 1 << 20                # (a network packet's length is 16 bits; game state dumps are not in demos)
MAX_FRAMES = 30 * 3600 * 24

NAMES = {1: "KEYFRAME", 2: "NEWFRAME", 3: "QUIT", 4: "STARTPLAYING", 5: "SETPLAYERNUM", 6: "PLAYERNAME", 7: "CHAT", 8: "RANDSEED",
         9: "GAMEID", 10: "PATH_CHECKSUM", 11: "COMMAND", 12: "SELECT", 13: "PAUSE", 14: "AICOMMAND", 15: "AICOMMANDS", 16: "AISHARE",
         19: "USER_SPEED", 20: "INTERNAL_SPEED", 21: "CPU_USAGE", 22: "DIRECT_CONTROL", 23: "DC_UPDATE", 26: "SHARE", 27: "SETSHARE",
         29: "PLAYERSTAT", 30: "GAMEOVER", 31: "MAPDRAW_OLD", 32: "MAPDRAW", 33: "SYNCRESPONSE", 35: "SYSTEMMSG", 36: "STARTPOS",
         38: "PLAYERINFO", 39: "PLAYERLEFT", 46: "GAMESTATE_DUMP", 49: "LOGMSG", 50: "LUAMSG", 51: "TEAM", 52: "GAMEDATA", 53: "ALLIANCE",
         54: "CCOMMAND", 60: "TEAMSTAT", 61: "CLIENTDATA", 65: "ATTEMPTCONNECT", 66: "REJECT_CONNECT", 70: "AI_CREATED",
         71: "AI_STATE_CHANGED", 72: "REQUEST_TEAMSTAT", 75: "CREATE_NEWPLAYER", 76: "AICOMMAND_TRACKED", 77: "GAME_FRAME_PROGRESS", 78: "PING"}
# packets that say nothing to the simulation
IGNORED = {"QUIT", "SETPLAYERNUM", "CHAT", "GAMEID", "PATH_CHECKSUM", "PAUSE", "USER_SPEED", "INTERNAL_SPEED", "CPU_USAGE", "PLAYERSTAT",
           "GAMEOVER", "MAPDRAW_OLD", "MAPDRAW", "SYNCRESPONSE", "SYSTEMMSG", "PLAYERINFO", "GAMESTATE_DUMP", "LOGMSG", "GAMEDATA",
           "TEAMSTAT", "CLIENTDATA", "ATTEMPTCONNECT", "REJECT_CONNECT", "REQUEST_TEAMSTAT", "GAME_FRAME_PROGRESS", "PING", "PLAYERNAME",
           "CREATE_NEWPLAYER"}


class DemoError(Exception):
    pass


class Reader:
    """UnpackPacket: little-endian values, each read checked against the end."""

    def __init__(self, data, pos=0):
        self.data, self.pos = data, pos

    def take(self, fmt):
        size = struct.calcsize("<" + fmt)
        if self.pos + size > len(self.data):
            raise DemoError("packet too short")
        values = struct.unpack_from("<" + fmt, self.data, self.pos)
        self.pos += size
        return values if len(values) > 1 else values[0]

    def left(self):
        return len(self.data) - self.pos

    def floats(self, n):
        if n < 0 or n * 4 > self.left():
            raise DemoError("packet too short")
        return list(struct.unpack_from(f"<{n}f", self.data, self._skip(n * 4)))

    def shorts(self, n):
        if n < 0 or n * 2 > self.left():
            raise DemoError("packet too short")
        return list(struct.unpack_from(f"<{n}h", self.data, self._skip(n * 2)))

    def _skip(self, n):
        at = self.pos
        self.pos += n
        return at

    def rest(self):
        at = self._skip(self.left())
        return self.data[at:]

    def text(self):
        end = self.data.find(b"\0", self.pos)
        if end < 0:
            raise DemoError("text without an end")
        value = self.data[self.pos:end]
        self.pos = end + 1
        return value.decode("latin-1")


def gunzip(raw, limit=MAX_DATA):
    if len(raw) > MAX_FILE:
        raise DemoError("file too large")
    if raw[:2] != b"\x1f\x8b":
        return raw if len(raw) <= limit else raw[:limit]      # an uncompressed .sdf
    d = zlib.decompressobj(zlib.MAX_WBITS | 16)
    try:
        data = d.decompress(raw, limit + 1)
    except zlib.error as problem:
        raise DemoError(f"damaged gzip data: {problem}")
    if len(data) > limit:
        raise DemoError("too much data")
    if not d.eof:
        raise DemoError("gzip data ends early")
    return data


class Demo:
    """header (dict), script (text), packets [(time, bytes)]."""

    def __init__(self, raw):
        data = gunzip(raw)
        if len(data) < HEADER.size:
            raise DemoError("too short for a demo header")
        (magic, version, header_size, engine, game_id, unix_time, script_size, stream_size, game_time, wall_time, players, player_stat_size,
         player_elem, teams, team_stat_size, team_elem, stat_period, winners) = HEADER.unpack_from(data)
        if magic != MAGIC:
            raise DemoError("not a Spring / Recoil demo")
        if version != VERSION:
            raise DemoError(f"demo format {version}, expected {VERSION}")
        if header_size < HEADER.size or header_size > len(data):
            raise DemoError("bad header size")
        if not 0 < script_size <= MAX_SCRIPT or header_size + script_size > len(data):
            raise DemoError("bad start script size")
        # (0: the engine did not finish; the stream goes on to the end of the file)
        at, end = header_size + script_size, len(data)
        if stream_size < 0 or at + stream_size > end:
            raise DemoError("bad stream size")
        complete = stream_size > 0
        if complete:
            end = at + stream_size
        self.header = {"engine": engine.split(b"\0")[0].decode("latin-1"), "gameID": game_id.hex(), "unixTime": unix_time, "gameTime": game_time,
                       "wallclockTime": wall_time, "numPlayers": players, "numTeams": teams, "complete": complete}
        self.script = data[header_size:at].rstrip(b"\0").decode("utf-8", "replace")
        self.packets = []
        while at < end:
            if end - at < 8:
                if complete:
                    raise DemoError("stream ends inside a chunk header")
                break
            time, length = struct.unpack_from("<fI", data, at)
            at += 8
            if length == 0 or length > MAX_PACKET:
                raise DemoError("bad packet length")
            if length > end - at:
                if complete:
                    raise DemoError("stream ends inside a packet")
                break
            self.packets.append((time, data[at:at + length]))
            at += length


# ---- the start script ------------------------------------------------------

def parse_script(text):
    """A start script ([section] { key=value; [sub] {...} }) as nested dicts,
    names in lower case (TdfParser)."""
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    text = re.sub(r"(?m)//.*$", "", text)
    root = {}
    stack = [root]
    at, n = 0, len(text)
    pending = None
    token = re.compile(r"\s*(?:\[([^\]\n]*)\]|(\{)|(\})|([^=;{}\[\]\n]+?)\s*=\s*([^;]*);|(;))")
    while at < n:
        if text[at:].strip() == "":
            break
        m = token.match(text, at)
        if m is None:
            raise DemoError("start script: cannot read it")
        at = m.end()
        section, opening, closing, key, value = m.group(1), m.group(2), m.group(3), m.group(4), m.group(5)
        if section is not None:
            pending = section.strip().lower()
        elif opening:
            if pending is None or len(stack) > 16:
                raise DemoError("start script: a brace without a section")
            child = {}
            stack[-1][pending] = child
            stack.append(child)
            pending = None
        elif closing:
            if len(stack) < 2:
                raise DemoError("start script: one brace too many")
            stack.pop()
        elif key is not None:
            stack[-1][key.strip().lower()] = value.strip()
    if len(stack) != 1 or not isinstance(root.get("game"), dict):
        raise DemoError("start script: no complete [game] section")
    return root["game"]


def number(text, default=0):
    try:
        value = float(text)
        return value if math.isfinite(value) else default
    except (TypeError, ValueError):
        return default


def sections(game, name):
    """[(n, dict)] of the sections name0, name1, ... in number order."""
    out = []
    for key, value in game.items():
        m = re.fullmatch(name + r"(\d{1,4})", key)
        if m and isinstance(value, dict):
            out.append((int(m.group(1)), value))
    return sorted(out, key=lambda e: e[0])


# ---- packets ---------------------------------------------------------------

def finite(values):
    if not all(math.isfinite(v) for v in values):
        raise DemoError("a number that is none")
    return values


def decode(packet):
    """One packet as a list for the native runner ("net"), or None when the
    simulation does not hear of it. DemoError when it is malformed, which
    Recoil answers by dropping the packet (UnpackPacketException)."""
    name = NAMES.get(packet[0])
    if name is None:
        raise DemoError(f"unknown packet {packet[0]}")
    if name in IGNORED:
        return None
    r = Reader(packet, 1)
    if name == "COMMAND":
        r.take("H")
        player, cmd, timeout, opts, n = r.take("B"), r.take("i"), r.take("i"), r.take("B"), r.take("I")
        return ["command", player, cmd, timeout, opts, finite(r.floats(n))]
    if name == "SELECT":
        size, player = r.take("H"), r.take("B")
        if size < 4:
            raise DemoError("bad selection")
        return ["select", player, r.shorts((size - 4) // 2)]
    if name in ("AICOMMAND", "AICOMMAND_TRACKED"):
        r.take("h")
        player, _instance, team, unit = r.take("B"), r.take("B"), r.take("B"), r.take("h")
        cmd, timeout, opts, n = r.take("i"), r.take("i"), r.take("B"), r.take("I")
        if name == "AICOMMAND_TRACKED":
            r.take("i")
        return ["aicommand", player, team, unit, cmd, timeout, opts, finite(r.floats(n))]
    if name == "AICOMMANDS":
        r.take("H")
        player, instance, pairwise, same_cmd, same_opt, same_n = r.take("B"), r.take("B"), r.take("B"), r.take("I"), r.take("B"), r.take("H")
        units = r.shorts(r.take("h"))
        commands = []
        for _ in range(r.take("h")):
            cmd = struct.unpack("<i", struct.pack("<I", same_cmd))[0] if same_cmd != 0 else r.take("i")
            opt = same_opt if same_opt != 0xFF else r.take("B")
            n = same_n if same_n != 0xFFFF else r.take("H")
            commands.append([cmd, opt, finite(r.floats(n))])
        if instance != 255:
            raise DemoError("AICOMMANDS from an AI")
        return ["aicommands", player, bool(pairwise), units, commands]
    if name == "AI_CREATED":
        if r.take("B") != len(packet):
            raise DemoError("bad AI_CREATED size")
        return ["ai_created", r.take("B"), r.take("B"), r.take("B"), r.text()]
    if name == "AI_STATE_CHANGED":
        if len(packet) != 4:
            raise DemoError("bad AI_STATE_CHANGED size")
        return ["ai_state", *r.take("BBB")]
    if name == "AISHARE":
        r.take("h")
        player, _ai, src, dst = r.take("B"), r.take("B"), r.take("B"), r.take("B")
        metal, energy = finite([r.take("f"), r.take("f")])
        # (the engine's loop over the units starts at the packet's fixed length and gives none)
        return ["aishare", player, src, dst, metal, energy]
    if name == "SHARE":
        player, team, units = r.take("B"), r.take("B"), r.take("B")
        metal, energy = finite([r.take("f"), r.take("f")])
        return ["share", player, team, bool(units), metal, energy]
    if name == "SETSHARE":
        player, team = r.take("B"), r.take("B")
        metal, energy = finite([r.take("f"), r.take("f")])
        return ["setshare", player, team, metal, energy]
    if name == "LUAMSG":
        size = r.take("H")
        if size != len(packet):
            raise DemoError("bad LUAMSG size")
        player, script, mode = r.take("B"), r.take("H"), r.take("B")
        # (a JSON string of the bytes, one character each)
        return ["luamsg", player, script, mode, r.rest().decode("latin-1")]
    if name == "TEAM":
        player, action, p1, p2 = r.take("B"), r.take("B"), r.take("B"), r.take("B")
        return ["team", player, action, p1, p2]
    if name == "PLAYERLEFT":
        return ["left", r.take("B"), r.take("B")]
    if name == "CCOMMAND":
        r.take("H")
        player = r.take("i")
        return ["action", player, r.text(), r.text()]
    if name == "STARTPOS":
        player, team, ready = r.take("B"), r.take("B"), r.take("B")
        return ["startpos", player, team, ready] + list(finite([r.take("f"), r.take("f"), r.take("f")]))
    if name == "RANDSEED":
        return ["randseed", r.take("I")]
    if name == "STARTPLAYING":
        return ["startplaying", r.take("I")]
    if name == "ALLIANCE":
        player, ally, state = r.take("B"), r.take("B"), r.take("B")
        return ["alliance", player, ally, state]
    if name in ("DIRECT_CONTROL", "DC_UPDATE"):
        return [name.lower(), r.take("B")]
    raise DemoError("not decoded: " + name)


def by_frame(demo):
    """(packets before the first frame, {frame: packets that take effect before
    that frame is simulated}, frames, seed of the loading, dropped packets)."""
    before, frames, frame = [], {}, 0
    load_seed, dropped = None, []
    for _, packet in demo.packets:
        kind = NAMES.get(packet[0])
        if kind == "GAMEDATA" and load_seed is None and len(packet) >= 4:
            load_seed = struct.unpack_from("<I", packet, len(packet) - 4)[0]
            continue
        if kind in ("KEYFRAME", "NEWFRAME"):
            if kind == "KEYFRAME" and len(packet) == 5:
                at = struct.unpack_from("<i", packet, 1)[0]
                if at != frame:
                    raise DemoError(f"keyframe {at} where frame {frame} was due")
            frame += 1
            if frame > MAX_FRAMES:
                raise DemoError("too many frames")
            continue
        try:
            action = decode(packet)
        except DemoError as problem:
            dropped.append((frame, kind or packet[0], str(problem)))
            continue
        if action is None:
            continue
        # frame 0 is the first one simulated: what comes before it but after the
        # match has started belongs to it
        if frame == 0 and not any(a[0] == "startplaying" and a[1] == 0 for a in before):
            before.append(action)
        else:
            frames.setdefault(frame, []).append(action)
    return before, frames, frame, load_seed, dropped


# ---- checksums ---------------------------------------------------------------

SYNC_ECHO = 60                      # syncResponseEchoInterval: the server passes on the answers for these frames
SYNC_RESET = 4096                   # the running checksum starts again after the answer of a frame divisible by this
MAX_PLAYERS = 251


def sync_responses(demo):
    """[(player, frame, checksum, position)] of the demo's NETMSG_SYNCRESPONSE
    packets, in order; position is the number of frames begun before the packet.
    DemoError for an answer of the wrong size, for a player there cannot be, a
    frame that was not begun, one the server does not pass on, or a second,
    different answer of a player for a frame. A repeated equal answer is kept once
    (a server may resend)."""
    out, seen, begun = [], {}, 0
    for _, packet in demo.packets:
        kind = NAMES.get(packet[0])
        if kind in ("KEYFRAME", "NEWFRAME"):
            begun += 1
            if begun > MAX_FRAMES:
                raise DemoError("too many frames")
            continue
        if kind != "SYNCRESPONSE":
            continue
        if len(packet) != 10:
            raise DemoError(f"sync answer of {len(packet)} bytes")
        player, frame, checksum = struct.unpack_from("<BiI", packet, 1)
        if player >= MAX_PLAYERS:
            raise DemoError(f"sync answer of player {player}")
        if frame < 0 or frame >= begun:
            raise DemoError(f"sync answer for frame {frame} when {begun} were begun")
        if frame % SYNC_ECHO:
            raise DemoError(f"sync answer for frame {frame}, which is not passed on")
        if (player, frame) in seen:
            if seen[player, frame] != checksum:
                raise DemoError(f"player {player} answered frame {frame} twice, differently")
            continue
        seen[player, frame] = checksum
        out.append((player, frame, checksum, begun))
    return out


# ---- the native scenario ---------------------------------------------------

def slug(name):
    return re.sub(r"[^a-z0-9]+", "_", name.lower()).strip("_")


def initial_skirmish_ais(ais, players, teams, lua_names):
    """CGameSetup assigns consecutive AI IDs and de-duplicates visible names."""
    used_names = {p.get("name", "") for _, p in players}
    team_ids = {index for index, _ in teams}
    player_ids = {index for index, _ in players}
    result = []
    for _, ai in ais:
        team, host = int(number(ai.get("team"), -1)), int(number(ai.get("host"), -1))
        short = ai.get("shortname", "")
        if team not in team_ids or host not in player_ids or not short:
            raise DemoError("start script: AI requires a valid Team, Host and ShortName")
        base = ai.get("name", short)
        name, instance = base, 0
        while name in used_names:
            name = f"{base}_{instance}"
            instance += 1
        used_names.add(name)
        result.append({"id": len(result), "team": team, "host": host, "name": name,
                       "luaAI": short if short in lua_names else ""})
    return result


def map_definition_files(data_dir, map_name, engine, game):
    """A map can change unit and combat definitions (for example the extractor range)."""
    names = ("defs.json", "combat_defs.json")
    folder = os.path.join(data_dir, "maps", slug(map_name))
    paths = [os.path.join(folder, name) for name in names]
    if not any(os.path.exists(path) for path in paths):
        return tuple(os.path.join(data_dir, name) for name in names)
    for path, schema in zip(paths, ("barsim.defs.v1", "barsim.combatdefs.v1")):
        try:
            with open(path, encoding="utf-8") as f:
                payload = json.load(f)
        except (OSError, ValueError) as exc:
            raise DemoError(f"could not read map definitions {path}: {exc}") from exc
        if (not isinstance(payload, dict) or payload.get("schema") != schema
                or payload.get("engine") != engine or payload.get("game") != game
                or payload.get("mapName") != map_name):
            raise DemoError(f"{path} does not identify {engine}, {game}, {map_name}")
        constants = payload.get("gameConstants")
        if schema == "barsim.combatdefs.v1" and (not isinstance(constants, dict) or constants.get("mapName") != map_name):
            raise DemoError(f"{path} was exported on another map")
    return tuple(paths)


def build_scenario(demo, frames=None, force=False, data=None):
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import run_oracle
    game = parse_script(demo.script)
    engine, version, map_name = demo.header["engine"], game.get("gametype", ""), game.get("mapname", "")
    data_root = os.path.abspath(data) if data is not None else DATA
    expected_engine, expected_game = ENGINE_VERSION, GAME_VERSION
    if data is not None:
        with open(os.path.join(data_root, "defs.json"), encoding="utf-8") as f:
            exports = json.load(f)
        expected_engine, expected_game = exports.get("engine"), exports.get("game")
        if expected_engine not in (ENGINE_VERSION, "2026.09.03", "2026.11.06", "master") or not expected_game:
            raise DemoError("the supplied definitions have no supported engine and game identity")
    problems = []
    if not re.search(r"(?<![\w.])" + re.escape(expected_engine) + r"(?![\w.])", engine):
        problems.append(f"engine {engine!r}, the simulation follows {expected_engine}")
    if version != expected_game:
        problems.append(f"game {version!r}, the exported definitions are of {expected_game!r}")
    map_dir = os.path.join(data_root, "maps", slug(map_name))
    if not os.path.exists(os.path.join(map_dir, "map.json")):
        raise DemoError(f"map {map_name!r} is not exported (python3 sim/oracle/export_map.py)")
    if problems and not force:
        raise DemoError("not a match of this version: " + "; ".join(problems))
    info = json.load(open(os.path.join(map_dir, "map.json")))
    before, net, count, load_seed, dropped = by_frame(demo)
    seed = next((a[1] for a in before if a[0] == "randseed"), None)
    if seed is None:
        seed = int(number(game.get("fixedrngseed"), 1))
    if load_seed is None:
        load_seed = int(number(game.get("fixedrngseed"), seed)) or seed

    teams, players, ais = sections(game, "team"), sections(game, "player"), sections(game, "ai")
    if not teams or len(teams) > 250 or [n for n, _ in teams] != list(range(len(teams))):
        raise DemoError("start script: teams are not numbered 0, 1, ...")
    if not players or [n for n, _ in players] != list(range(len(players))):
        raise DemoError("start script: players are not numbered 0, 1, ...")
    ally_numbers = {n: i for i, n in enumerate(sorted({int(number(t.get("allyteam"), 0)) for _, t in teams}))}
    lua_ai_names = set(re.findall(r"name\s*=\s*'([^']+)'", open(os.path.join(data_root, "vfs/game/luaai.lua"), encoding="utf-8").read()))
    skirmish_ais = initial_skirmish_ais(ais, players, teams, lua_ai_names)
    team_setup = []
    for n, t in teams:
        team_ais = [ai for ai in skirmish_ais if ai["team"] == n]
        first_ai = team_ais[0] if team_ais else None
        team_setup.append({"team": n, "allyTeam": ally_numbers[int(number(t.get("allyteam"), 0))], "side": t.get("side", "").lower(),
                           "leader": int(number(t.get("teamleader"), 0)), "isAI": bool(team_ais),
                           "luaAI": next((ai["luaAI"] for ai in team_ais if ai["luaAI"]), ""),
                           "aiName": first_ai["name"] if first_ai else "",
                           "incomeMultiplier": number(t["incomemultiplier"], 1) if "incomemultiplier" in t else
                           (1 + number(t["advantage"]) if "advantage" in t else 1 + number(t.get("handicap")) / 100)})
        if first_ai:
            team_setup[-1].update(aiId=first_ai["id"], aiHost=first_ai["host"])
        if "startposx" in t and "startposz" in t:
            team_setup[-1]["startPos"] = [number(t["startposx"]), number(t["startposz"])]
    player_setup = [{"id": n, "team": int(number(p.get("team"), 0)), "name": p.get("name", ""), "spectator": number(p.get("spectator")) != 0,
                     "countryCode": p.get("countrycode", ""), "rank": int(number(p.get("rank"), -1)),
                     "customKeys": {k: v for k, v in p.items() if isinstance(v, str) and k not in
                                    ("team", "name", "spectator", "countrycode", "rank", "password", "isfromdemo")}}
                    for n, p in players]
    boxes = [[ally_numbers[n], [number(a.get(k), d) for k, d in (("startrectleft", 0), ("startrecttop", 0), ("startrectright", 1), ("startrectbottom", 1))]]
             for n, a in sections(game, "allyteam") if n in ally_numbers and "startrectleft" in a]
    default_map = slug(map_name) == "angel_crossing_1_4"
    lua = {"gadgets": "all", "gaia": True, "modOptions": {k: v for k, v in game.get("modoptions", {}).items() if isinstance(v, str)},
           "mapOptions": {k: v for k, v in game.get("mapoptions", {}).items() if isinstance(v, str)},
           "teamSetup": team_setup, "players": player_setup, "startBoxes": boxes, "startPosType": int(number(game.get("startpostype"), 0)),
           "playerTeam": player_setup[0]["team"], "spectator": player_setup[0]["spectator"]}
    variant = None
    if lua["modOptions"].get("experimentallegionfaction") == "1":
        variant = "legion"
    data_dir = os.path.join(data_root, "variants", variant) if variant else data_root
    unit_defs, combat_defs = map_definition_files(data_dir, map_name, expected_engine, expected_game)
    if not default_map:
        base = os.path.join(data_dir, "maps", slug(map_name)) if variant else map_dir
        lua["vfs"], lua["defs"] = os.path.join(base, "vfs"), os.path.join(base, "lua")
        if variant and not os.path.isdir(lua["defs"]):
            raise DemoError(f"map {map_name!r} is not exported for {variant}")
    if data is not None and "hardness" in info:
        hardness = (info["hardness"], [terrain.get("hardness", 1.0) for terrain in info.get("terrainTypes", [])])
    else:
        hardness = run_oracle.map_hardness(map_name)
    if hardness is None:
        raise DemoError(f"map {map_name!r}: data/maps has no archive of it to read (mapinfo.lua)")
    native_map = {"heights": os.path.join(map_dir, "heights.f32"), "types": os.path.join(map_dir, "types.u8"), "mapx": info["mapx"], "mapy": info["mapy"],
                  "waterDamage": info.get("waterDamage", 0), "gravity": run_oracle.map_gravity(info.get("gravity", 130)),
                  "terrainTypes": [{k: t.get(k, 1) for k in ("tank", "kbot", "hover", "ship")} for t in info.get("terrainTypes", [])]}
    if hardness is not None:
        native_map["hardness"] = hardness[0]
        for i, value in enumerate(hardness[1]):
            while len(native_map["terrainTypes"]) <= i:
                native_map["terrainTypes"].append({"tank": 1, "kbot": 1, "hover": 1, "ship": 1})
            native_map["terrainTypes"][i]["hardness"] = value
    if info.get("metal"):
        native_map["metal"] = os.path.join(map_dir, info["metal"])
    if info.get("extractorRadius") is not None:
        native_map["extractorRadius"] = info["extractorRadius"]
    max_metal = info.get("maxMetal") if data is not None else None
    if max_metal is None:
        max_metal = run_oracle.map_max_metal(map_name)
    if max_metal is not None:
        native_map["maxMetal"] = max_metal
    features, drop = info.get("features", []), run_oracle.FEATURE_PLACER_DROP
    if info.get("featureOrder") != "map_creation_order":
        features, drop = run_oracle.smf_feature_order(map_name, features) or features, 0.0
    own_defs = os.path.join(map_dir, "feature_defs.json")
    pool_seed = load_seed
    scenario = {
        "schema": "barsim.scenario.v1", "about": f"demo {demo.header['gameID']}: {version} on {map_name}", "defs": unit_defs,
        "map": native_map, "tidal": info.get("tidalStrength", 0), "realStart": True, "fromStart": True, "spectator": lua["spectator"], "economy": True,
        "construction": True, "factories": True, "combat": True, "frames": min(count, frames) if frames else count, "units": [], "otherUnits": [], "orders": [],
        "lua": lua, "startFrame": 0, "matchStart": {"featureDrop": drop}, "holdStates": False, "scripts": data_dir,
        "unitIdPool": dict(run_oracle.UNIT_ID_POOL, seed=pool_seed), "flattenGround": True,
        "barGadgets": ["pve_supply_drops", "gfx_reclaim_fx"], "allyTeams": [[t["team"], t["allyTeam"]] for t in team_setup],
        "featureDefs": own_defs if not default_map and os.path.exists(own_defs) else os.path.join(data_dir, "feature_defs.json"),
        "features": [{"id": f["id"], "def": f["def"], "x": float(f["x"]), "z": float(f["z"]), "heading": f["heading"], "blocking": f["blocking"],
                      "collidable": f["collidable"]} for f in features if "id" in f],
        "featureIds": "pool",
        "combatDefs": combat_defs, "sensorDefs": os.path.join(data_dir, "sensor_defs.json"), "los": {"allyTeams": []},
        "syncedRng": {"seed": seed, "frames": []},
        "wind": {"min": info.get("windMin", 0), "max": info.get("windMax", 0), "fromPool": True},
        "net": {"before": before, "frames": [[f, a] for f, a in sorted(net.items())]},
    }
    if skirmish_ais:
        scenario["net"]["skirmishAIs"] = skirmish_ais
    if data is not None:
        scenario["engine"] = expected_engine
    if variant:
        scenario["variant"] = variant
    if not default_map:
        scenario["mapName"] = map_name
    return scenario, problems, dropped


# ---- commands --------------------------------------------------------------

def load(path):
    if os.path.getsize(path) > MAX_FILE:
        raise DemoError("file too large")
    with open(path, "rb") as f:
        return Demo(f.read())


def cmd_info(args):
    demo = load(args.file)
    game = parse_script(demo.script)
    before, net, count, load_seed, dropped = by_frame(demo)
    kinds = {}
    for _, packet in demo.packets:
        name = NAMES.get(packet[0], f"unknown {packet[0]}")
        kinds[name] = kinds.get(name, 0) + 1
    print(json.dumps({**demo.header, "game": game.get("gametype"), "map": game.get("mapname"), "startPosType": game.get("startpostype"), "frames": count,
                      "seed": next((a[1] for a in before if a[0] == "randseed"), None), "loadSeed": load_seed,
                      "teams": [{k: t.get(k) for k in ("allyteam", "side", "teamleader")} for _, t in sections(game, "team")],
                      "players": [{k: p.get(k) for k in ("name", "team", "spectator")} for _, p in sections(game, "player")],
                      "ais": [{k: a.get(k) for k in ("shortname", "team")} for _, a in sections(game, "ai")],
                      "packets": dict(sorted(kinds.items())), "dropped": dropped[:20], "droppedCount": len(dropped)}, indent=1))
    if args.frames:
        for a in before:
            print("before", a)
        for f, actions in sorted(net.items()):
            for a in actions:
                print(f, a)
    return 0


def cmd_sync(args):
    demo = load(args.file)
    answers = sync_responses(demo)
    count = by_frame(demo)[2]
    players, of_frame = {}, {}
    for player, frame, checksum, _ in answers:
        players[player] = players.get(player, 0) + 1
        of_frame.setdefault(frame, set()).add(checksum)
    differing = sorted(f for f, sums in of_frame.items() if len(sums) > 1)
    print(json.dumps({"engine": demo.header["engine"], "gameID": demo.header["gameID"], "frames": count, "answers": len(answers), "perPlayer": players,
                      "firstFrame": min(of_frame, default=None), "lastFrame": max(of_frame, default=None),
                      "framesMissing": [f for f in range(0, max(of_frame, default=-1), SYNC_ECHO) if f not in of_frame][:20],
                      "framesPlayersDisagree": differing[:20]}))
    for player, frame, checksum, _ in answers:
        print(f"{frame} {player} {checksum:08x}")
    if args.json:
        with open(args.json, "w", encoding="utf-8") as f:
            json.dump([[frame, checksum] for _, frame, checksum, _ in answers], f)
    return 0


def cmd_scenario(args):
    scenario, problems, dropped = build_scenario(load(args.file), args.frames, args.force, args.data)
    for p in problems:
        print("WARNING: " + p)
    for d in dropped[:20]:
        print("dropped, as the engine does: frame %d %s (%s)" % d)
    with open(args.out, "w", encoding="utf-8") as f:
        json.dump(scenario, f, indent=1)
    print(f"{args.out}: {scenario['frames']} frames, {sum(len(a) for _, a in scenario['net']['frames'])} packets")
    return 0


def synthetic():
    """A small demo made by hand, one packet of each kind the simulation hears."""
    script = (b"[game]\n{\n\tgametype=Beyond All Reason test-30013-3ca00a0;\n\tmapname=Angel Crossing 1.4;\n\t[modoptions]\n\t{\n\t\tstartmetal=1000;\n\t}\n"
              b"\t[player0]\n\t{\n\t\tname=a;\n\t\tteam=0;\n\t}\n\t[team0]\n\t{\n\t\tallyteam=0;\n\t\tteamleader=0;\n\t}\n\t[allyteam0]\n\t{\n\t}\n}\n")
    p = struct.pack
    command = p("<BiiBI", 0, 10, 99, 0, 3) + p("<3f", 1, 2, 3)
    ai = p("<BBBhiiBI", 0, 255, 255, 7, 10, 99, 32, 1) + p("<f", 5)
    multi = p("<BBBIBH", 0, 255, 0, 0, 0xFF, 0xFFFF) + p("<h2h", 2, 5, 6) + p("<h", 1) + p("<iBH", 20, 0, 1) + p("<f", 9)
    packets = [p("<BI", 8, 42), p("<BBBBfff", 36, 0, 0, 1, 10, 0, 20), p("<BI", 4, 0), p("<Bi", 1, 0),
               p("<BHB2h", 12, 8, 0, 5, 6), p("<BH", 11, len(command) + 3) + command, p("<BH", 14, len(ai) + 3) + ai, p("<BH", 15, len(multi) + 3) + multi,
               p("<BHBHB", 50, 7 + 5, 0, 100, 0) + b"hello", b"\x02", p("<BBBBff", 26, 0, 0, 1, 5, 6), p("<BBBff", 27, 0, 0, .5, .5), p("<BBBBB", 51, 0, 2, 0, 0),
               p("<BBB", 39, 0, 1), p("<BHi", 54, 3 + 4 + 8, 0) + b"cheat\x001\0", b"\x02", p("<BBiI", 33, 0, 0, 0xFADE1EAF)]
    stream = b"".join(p("<fI", 0.0, len(x)) + x for x in packets)
    header = HEADER.pack(MAGIC, VERSION, HEADER.size, b"2026.06.08", b"\1" * 16, 0, len(script), len(stream), 1, 1, 1, 0, 0, 1, 0, 0, 0, 0)
    co = zlib.compressobj(9, zlib.DEFLATED, zlib.MAX_WBITS | 16)
    plain = header + script + stream
    return plain, co.compress(plain) + co.flush()


def exercise(raw):
    """Everything the reader does with a file, short of building the scenario."""
    demo = Demo(raw)
    parse_script(demo.script)
    answers = sync_responses(demo)
    return by_frame(demo) + (answers,)


def cmd_selftest(args):
    plain, packed = synthetic()
    checks = 0

    def check(ok, what):
        nonlocal checks
        checks += 1
        if not ok:
            raise SystemExit("DEMO_SELFTEST failed: " + what)

    before, frames, count, _, dropped, answers = exercise(packed)
    check(count == 3 and not dropped, f"frames {count}, dropped {dropped}")
    check(before == [["randseed", 42], ["startpos", 0, 0, 1, 10.0, 0.0, 20.0], ["startplaying", 0]], f"before {before}")
    check([a[0] for a in frames[1]] == ["select", "command", "aicommand", "aicommands", "luamsg"], f"frame 1 {frames[1]}")
    check(frames[1][1] == ["command", 0, 10, 99, 0, [1.0, 2.0, 3.0]], "command")
    check(frames[1][2] == ["aicommand", 0, 255, 7, 10, 99, 32, [5.0]], "aicommand")
    check(frames[1][3] == ["aicommands", 0, False, [5, 6], [[20, 0, [9.0]]]], "aicommands")
    check(frames[1][4] == ["luamsg", 0, 100, 0, "hello"], "luamsg")
    check([a[0] for a in frames[2]] == ["share", "setshare", "team", "left", "action"], f"frame 2 {frames[2]}")
    check(exercise(plain)[1] == frames, "uncompressed")
    check(answers == [(0, 0, 0xFADE1EAF, 3)], f"sync answers {answers}")
    good = struct.pack("<BBiI", 33, 0, 0, 0xFADE1EAF)
    for what, packets in (("a short answer", [good[:-1]]), ("a long answer", [good + b"\0"]), ("a frame to come", [struct.pack("<BBiI", 33, 0, 60, 1)]),
                          ("a frame below 0", [struct.pack("<BBiI", 33, 0, -60, 1)]), ("a frame not passed on", [struct.pack("<BBiI", 33, 0, 1, 1)]),
                          ("no such player", [struct.pack("<BBiI", 33, 255, 0, 1)]), ("two answers", [good, struct.pack("<BBiI", 33, 0, 0, 1)])):
        demo = Demo(plain)
        demo.packets = [x for x in demo.packets if x[1][0] != 33] + [(0.0, x) for x in packets]
        try:
            sync_responses(demo)
            check(False, what + " was taken")
        except DemoError:
            checks += 1
    demo = Demo(plain)
    demo.packets.append((0.0, good))
    check(sync_responses(demo) == answers, "a repeated answer")
    rng = random.Random(1)
    samples = [(plain, 20000), (packed, 5000)]
    for path in args.files:
        raw = open(path, "rb").read()
        exercise(raw)
        data = gunzip(raw)
        samples += [(data[:200000], 300), (raw, 100)]
    refused = read = 0
    for base, rounds in samples:
        for _ in range(rounds):
            data = bytearray(base)
            for _ in range(rng.choice((1, 1, 2, 8))):
                kind = rng.randrange(4)
                if not data:
                    break
                at = rng.randrange(len(data))
                if kind == 0:
                    data[at] = rng.randrange(256)
                elif kind == 1:
                    data[at:at + 4] = struct.pack("<I", rng.choice((0, 1, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF, rng.getrandbits(32))))
                elif kind == 2:
                    del data[at:]
                else:
                    data[at:at] = bytes(rng.randrange(256) for _ in range(rng.randrange(9)))
            try:
                exercise(bytes(data))
                read += 1
            except DemoError:
                refused += 1
    bomb = zlib.compressobj(9, zlib.DEFLATED, zlib.MAX_WBITS | 16)
    raw = bomb.compress(bytes(1 << 20) * 8) + bomb.flush()
    try:
        gunzip(raw, 1 << 20)
        check(False, "a gzip bomb was unpacked")
    except DemoError:
        checks += 1
    print(f"DEMO_SELFTEST ok: {checks} checks, {read + refused} damaged files ({refused} refused, {read} read as another demo)")
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    p = sub.add_parser("info")
    p.add_argument("file")
    p.add_argument("--frames", action="store_true")
    p.set_defaults(func=cmd_info)
    p = sub.add_parser("scenario")
    p.add_argument("--data", help="simulation data exported by the engine and game recorded in this demo")
    p.add_argument("file")
    p.add_argument("out")
    p.add_argument("--frames", type=int)
    p.add_argument("--force", action="store_true")
    p.set_defaults(func=cmd_scenario)
    p = sub.add_parser("sync")
    p.add_argument("file")
    p.add_argument("--json")
    p.set_defaults(func=cmd_sync)
    p = sub.add_parser("selftest")
    p.add_argument("files", nargs="*")
    p.set_defaults(func=cmd_selftest)
    args = parser.parse_args()
    try:
        return args.func(args)
    except DemoError as problem:
        print(f"demo: {problem}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
