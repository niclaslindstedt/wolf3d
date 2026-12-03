#!/usr/bin/env python3.12
"""agentshot.py -- drive vanilla Wolfenstein 3-D from scripts: warp to a map, place the player,
pick a weapon, take a screenshot and collect frame timing / game state.
Same idea as the Quake tools (../quake2/tools/agentshot.py, ../quake3/tools/agentshot.py).

Examples
  tools/agentshot.py --map e1m1 --out /tmp/w3d/e1m1
  tools/agentshot.py --map e1m1 --pos 29.5 57.5 --angle 90 --weapon chaingun --pause --bench 200 --out /tmp/w3d/shot
  tools/agentshot.py --map e2m3 --skill 0 --viewsize 20 --scale 2 --out /tmp/w3d/big
  tools/agentshot.py --map e1m1 --cmd "press up 35" --cmd "press space 2" --settle 70 --ents --out /tmp/w3d/door
  tools/agentshot.py --menu --out /tmp/w3d/title      # no map: what is on screen after --settle-ms

Works with whichever build ./wolf3d is (make, make WOLF_VERSION=gt, or WOLF_VERSION=wl1 for the
shareware episode in wl1/: maps e1m1..e1m10).

Outputs <out>.png (320x200, or 320x240*scale shown 4:3), <out>.json (bench + state), <out>.log
(the game's output, every agent command), with --ents <out>.ents.json (all actors).
Prints the JSON to stdout. Exit status 0 on success.
Coordinates are in tiles (x east, y south; the centre of tile 29,57 is 29.5 57.5); the angle is in
degrees, 0 = east, 90 = north (WL_DEF.H: ANGLES 360). Read them from a previous run's "setpos".
"""

import argparse
import json
import os
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ENGINE = os.path.join(ROOT, "wolf3d")


def build_version():
    """apogee / gt (reads wl6/*.WL6) or wl1 (the shareware episode, wl1/*.WL1)"""
    out = subprocess.run([ENGINE, "--version"], capture_output=True, text=True).stdout.strip()
    return out or "apogee"

SKILLS = {"baby": 0, "easy": 1, "normal": 2, "hard": 3}
WEAPONS = ["knife", "pistol", "machinegun", "chaingun"]


def parse_map(m):
    """e1m1 .. e6m10 (Wolf: 6 episodes x 10 maps), or the -tedlevel number 0..59"""
    m = m.lower()
    if m.isdigit():
        n = int(m)
    elif m.startswith("e") and "m" in m:
        e, l = m[1:].split("m", 1)
        n = (int(e) - 1) * 10 + int(l) - 1
    else:
        sys.exit(f"bad --map {m!r}: use e1m1..e6m10 or 0..59")
    if not 0 <= n < 60:
        sys.exit(f"--map {m!r} out of range")
    return n


def parse_args():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--map", help="e1m1..e6m10 or the tedlevel number 0..59 (secret levels are m10)")
    p.add_argument("--menu", action="store_true", help="no map: start normally (-nowait) and capture after --settle-ms")
    p.add_argument("--skill", default="hard", help="baby easy normal hard, or 0-3 (default hard)")
    p.add_argument("--pos", nargs=2, type=float, metavar=("X", "Y"), help="player position in tiles")
    p.add_argument("--angle", type=int, help="view angle in degrees (0 east, 90 north)")
    p.add_argument("--weapon", help="knife pistol machinegun chaingun (or 1-4)")
    p.add_argument("--no-god", action="store_true", help="don't enable god mode")
    p.add_argument("--noclip", action="store_true", help="walk through walls")
    p.add_argument("--viewsize", type=int, help="view size 4-20 (the game's default is 15; 20 = full width)")
    p.add_argument("--pause", action="store_true", help="freeze the world before measuring/capturing")
    p.add_argument("--settle", type=int, default=35, help="frames to wait after setup (default 35: fizzle-in done)")
    p.add_argument("--settle-ms", type=int, default=3000, help="--menu: milliseconds before the capture")
    p.add_argument("--bench", type=int, default=70, help="frames to measure (default 70)")
    p.add_argument("--scale", type=int, default=0, help="PNG scale: 0 = native 320x200, N = 320x240*N (4:3)")
    p.add_argument("--cmd", action="append", default=[], help="extra agent command (repeatable), after setup")
    p.add_argument("--ents", action="store_true", help="also write <out>.ents.json (all actors)")
    p.add_argument("--seed", type=int, help="random table start index (default: the clock, as in DOS)")
    p.add_argument("--show", action="store_true", help="show the window (default: hidden)")
    p.add_argument("--sound", action="store_true", help="real audio output (default: SDL dummy driver)")
    p.add_argument("--timeout", type=float, default=60)
    p.add_argument("--out", required=True, help="output path without extension")
    a = p.parse_args()
    if not a.map and not a.menu:
        p.error("--map or --menu is required")
    return a


def skill(s):
    s = s.lower()
    if s.isdigit() and 0 <= int(s) <= 3:
        return int(s)
    if s in SKILLS:
        return SKILLS[s]
    sys.exit(f"bad --skill {s!r}")


def run(args):
    if not os.path.exists(ENGINE):
        subprocess.run(["make", "-s", "-C", ROOT], check=True)
    version = build_version()
    ext = "WL1" if version == "wl1" else "WL6"
    data = os.path.join(ROOT, ext.lower())
    home = os.path.join(data, "agent", "home")      # config/saves of agent runs (not your CONFIG)
    if not os.path.exists(os.path.join(data, "VSWAP." + ext)):
        sys.exit(f"{ext.lower()}/VSWAP.{ext} missing: run " +
                 ("'make shareware'" if version == "wl1" else "'make data'"))
    if version == "wl1" and args.map and parse_map(args.map) >= 10:
        sys.exit("the shareware episode has maps e1m1..e1m10 only")
    os.makedirs(home, exist_ok=True)
    out = os.path.abspath(args.out)
    os.makedirs(os.path.dirname(out), exist_ok=True)
    png, js, log, ents = out + ".png", out + ".json", out + ".log", out + ".ents.json"
    for f in (png, js, ents):
        if os.path.exists(f):
            os.remove(f)

    cmdline = [ENGINE, "--writedir", home, "--agent-timeout", str(args.timeout)]
    if not args.show:
        cmdline.append("--hidden")
    else:
        cmdline.append("--nomouse")
    if args.seed is not None:
        cmdline += ["--agent-seed", str(args.seed)]

    script = []
    if args.menu:
        script += [f"sleep {args.settle_ms}", f"capture {png} {args.scale}"]
        for c in args.cmd:
            script.append(c)
        script.append("quit")
        game = ["-nowait"]
    else:
        level = parse_map(args.map)
        game = ["-nowait", "-tedlevel", str(level), ["-baby", "-easy", "-normal", "-hard"][skill(args.skill)]]
        script.append("ready")
        if not args.no_god:
            script.append("god 1")
        if args.noclip:
            script.append("noclip 1")
        if args.weapon:
            script.append(f"weapon {args.weapon}")
            script.append("give ammo 99")
        if args.viewsize:
            script.append(f"viewsize {args.viewsize}")
        setpos = ""
        if args.pos:
            setpos = f"setpos {args.pos[0]} {args.pos[1]}" + (f" {args.angle}" if args.angle is not None else "")
            script.append(setpos)
        script += args.cmd
        script.append(f"wait {args.settle}")
        if setpos:
            script.append(setpos)
        if args.pause:
            script += ["pause 1", "wait 2"]
        script.append(f"bench {args.bench} {js}")
        if args.ents:
            script.append(f"ents {ents}")
        script += [f"capture {png} {args.scale}", "quit"]

    script_file = os.path.join(home, f"script{os.getpid()}.txt")
    with open(script_file, "w") as f:
        f.write("\n".join(script) + "\n")
    cmdline += ["--agent-script", script_file] + game

    env = os.environ.copy()
    if not args.sound:
        env["SDL_AUDIODRIVER"] = "dummy"     # the sound cards stay "present", nothing is heard
    if sys.platform.startswith("linux") and args.show and not (env.get("DISPLAY") or env.get("WAYLAND_DISPLAY")):
        sys.exit("--show needs a display")

    start = time.time()
    with open(log, "w") as logf:
        try:
            proc = subprocess.run(cmdline, cwd=ROOT, env=env, stdout=logf, stderr=subprocess.STDOUT,
                                  stdin=subprocess.DEVNULL, timeout=args.timeout + 10)
            status = proc.returncode
        except subprocess.TimeoutExpired:
            status = -1
    os.remove(script_file)
    elapsed = time.time() - start

    if status != 0:
        tail = open(log).read().strip().splitlines()[-5:]
        print(f"wolf3d exited with {status} after {elapsed:.1f}s; see {log}", file=sys.stderr)
        for l in tail:
            print("  " + l, file=sys.stderr)
        return 1

    if args.menu:
        result = {}
    else:
        if not os.path.exists(js):
            print(f"no stats written; see {log}", file=sys.stderr)
            return 1
        with open(js) as f:
            result = json.load(f)
    result["screenshot"] = png if os.path.exists(png) else None
    if args.ents and os.path.exists(ents):
        result["ents"] = ents
    result["log"] = log
    with open(js, "w") as f:
        json.dump(result, f, indent=2)
    print(json.dumps(result, indent=2))
    return 0 if result["screenshot"] else 1


if __name__ == "__main__":
    sys.exit(run(parse_args()))
