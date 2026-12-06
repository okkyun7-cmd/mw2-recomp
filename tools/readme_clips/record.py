"""One run of a game on the Thor at the Best looking preset, the statistics line ON, recorded: a README clip's source.

record.py <game> [--method screenrecord|scrcpy] [--bit-rate 40M] [--tag T] [--seconds N] [--record N] [--keep] [--no-install]
        [--files DIR] [--image PATH] [--post SHELL] [--options A=B,C=D] [--display ID] [--cbr]

The recipe of each game (console, input script, title, how long to run and record) is the one of the first clips (1 December 2026), so
the scene is the same one; the test app is the debug build under the suffix (docs/visualqa.md, Building the test apps), played from
the disc image in the phone's Download folder. Writes <out>/<game><tag>.mp4, .game.log, .offset.txt (recording start minus the run's
clock, to read the game log's frames a second against the recording) and .rate.txt (the file's real bit rate).
The lock of the Thor (device-locks/thor.lock, docs/visualqa.md) is the caller's. Environment: ADB, FFMPEG, SCRCPY.
"""
import argparse
import os
import re
import subprocess
import sys
import threading
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "visualqa"))
import device as phone  # noqa: E402
import scenarios  # noqa: E402

ADB = phone.find_adb()
FFMPEG = os.environ.get("FFMPEG", "ffmpeg")
SCRCPY = os.environ.get("SCRCPY", "scrcpy")
SERIAL = "f4ecf93d"  # the Thor
TO_LEVEL = "8:start,11:start,14:start,17:start,20:start,50:a,55:a,60:a"
AW_TAPS = ",".join(f"{132.40 + 0.17 * i:.2f}:x:0.08" for i in range(70))  # 70 taps of 0.08 s at 0.17 s spacing (cutscenes2 proposal)
BO3_IMAGE = ["Call of Duty - Black Ops III (USA, Europe) (En,Fr,De,Es,It,Pt,Pl,Ru).iso"]  # visualqa has no entry for it
# game: (run seconds, console, inputs, title, record seconds)
RECIPES = {
    "mw3": (130, "24:set ui_autoContinue 1;25:devmap sp_intro", TO_LEVEL, "CAMPAIGN", 98),
    "mw2": (90, "24:set ui_autoContinue 1;25:devmap gulag", TO_LEVEL, "CAMPAIGN", 72),
    "cod4": (110, "24:set ui_autoContinue 1;25:devmap cargoship", TO_LEVEL, "CAMPAIGN", 72),
    "aw": (162, "24:set ui_autoContinue 1;25:devmap seoul", TO_LEVEL + "," + AW_TAPS, "CAMPAIGN", 165),
    "waw": (172, "34:devmap mak", "8:start,12:a,16:start,20:start,24:start", "CAMPAIGN", 122),
    "bo1": (172, "30:devmap cuba", "8:start,11:start,14:start,22:a,26:a,75:a,80:a", "CAMPAIGN", 128),
    "ghosts": (150, "24:set ui_autoContinue 1;25:devmap prologue", TO_LEVEL, "CAMPAIGN", 88),
    # the flyover is at 72 s of this run; a second run with --inputs "...,66:a,76:a" skips the character film (the alley, from 84 s)
    "bo3": (175, "", "20:a,28:a,36:a,46:a,56:a,66:a", "MULTIPLAYER", 170),
}


def main():
    p = argparse.ArgumentParser()
    p.add_argument("game")
    p.add_argument("--method", default="screenrecord", choices=["screenrecord", "scrcpy"])
    p.add_argument("--bit-rate", default="40M")
    p.add_argument("--tag", default="")
    p.add_argument("--seconds", type=int, default=None)
    p.add_argument("--record", type=int, default=None, help="seconds recorded (default: the recipe's)")
    p.add_argument("--keep", action="store_true")
    p.add_argument("--no-install", action="store_true")
    p.add_argument("--files", default=None)
    p.add_argument("--image", default=None)
    p.add_argument("--post", default="", help="phone shell command run after provisioning")
    p.add_argument("--options", default="")
    p.add_argument("--inputs", default=None, help="MW2_INPUT_SCRIPT instead of the recipe's")
    p.add_argument("--display", default="0", help="scrcpy --display-id")
    p.add_argument("--cbr", action="store_true", help="scrcpy: constant bit rate mode")
    p.add_argument("--suffix", default=".rc4", help="the test apps' package suffix")
    p.add_argument("--apks", default="apk", help="folder with <game><suffix>.apk and <game>-game<suffix>.apk")
    p.add_argument("--out", default="raw", help="folder for the recordings")
    a = p.parse_args()
    game = a.game
    seconds, console, inputs, title, rec_seconds = RECIPES[game]
    inputs = a.inputs or inputs
    seconds = a.seconds or seconds
    rec_seconds = a.record or rec_seconds
    OUT, APKS = Path(a.out), Path(a.apks)
    OUT.mkdir(parents=True, exist_ok=True)
    dev = phone.Device(SERIAL, suffix=a.suffix, adb=ADB)
    package = dev.package(game)
    files = None
    for candidate in (a.files, scenarios.TEST_FILES.get(game)):  # never the owner's app folder
        if candidate and dev.has(f"{candidate}/default.xex"):
            files = candidate
            break
    image = a.image
    if image is None:
        image = dev.disc_image(game, scenarios.DISC_IMAGES.get(game) or BO3_IMAGE)
    print("image", image, "files", files, flush=True)
    options = {"MW2_REPORT": "1", "MW2_REPORT_SECONDS": "1", "MW2_RUN_SECONDS": str(seconds),
               "MW2_CONSOLE": console, "MW2_INPUT_SCRIPT": inputs}
    for item in filter(None, a.options.split(",")):
        k, _, v = item.partition("=")
        options[k] = v
    prefs = {"showStats": True, "touchControls": False, "graphicsPreset": 3, "resolutionScale": 1.0, "sunShadows": 1,
             "renderScale": 1, "scene": 1, "depthOfField": True, "fpsCapFollowsScreen": True,
             "bestLookingChipMs." + title: 99.0}  # render multiplier 1x, as the clips of 1 December
    clock = None
    remote = f"/sdcard/rc4_{game}{a.tag}.mp4"
    local = OUT / f"{game}{a.tag}.mp4"
    try:
        if not a.no_install:
            dev.install(game, str(APKS))
        lend = files is not None and scenarios.TEST_FILES.get(game) == files and game in ("aw", "ghosts")
        dev.provision(game, image, files, packages=lend, more_prefs=dict(prefs, autoLaunch=True))
        if game == "bo3":  # the title update and the map packs, as visualqa's prepared apps have them
            ext = dev.external(game)
            print(dev.shell(f"mkdir -p {ext}/dlc && cp /sdcard/Download/4156091D/00000002/* /sdcard/Download/4156091D/000B0000/* {ext}/dlc/ && cp {files}/default_zm.xex {ext}/game/", timeout=1800)[-200:], flush=True)
        if a.post:
            print(dev.shell(a.post, timeout=3600)[-300:], flush=True)
        clock = dev.start(game, title, options)
        result = {}
        if a.method == "screenrecord":
            def rec():
                said = dev.shell(f"date +%s.%N; screenrecord --size 1920x1080 --bit-rate {a.bit_rate} --time-limit {rec_seconds} {remote}",
                                 timeout=rec_seconds + 90)
                result["start"] = float(said.split()[0])
            t = threading.Thread(target=rec)
            t.start()
            t.join()
        else:
            cmd = [str(SCRCPY), "--serial", SERIAL, f"--display-id={a.display}", "--no-playback", "--no-control", "--no-audio",
                   f"--time-limit={rec_seconds}", f"--video-bit-rate={a.bit_rate}", "--video-codec=h264", "-r", str(local)]
            if a.cbr:
                cmd.append("--video-codec-options=bitrate-mode:int=2")
            env = dict(os.environ, ADB=ADB)
            result["start"] = time.time()
            subprocess.run(cmd, env=env, timeout=rec_seconds + 120, stdin=subprocess.DEVNULL)
        nought = clock.nought()
        print("nought", nought, "rec start", result.get("start"), flush=True)
        if nought is not None and "start" in result:
            (OUT / f"{game}{a.tag}.offset.txt").write_text(f"{result['start'] - nought:.3f}\n")
        if a.method == "screenrecord":
            dev.adb("pull", remote, str(local), check=True)
            dev.shell(f"rm -f {remote}")
        try:
            dev.pull_log(game, OUT / f"{game}{a.tag}.game.log")
        except RuntimeError as error:
            print("no game log:", error)
        info = subprocess.run([FFMPEG, "-hide_banner", "-i", str(local)], capture_output=True, text=True).stderr
        line = " ".join(re.findall(r"Duration: [^,]*, start: [^,]*, bitrate: [^\n]*|Stream #0:0[^\n]*", info))
        (OUT / f"{game}{a.tag}.rate.txt").write_text(f"{local.stat().st_size} bytes; {line}\n")
        print("recorded", local, local.stat().st_size, line, flush=True)
    finally:
        if clock:
            clock.close()
        dev.stop(game)
        if not a.keep:
            dev.remove(game)
        print("removed", flush=True)


if __name__ == "__main__":
    main()
