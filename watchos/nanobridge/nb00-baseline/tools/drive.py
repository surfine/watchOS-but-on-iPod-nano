#!/usr/bin/env python3
"""Boot one image in NanoEmu through <root>/run/run-emu-ctl.sh and play a scenario or a plan of inputs and shots.

Scenario interface (for NanoVM and others): boots the frozen NB-00 baseline in the NB-00 sandbox, plays one
closed-loop scenario (tools/scenario.py), prints the milestone JSON as the last stdout line and keeps the evidence
in runs/<tag>/:
    python3 -B tools/drive.py <tag> <scenario> [--os 2.2.2|2.1] [--bundle B] [--image I] [--seconds S]
                              [--root <NanoEmu root>]  [--max-qemu 4]
  scenario  home | settings | stopwatch | music      (one App per boot)
  --root    another NanoEmu tree (e.g. nano7-watchos): run/ there is only read, except this tag's own files;
            without it the run uses the NB-00 sandbox and the frozen kernel, shims and images
  --bundle  another kernel bundle (e.g. a NanoVM probe kernel); --image another source image
  Waits before booting while --max-qemu or more qemu-system-arm are running (COORDINATION.md).

Low-level modes (used by rebuild-and-run.sh and the 18-nglr-run.sh adapter):
    python3 -B tools/drive.py --root <sandbox> --tag <tag> --bundle <bin> --image <img> --plan <plan.json>
    python3 -B tools/drive.py --root <sandbox> --tag <tag> --bundle <bin> --image <img> --scenario <s> --os 21|222

plan.json: {"anchors": {"ui": "NONBLACK-PICK", ...}, "seconds": 420,
            "steps": [{"at": "start+60", "do": "shot"},
                      {"at": "ui+40", "do": "tap", "x": 100, "y": 252, "role": "open-app"}, ...]}
  at   "<anchor>+<s>": s seconds after the first serial line containing the anchor text
       ("start" = emulator start). Steps run in order; a step waits for its anchor.
  do   shot | tap (x, y, ms=120) | btn (usage, ms=150)
Every step is appended to <root>/run/logs/<tag>.events.jsonl with the serial-log byte offset at that
moment, so tools/states.py can tell what the log said before and after each input.
Only this run's own qemu is ever killed (run-emu-ctl.sh owns its PID; no pkill).
"""
import argparse
import importlib.util
import json
import os
import re
import subprocess
import sys
import time


HERE = os.path.dirname(os.path.abspath(__file__))
BASE = os.path.dirname(HERE)


def qemu_count():
    return len(subprocess.run(["pgrep", "-f", "qemu-system-arm"], capture_output=True, text=True).stdout.split())


def top(argv):
    ap = argparse.ArgumentParser(prog="drive.py <tag> <scenario>")
    ap.add_argument("tag")
    ap.add_argument("scenario")
    ap.add_argument("--os", default="2.2.2", choices=["2.2.2", "222", "2.1", "21"])
    ap.add_argument("--root", default="")
    ap.add_argument("--bundle", default="")
    ap.add_argument("--image", default="")
    ap.add_argument("--seconds", type=int, default=0)
    ap.add_argument("--max-qemu", type=int, default=4)
    ap.add_argument("--max-wait", type=int, default=7200)
    a = ap.parse_args(argv)
    ver = "21" if a.os in ("2.1", "21") else "222"
    w0 = time.time()
    while qemu_count() >= a.max_qemu:
        if time.time() - w0 > a.max_wait:
            sys.exit("gave up: %d qemu still running" % qemu_count())
        print("== waiting: %d qemu running (limit %d)" % (qemu_count(), a.max_qemu), flush=True)
        time.sleep(30)
    env = dict(os.environ, NB00_SCENARIO=a.scenario, NB00_OS=ver, NB00_WAITED=str(int(time.time() - w0)))
    if a.seconds:
        env["NB00_SECONDS"] = str(a.seconds)
    if not a.root:
        if a.bundle:
            env["NB00_BUNDLE"] = os.path.abspath(a.bundle)
        if a.image:
            env["NB00_IMAGE"] = os.path.abspath(a.image)
        subprocess.call(["bash", os.path.join(BASE, "rebuild-and-run.sh"), "scen", a.tag, ver], env=env)
        out = os.path.join(BASE, "runs", a.tag, a.tag + ".milestones.json")
    else:
        root = os.path.abspath(a.root)
        secs = a.seconds or (1200 if ver == "21" else 1800)
        if ver == "21":
            if not (a.bundle and a.image):
                sys.exit("--root with --os 2.1 needs --bundle and --image")
            subprocess.call([sys.executable, "-B", os.path.abspath(__file__), "--root", root, "--tag", a.tag,
                             "--bundle", os.path.abspath(a.bundle), "--image", os.path.abspath(a.image),
                             "--scenario", a.scenario, "--os", ver, "--seconds", str(secs)], env=env)
        else:
            rb = os.path.join(root, "src", "watchos", "rebuild")
            env.update(NGLR_DRIVER=os.path.relpath(os.path.join(HERE, "nglr_adapter.py"), rb), NGLR_NOBTN="1",
                       NB00_DRIVE=os.path.abspath(__file__), NB00_ROOT=root)
            if a.bundle:
                env["NGLR_BUNDLE"] = os.path.abspath(a.bundle)
            subprocess.call(["bash", os.path.join(rb, "18-nglr-run.sh"), a.tag, "nglr img2x", str(secs)], cwd=root, env=env)
        out = os.path.join(root, "run", "logs", a.tag + ".milestones.json")
    if not os.path.exists(out):
        print(json.dumps({"tag": a.tag, "scenario": a.scenario, "ok": False, "error": "no milestones written"}))
        return 1
    print(open(out).read().strip())
    return 0 if json.load(open(out)).get("ok") else 1


def main():
    if len(sys.argv) > 1 and not sys.argv[1].startswith("-"):
        return top(sys.argv[1:])
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", required=True)
    ap.add_argument("--tag", required=True)
    ap.add_argument("--bundle", required=True)
    ap.add_argument("--image", required=True)
    ap.add_argument("--plan", default="")
    ap.add_argument("--scenario", default="")
    ap.add_argument("--os", default="222", choices=["21", "222"])
    ap.add_argument("--seconds", type=int, default=0)
    a = ap.parse_args()
    if bool(a.plan) == bool(a.scenario):
        sys.exit("give exactly one of --plan and --scenario")
    if os.path.basename(a.image).rsplit(".", 1)[0] == a.tag:
        sys.exit("tag must differ from the image name")
    plan = json.load(open(a.plan)) if a.plan else {"steps": []}
    secs = a.seconds or int(plan.get("seconds", 1200 if a.os == "21" else 1800 if a.scenario else 420))
    logs = os.path.join(a.root, "run", "logs")
    os.makedirs(logs, exist_ok=True)
    log = os.path.join(logs, a.tag + ".serial.log")
    ctl = os.path.join(logs, a.tag + ".ctl")
    evf = os.path.join(logs, a.tag + ".events.jsonl")
    for p in (log, ctl, evf):
        if os.path.exists(p):
            os.remove(p)
    env = dict(os.environ)
    env.setdefault("NANO7_POWER", "battery")
    env.setdefault("NANO7_GRAVITY", "0,-1,0")
    proc = subprocess.Popen([os.path.join(a.root, "run", "run-emu-ctl.sh"), a.tag, a.bundle, a.image,
                             "%d:quit" % secs], cwd=a.root, env=env)
    t0 = time.time()
    anchors = dict(plan.get("anchors", {}))
    seen = {"start": t0}
    spec = importlib.util.spec_from_file_location("states", os.path.join(os.path.dirname(os.path.abspath(__file__)), "states.py"))
    states = importlib.util.module_from_spec(spec); spec.loader.exec_module(states)
    last_probe = {}

    def log_off():
        try:
            return os.path.getsize(log)
        except OSError:
            return 0

    def ev(d):
        d.update(t=round(time.time() - t0, 1), log_off=log_off())
        with open(evf, "a") as fh:
            fh.write(json.dumps(d) + "\n")
        print("%6.1fs %s" % (d["t"], json.dumps(d)), flush=True)

    def ctl_write(s):
        with open(ctl, "a") as fh:
            fh.write(s + "\n")

    if a.scenario:
        sys.path.insert(0, HERE)
        import scenario as sc
        run = sc.Run(a.root, a.tag, logs, log, ctl, evf, states, proc, t0 + secs - 10, a.os)
        run.t0 = t0
        res = sc.play(run, a.scenario)
        res.update(tag=a.tag, bundle=a.bundle, image=a.image, seconds=secs,
                   waited_for_qemu_s=int(os.environ.get("NB00_WAITED", "0") or 0))
        with open(os.path.join(logs, a.tag + ".milestones.json"), "w") as fh:
            json.dump(res, fh)
        print("== result %s %s ok=%s state=%s" % (a.tag, a.scenario, res["ok"], res["state"]), flush=True)
    steps = list(plan["steps"])
    while steps and time.time() - t0 < secs - 3 and proc.poll() is None:
        raw = ""
        if os.path.exists(log):
            raw = open(log, errors="replace", newline="").read()
        for name, needle in anchors.items():
            if name in seen:
                continue
            if isinstance(needle, str):
                if needle in raw:
                    seen[name] = time.time()
                    ev({"kind": "anchor", "name": name, "needle": needle})
                continue
            # {"after": <anchor>, "colours_ge": N | "nonblack_ge": N, "every": s}: poll screenshots
            if needle.get("after", "start") not in seen or time.time() - last_probe.get(name, 0) < needle.get("every", 5):
                continue
            last_probe[name] = time.time()
            path = os.path.join(logs, "%s.probe-%s.png" % (a.tag, name))
            subprocess.run(["python3", "-I", os.path.join(a.root, "run", "qmp.py"), a.tag, "screendump",
                            json.dumps({"filename": path, "format": "png"})], cwd=a.root, capture_output=True)
            if os.path.exists(path):
                st = states.png_stats(path)
                if st["colours"] >= needle.get("colours_ge", 0) and st["nonblack"] >= needle.get("nonblack_ge", 0):
                    seen[name] = time.time()
                    ev({"kind": "anchor", "name": name, "cond": needle, "colours": st["colours"], "nonblack": st["nonblack"]})
                os.remove(path)
        st = steps[0]
        an, dt = st["at"].split("+")
        if an in seen and time.time() >= seen[an] + float(dt):
            steps.pop(0)
            if st.get("mark"):
                seen[st["mark"]] = time.time()      # later anchors/steps can count from this step
            if st["do"] == "shot":
                path = os.path.join(logs, "%s.%s.png" % (a.tag, st.get("name", "t%d" % int(time.time() - t0))))
                subprocess.run(["python3", "-I", os.path.join(a.root, "run", "qmp.py"), a.tag, "screendump",
                                json.dumps({"filename": path, "format": "png"})], cwd=a.root, capture_output=True)
                ev({"kind": "shot", "file": path, "ok": os.path.exists(path), "name": st.get("name")})
            elif st["do"] == "tap":
                ev({"kind": "inject", "cmd": "TCH %d %d" % (st["x"], st["y"]), "role": st.get("role")})
                ctl_write("TCH %d %d 1" % (st["x"], st["y"]))
                time.sleep(st.get("ms", 120) / 1000.0)
                ctl_write("TCH %d %d 0" % (st["x"], st["y"]))
            elif st["do"] == "btn":
                ev({"kind": "inject", "cmd": "BTN 0x%x" % st["usage"], "role": st.get("role")})
                ctl_write("BTN 0x%x 1" % st["usage"])
                time.sleep(st.get("ms", 150) / 1000.0)
                ctl_write("BTN 0x%x 0" % st["usage"])
            continue
        time.sleep(0.25)
    for st in steps:
        ev({"kind": "skipped", "step": st, "reason": "anchor not seen or time over"})
    subprocess.run(["python3", "-I", os.path.join(a.root, "run", "qmp.py"), a.tag, "quit"], cwd=a.root,
                   capture_output=True)
    try:
        proc.wait(timeout=90)
    except subprocess.TimeoutExpired:
        # run-emu-ctl.sh is still sleeping out its script: end only its children (the sleep, the dead qemu)
        # so it falls through to its own cleanup (rm of the clone); kill the script itself only as a last resort
        kids = subprocess.run(["pgrep", "-P", str(proc.pid)], capture_output=True, text=True).stdout.split()
        for k in kids:
            subprocess.run(["kill", k])
        try:
            proc.wait(timeout=30)
        except subprocess.TimeoutExpired:
            proc.kill()
    clone = os.path.join(a.root, "run", "images", a.tag + ".hfs")  # never leave the per-run clone behind
    if os.environ.get("KEEP_IMG", "0") != "1" and os.path.exists(clone):
        os.remove(clone)
    ev({"kind": "end"})
    return 0


if __name__ == "__main__":
    sys.exit(main())
