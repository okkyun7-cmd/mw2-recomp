"""The READMEs' clips (docs/media/<game>-cutscene.avif) are animated AVIFs that loop, in the colours they are labelled
with, within the size tools/readme_clips/README.md gives, and every README shows its own.

An AVIF is read here by its boxes (ISO base media file format), with no decoder: the clip is an `avis` file with
a track of one stretch of equal frame times, an edit list that repeats (a viewer loops it for ever), the size and
frame rate encode.sh writes, and the colour label BT.709, limited range, that the picture was converted to.
"""
import json
import re
import struct
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
LIMITS = json.loads((ROOT / "tools/readme_clips/limits.json").read_text())  # the one table, check_clip.py reads it too
WIDTH, HEIGHT, FPS = 960, 540, 30
GAMES = ["mw3", "mw2", "cod4", "aw", "bo3", "waw", "bo1", "ghosts"]
README = {"mw3": "README.md", **{game: f"README-{game.upper()}.md" for game in GAMES if game != "mw3"}}
# The boxes that hold others, with the bytes of a full box's version and flags that come before its children.
CONTAINERS = {b"moov": 0, b"trak": 0, b"edts": 0, b"mdia": 0, b"minf": 0, b"stbl": 0, b"meta": 4, b"iprp": 0, b"ipco": 0}


def boxes(data, start=0, end=None, path=b""):
    """(path, type, body start, body end) of every box in data[start:end], the containers' children too."""
    end = len(data) if end is None else end
    while start + 8 <= end:
        size, kind = struct.unpack(">I4s", data[start:start + 8])
        header = 8
        if size == 1:
            size, header = struct.unpack(">Q", data[start + 8:start + 16])[0], 16
        elif size == 0:
            size = end - start
        yield path, kind, start + header, start + size
        if kind in CONTAINERS:
            yield from boxes(data, start + header + CONTAINERS[kind], start + size, path + b"/" + kind)
        start += size


def clip_info(data):
    """The facts of an animated AVIF: brand, size, frames, frame time (ticks), timescale, whether it repeats, colour label."""
    info = {"frames": 0, "repeat": False}
    for path, kind, begin, finish in boxes(data):
        body = data[begin:finish]
        if kind == b"ftyp":
            info["brand"] = body[:4].decode()
        elif kind == b"ispe":
            info["size"] = struct.unpack(">II", body[4:12])
        elif kind == b"colr" and body[:4] == b"nclx":
            primaries, transfer, matrix, flags = struct.unpack(">HHHB", body[4:11])
            info["colour"] = (primaries, transfer, matrix, bool(flags & 0x80))
        elif kind == b"mdhd":
            info["timescale"] = struct.unpack(">I", body[12:16])[0]
        elif kind == b"stts":
            count = struct.unpack(">I", body[4:8])[0]
            entries = struct.unpack(f">{2 * count}I", body[8:8 + 8 * count])
            info["frames"] = sum(entries[0::2])
            info["deltas"] = set(entries[1::2])
        elif kind == b"elst":
            info["repeat"] = bool(int.from_bytes(body[1:4], "big") & 1)
    return info


class ReadmeClipsTest(unittest.TestCase):
    def test_every_game_has_a_clip_that_loops_within_the_size(self):
        for game in GAMES:
            with self.subTest(game=game):
                data = (ROOT / f"docs/media/{game}-cutscene.avif").read_bytes()
                info = clip_info(data)
                self.assertEqual(info["brand"], "avis", "not an animation")
                self.assertEqual(info["size"], (WIDTH, HEIGHT))
                self.assertGreater(info["frames"], FPS * 5)
                self.assertEqual(len(info["deltas"]), 1, "frame times that differ")
                fps = info["timescale"] / info["deltas"].pop()
                self.assertAlmostEqual(fps, FPS, delta=0.01)
                self.assertTrue(info["repeat"], "no repeating edit list: a viewer plays it once")
                self.assertEqual(info["colour"], (1, 1, 1, False), "BT.709, limited range: what encode.sh converts to")
                self.assertLessEqual(len(data), LIMITS["mb"].get(game, LIMITS["default_mb"]) * 1e6)

    def test_every_readme_shows_its_clip(self):
        # The private repository has the eight READMEs. A public mirror has its own game's only, as README.md (tools/release/release.py
        # renames that one and drops the others), and this file cannot tell which game that is: it has to show one clip of the eight.
        present = {game: name for game, name in README.items() if (ROOT / name).is_file()}
        self.assertTrue(present, "no README at all")
        mirror = len(present) == 1
        for game, name in present.items():
            with self.subTest(readme=name):
                text = (ROOT / name).read_text(encoding="utf-8")
                clips = re.findall(r"docs/media/[\w-]+-cutscene\.\w+", text)
                if mirror:
                    self.assertEqual(len(clips), 1)
                    self.assertIn(clips[0], [f"docs/media/{other}-cutscene.avif" for other in GAMES])
                else:
                    self.assertEqual(clips, [f"docs/media/{game}-cutscene.avif"])
                self.assertTrue((ROOT / clips[0]).is_file())

    def test_no_clip_is_left_in_the_old_format(self):
        self.assertEqual(sorted((ROOT / "docs/media").glob("*.webp")), [])


if __name__ == "__main__":
    unittest.main()
