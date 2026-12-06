"""A README clip (animated AVIF) against the video it was made from, frame by frame (encode.sh runs it).

check_clip.py <clip.avif> <video.mp4> [--ss START --t LENGTH] [--vf FILTERS] [--ffmpeg PATH] [--limit N] [--max-mb N] [--print-limit] [--mean-limit N] [--bias-limit N]

The clip is decoded by ffmpeg (libaom) at its own size and rate. The video is cut, filtered and brought to
the clip's rate and size exactly as encode.sh gave it to the encoder (VF, fps, a lanczos scale), so each
clip frame is compared with the very picture it was made from and what remains is the encoder's own loss.
A frame is compared by 8x8 block (the block's mean absolute difference over R, G and B, 0-255). Prints
the worst block of the worst frame, the median over the frames of each frame's worst block, the mean
difference of all pixels, the mean signed difference of each colour (the clip's minus the video's) and the
frame counts. Exits 1 when the clip has not the video's frames, when the worst block is above --limit
(30), the file above its game's size limit (limits.json, or --max-mb), the mean difference above --mean-limit (4) or a colour's mean signed difference above --bias-limit
(2 levels).

What it is for: a clip with the colours of another matrix than the video's (BT.601 data labelled BT.709
takes 2.6 levels off green and 1.3 off red: too little to see at a glance), a missing or repeated stretch,
a size other than the one asked for. The eight clips at crf 9-33: worst block 11-20, mean difference
1.3-3.7, colour bias from -0.4 to +1.3 (the video's frames are scaled in YUV and the clip's picture in
RGB, which leaves a little red and blue over; the same chain checked against itself gives 0.0).
"""
import argparse
import json
import os
import re
import subprocess
import sys

import numpy as np

# An AVIF written by ffmpeg or libavif has the first picture as an item (stream 0) and the animation as a
# track (the last video stream); the decoder is named, as ffmpeg has no other for AV1 without hardware.
DECODER = ["-c:v", "libaom-av1"]


def limit_mb(clip):
    """The size limit in MB of a clip named <game>-cutscene.avif: limits.json's one table (the others' default)."""
    table = json.load(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "limits.json")))
    return table["mb"].get(os.path.basename(clip).split("-")[0], table["default_mb"])


def probe(clip, ffmpeg):
    """(width, height, fps, frames' stream index) of the clip's animation."""
    info = subprocess.run([ffmpeg, "-hide_banner", *DECODER, "-i", clip], capture_output=True, text=True).stderr
    streams = re.findall(r"Stream #0:(\d+)[^\n]*Video: [^\n]*?, (\d+)x(\d+)[^\n]*?, ([\d.]+) fps", info)
    if not streams:
        raise SystemExit(f"check_clip: {clip}: no video stream ({info.strip().splitlines()[-1] if info.strip() else 'ffmpeg printed nothing'})")
    index, width, height, fps = streams[-1]
    return int(width), int(height), float(fps), int(index)


def frames(command, size):
    """The raw rgb24 frames ffmpeg writes: arrays of the given size."""
    pipe = subprocess.Popen(command, stdout=subprocess.PIPE, stdin=subprocess.DEVNULL)
    width, height = size
    while len(chunk := pipe.stdout.read(width * height * 3)) == width * height * 3:
        yield np.frombuffer(chunk, np.uint8).reshape(height, width, 3).astype(np.int16)
    pipe.stdout.close()
    pipe.wait()


def measure(clip, video, ffmpeg="ffmpeg", cut=(), vf=""):
    """(worst block, median of the frames' worst blocks, mean difference, mean signed difference of R, G and B,
    clip frames, video frames)."""
    width, height, fps, index = probe(clip, ffmpeg)
    shown = frames([ffmpeg, "-v", "error", *DECODER, "-i", clip, "-map", f"0:{index}", "-an", "-fps_mode", "passthrough",
                    "-f", "rawvideo", "-pix_fmt", "rgb24", "-"], (width, height))
    wanted = frames([ffmpeg, "-v", "error", *cut, "-i", video, "-an", "-vf",
                     f"{vf + ',' if vf else ''}fps={fps:g},scale={width}:{height}:flags=lanczos",
                     "-f", "rawvideo", "-pix_fmt", "rgb24", "-"], (width, height))
    worst, means, bias, count, expected = [], [], [], 0, 0
    for got in shown:
        count += 1
        want = next(wanted, None)
        if want is None:
            break
        expected += 1
        signed = got - want
        bias.append(signed.mean(axis=(0, 1)))
        diff = np.abs(signed).mean(axis=2)
        worst.append(diff[:height // 8 * 8, :width // 8 * 8].reshape(height // 8, 8, width // 8, 8).mean(axis=(1, 3)).max())
        means.append(diff.mean())
    expected += sum(1 for _ in wanted)
    if not worst:
        raise SystemExit(f"check_clip: {clip}: no frames compared")
    return max(worst), float(np.median(worst)), float(np.mean(means)), np.mean(bias, axis=0), count, expected


def main():
    if len(sys.argv) == 3 and sys.argv[1] == "--print-limit":  # encode.sh asks: the limit in MB of that clip's game
        print(limit_mb(sys.argv[2]))
        return 0
    ap = argparse.ArgumentParser()
    ap.add_argument("clip")
    ap.add_argument("video", help="the clip's MP4, or the recording it was cut from (--ss, --t, --vf)")
    ap.add_argument("--ffmpeg", default="ffmpeg")
    ap.add_argument("--ss", help="start of the cut encode.sh gave the encoder")
    ap.add_argument("--t", help="length of that cut")
    ap.add_argument("--vf", default="", help="encode.sh's VF, filters before the rate and the scaling")
    ap.add_argument("--limit", type=float, default=30)
    ap.add_argument("--max-mb", type=float, help="size limit in 10^6 bytes (default: limits.json's for the clip's game)")
    ap.add_argument("--mean-limit", type=float, default=4)
    ap.add_argument("--bias-limit", type=float, default=2)
    args = ap.parse_args()
    cut = [*(["-ss", args.ss] if args.ss else []), *(["-t", args.t] if args.t else [])]
    worst, median, mean, bias, count, expected = measure(args.clip, args.video, args.ffmpeg, cut, args.vf)
    print(f"{args.clip}: {count} frames of {expected}, worst 8x8 block {worst:.1f}, median of the frames' worst {median:.1f}, "
          f"mean difference {mean:.2f}, colour bias R {bias[0]:+.2f} G {bias[1]:+.2f} B {bias[2]:+.2f}")
    if count != expected:
        print(f"check_clip: the clip has {count} frames, the video {expected}", file=sys.stderr)
    size, max_mb = os.path.getsize(args.clip), args.max_mb or limit_mb(args.clip)
    if size > max_mb * 1e6:
        print(f"check_clip: {size} bytes, over the {max_mb:g} MB limit", file=sys.stderr)
    return 1 if size > max_mb * 1e6 or count != expected or worst > args.limit or mean > args.mean_limit or abs(bias).max() > args.bias_limit else 0


if __name__ == "__main__":
    sys.exit(main())
