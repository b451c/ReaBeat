#!/usr/bin/env python3
"""Run the ReaBeat UI test in a private REAPER profile (Linux, Windows, macOS).

  run_ui_test.py --reaper REAPER_BINARY --plugin PLUGIN --ort ORT_LIB --model MODEL.onnx --out DIR
                 [--script reabeat_ui_e2e.lua] [--set key=value ...] [--timeout 600]

On macOS REAPER_BINARY is REAPER.app/Contents/MacOS/REAPER. ORT_LIB may have
any file name; it is installed under the name the plugin looks for.

DIR receives results.txt, the window snapshots and their state lines. The
profile (its own reaper.ini and UserPlugins) lives in DIR/profile and is
removed afterwards. Only the REAPER process started here is ever terminated.
Exit code: 0 = every check passed and REAPER quit by itself, 1 = otherwise.
"""
import argparse
import math
import os
import random
import shutil
import struct
import subprocess
import sys
import time
import wave


def snapshot_checks(out):
    """The Apply and Detect buttons must be PAINTED where the state line says."""
    lines, ok = [], True
    try:
        from PIL import Image
    except ImportError:
        return ["SKIP  snapshot pixels (no Pillow)"], True
    for name in sorted(os.listdir(out)):
        if not name.endswith(".state.txt"):
            continue
        png = os.path.join(out, name.replace(".state.txt", ".png"))
        if not os.path.exists(png):
            continue
        with open(os.path.join(out, name), encoding="utf-8") as f:
            state = dict(p.split("=", 1) for p in f.read().split(";") if "=" in p)
        img = Image.open(png).convert("RGB")
        zoom = int(float(state.get("zoom", 1)))
        size = tuple(int(v) * zoom for v in state["client"].split(","))
        if max(abs(a - b) for a, b in zip(img.size, size)) > zoom:  # rounding of the UI scale
            ok = False
            lines.append("FAIL  %s: image %s, window %s" % (name[:-10], img.size, size))

        def gold(x, y):
            if not (0 <= x < img.width and 0 <= y < img.height):
                return False
            r, g, b = img.getpixel((int(x), int(y)))
            return r > 150 and 110 < g < 200 and b < 120 and r > g > b

        # A detection that has just started: the bar is empty, whatever the last one ended with
        if name.startswith("progress-start"):
            x, y, w, h = (float(v) * zoom for v in state["progress"].split(","))
            filled = sum(gold(x + w * i / 40, y + h * 0.15) for i in range(1, 40)) / 39
            ok &= filled < 0.2
            lines.append("%s  %s: progress bar %d %% gold" % ("PASS" if filled < 0.2 else "FAIL", name[:-10], filled * 100))

        # Gold is the next step: Detect without a result, Apply with one
        for control in ("detect", "apply"):
            rect = state.get(control, "-")
            if rect == "-" or (control == "detect" and state.get("detectEnabled") == "0"):  # disabled = gray
                continue
            if control == "detect" and (state.get("detected") == "1" or state.get("detectText") == "Cancel"):
                x, y, w, h = (float(v) * zoom for v in rect.split(","))
                gray = not any(gold(x + w * f, y + 4) for f in (0.1, 0.5, 0.9))
                ok &= gray
                lines.append("%s  %s: the Detect button is gray" % ("PASS" if gray else "FAIL", name[:-10]))
                continue
            x, y, w, h = (float(v) * zoom for v in rect.split(","))
            inner = [(x + w * f, y + 4) for f in (0.1, 0.5, 0.9)] + [(x + w * f, y + h - 4) for f in (0.1, 0.5, 0.9)]
            outer = [(x + w * 0.5, y - 5), (x + w * 0.5, y + h + 5)]
            good = all(gold(*p) for p in inner) and not any(gold(*p) for p in outer)
            ok &= good
            lines.append("%s  %s: %s is painted at %s" % ("PASS" if good else "FAIL", name[:-10], control, rect))
    return lines, ok


def write_clicks(path, seconds, bpm, rate=22050):
    rnd = random.Random(7)
    spb = 60.0 / bpm
    data = bytearray()
    for i in range(int(seconds * rate)):
        t = i / rate
        beat = int(t / spb)
        dt = t - beat * spb
        v = 0.25 * math.exp(-dt * 90) * rnd.uniform(-1, 1)
        if beat % 4 == 0:
            v += 0.7 * math.exp(-dt * 18) * math.sin(2 * math.pi * 55 * dt)
        elif beat % 4 == 2:
            v += 0.35 * math.exp(-dt * 30) * rnd.uniform(-1, 1)
        data += struct.pack("<h", int(max(-1.0, min(1.0, v)) * 32000))
    with wave.open(path, "wb") as f:
        f.setnchannels(1)
        f.setsampwidth(2)
        f.setframerate(rate)
        f.writeframes(bytes(data))


def saved_bounds_check(prof):
    """The window was resized just before quitting with it open: only quitting saves it."""
    path = os.path.join(prof, "reaper-extstate.ini")
    text = open(path, encoding="utf-8", errors="replace").read() if os.path.exists(path) else ""
    line = next((l for l in text.splitlines() if l.startswith("floatpos=")), "floatpos= (missing)")
    ok = line.endswith(" 540 690")
    return "%s  window position saved on quit: %s" % ("PASS" if ok else "FAIL", line), ok


def main():
    ap = argparse.ArgumentParser()
    here = os.path.dirname(os.path.abspath(__file__))
    for a in ("reaper", "plugin", "out"):
        ap.add_argument("--" + a, required=True)
    ap.add_argument("--ort", help="ONNX Runtime library; leave out to test what happens without it")
    ap.add_argument("--model")
    ap.add_argument("--script", default=os.path.join(here, "reabeat_ui_e2e.lua"))
    ap.add_argument("--set", action="append", default=[], help="extra environment variable KEY=VALUE")
    ap.add_argument("--bpm", type=float, default=120, help="tempo of the generated test audio")
    ap.add_argument("--seconds", type=float, default=60, help="its length")
    ap.add_argument("--dockheight", type=int, default=700, help="height of REAPER's docker")
    ap.add_argument("--swellscale", help="Linux: scale of REAPER's own windows, e.g. 1.5")
    ap.add_argument("--licence", help="reaper-license.rk; without it the evaluation dialog covers the window")
    ap.add_argument("--extra-plugin", action="append", default=[])
    ap.add_argument("--timeout", type=int, default=600)
    ap.add_argument("--keep-profile", action="store_true")
    a = ap.parse_args()

    out = os.path.abspath(a.out)
    shutil.rmtree(out, ignore_errors=True)
    prof = os.path.join(out, "profile")
    plugins = os.path.join(prof, "UserPlugins")
    os.makedirs(plugins)
    os.makedirs(os.path.join(prof, "Scripts"))
    shutil.copy(a.plugin, plugins)
    if a.ort:
        # installed next to the plugin under the name ReaBeat looks for first
        arch = os.path.splitext(os.path.basename(a.plugin))[0].replace("reaper_reabeat-", "")
        ort_name = "%sreabeat_onnxruntime-%s%s" % ("" if sys.platform == "win32" else "lib", arch, os.path.splitext(a.plugin)[1])
        shutil.copy(a.ort, os.path.join(plugins, ort_name))
    if a.model:
        shutil.copy(a.model, os.path.join(plugins, "beat_this_final0.onnx"))
    for p in a.extra_plugin:
        shutil.copy(p, plugins)
    shutil.copy(a.script, os.path.join(prof, "Scripts", "__startup.lua"))
    # macOS: the list of plug-ins REAPER has scanned already, by default from the user's own profile. Without it the
    # new profile makes REAPER scan every plug-in of this Mac again, at every start.
    # The list of the other processor does as well.
    launch = []
    if sys.platform == "darwin":
        intel = "x86_64" in os.path.basename(a.plugin)
        launch = ["arch", "-x86_64" if intel else "-arm64"]  # an x86_64 plugin needs the Intel part of REAPER (Rosetta)
        names = ["reaper-vstplugins64.ini", "reaper-vstplugins_arm64.ini"]
        name = names[0 if intel else 1]
        own = [os.path.expanduser("~/Library/Application Support/REAPER/" + n) for n in (name, names[1 if intel else 0])]
        cache = os.environ.get("REABEAT_E2E_VSTCACHE") or next((c for c in own if os.path.isfile(c)), own[0])
        if os.path.isfile(cache):
            shutil.copy(cache, os.path.join(prof, name))
        else:
            print("no plug-in list (%s): REAPER will scan all plug-ins of this Mac now" % cache, file=sys.stderr)
    novst = os.path.join(out, "novst")  # do not scan the plugins of this machine
    os.makedirs(novst)
    with open(os.path.join(prof, "reaper.ini"), "w") as f:
        f.write("[reaper]\nverchk=0\nsplash=0\ndockheight=%d\n" % a.dockheight
                + "".join("%s=%s\n" % (k, novst) for k in ("vstpath", "vstpath64", "vstpath_arm64")) +
                "linux_audio_mode=2\nlinux_audio_srate=44100\nlinux_audio_bsize=512\n"
                "linux_audio_nch_in=2\nlinux_audio_nch_out=2\n"
                # macOS: both devices and a rate must be set, or a fresh profile stops on the audio device dialog
                "coreaudioindevnew=<default system devices>\ncoreaudiooutdevnew=<default system devices>\n"
                "coreaudiosrate=48000\ncoreaudiosrateuse=0\ncoreaudiobs=512\ncoreaudiobsuse=0\ncoreaudioignprojsr=1\n"
                "[audioconfig]\nmode=4\n[nag]\nnag=65535\n[verchk]\nlastt=2000000000\n"
                + ("[.swell]\nui_scale=%s\n" % a.swellscale if a.swellscale else ""))
    with open(os.path.join(out, "blank.rpp"), "w") as f:
        f.write('<REAPER_PROJECT 0.1 "7.0" 0\n>\n')

    clicks = os.path.join(out, "Zażółć gęślą jaźń.wav")
    write_clicks(clicks, a.seconds, a.bpm)
    env = dict(os.environ, REABEAT_TEST_API="1", REABEAT_E2E_OUT=out,
               REABEAT_E2E_DIR=os.path.dirname(os.path.abspath(a.script)).replace("\\", "/"))
    env.update(kv.split("=", 1) for kv in a.set)
    t0 = time.time()
    with open(os.path.join(out, "reaper-stdout.txt"), "w") as log:
        licence_copy = shutil.copy(a.licence, prof) if a.licence else None
        proc = subprocess.Popen(launch + [a.reaper, "-cfgfile", os.path.join(prof, "reaper.ini"), "-nosplash", "-newinst"],
                                cwd=prof, env=env, stdout=log, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL)
        try:
            rc = proc.wait(a.timeout)
            quit_ok = rc == 0
            how = "REAPER quit by itself, exit code %d, %.0f s" % (rc, time.time() - t0)
        except subprocess.TimeoutExpired:
            proc.terminate()
            time.sleep(3)
            if proc.poll() is None:
                proc.kill()
            quit_ok, how = False, "REAPER did not quit within %d s, terminated" % a.timeout
        finally:
            if licence_copy:
                os.remove(licence_copy)

    results = os.path.join(out, "results.txt")
    text = open(results, encoding="utf-8", errors="replace").read() if os.path.exists(results) else ""
    extra, pixels_ok = snapshot_checks(out)
    if a.script.endswith("reabeat_ui_e2e.lua"):
        line, saved_ok = saved_bounds_check(prof)
        extra.append(line)
        pixels_ok &= saved_ok
    extra.append(("PASS  " if quit_ok else "FAIL  ") + how)
    with open(results, "a", encoding="utf-8") as f:
        f.write("\n".join(extra) + "\n")
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    print(text + "\n".join(extra))

    if not a.keep_profile:
        for _ in range(10):
            shutil.rmtree(prof, ignore_errors=True)
            if not os.path.exists(prof):
                break
            time.sleep(1)
        for name in (clicks, clicks + ".reapeaks"):
            if os.path.exists(name):
                os.remove(name)
    ok = quit_ok and pixels_ok and "SUMMARY" in text and "FAIL " not in text
    print("RESULT", "GREEN" if ok else "RED")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
