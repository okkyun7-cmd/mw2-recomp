#!/usr/bin/env python3
"""known_pipelines.py <out.inc> [--note <text>]... <game.log or list.inc> [<game.log or list.inc> ...]

Writes the list of pipelines a title's levels are known to be drawn with
(runtime/gpu/vulkan/known_pipelines.h) from the logs of runs of them: every
pipeline the runs built (the log's `renderer: building pipeline` lines), in
the order the first log came to them, then what each later log adds. A line
is the names of two of the title's programs (hashes of their microcode, as
the renderer names them) and the state they were drawn with; nothing of the
title's own is read or written. A source that ends in `.inc` is a list
written before (the output's own name too: it is read before it is written),
so the logs of later runs add to a list whose logs are gone. `--note` puts a
line into the list's heading -- which runs these were, of which build -- and
a list written before keeps the notes it has.

The runs have to be ones of the renderer the list is for, with the app's
defaults, on a device of whole pipelines and dynamic rendering (the K56's
Mali): another renderer, or another device's formats, names pipelines no
draw of this one asks for, which are then compiled for nothing.

    python tools/known_pipelines.py runtime/gpu/vulkan/known_bo1.inc <run>/game.log <another run>/game.log
    python tools/known_pipelines.py runtime/gpu/vulkan/known_bo1.inc runtime/gpu/vulkan/known_bo1.inc <a later run>/game.log
"""
import re
import sys

BUILT = re.compile(r"renderer: building pipeline ([0-9A-F]{16})/([0-9A-F]{16}) \(c=(\d+), d=(\d+), topo=(\d+), s=(\d+), "
                   r"blend=([0-9A-F]{8}), mask=([0-9A-F]+), depth=([0-9A-F]{8}), mode=([0-9A-F]{8})")
DEVICE = re.compile(r"\[i\] device: (.*?); fallbacks")
LISTED = re.compile(r"\{ 0x([0-9A-F]{16})ull, 0x([0-9A-F]{16})ull, (\d+), (\d+), (\d+), 0x([0-9A-F]{8}), 0x([0-9A-F]+), (\d+) \},")
LISTED_ON = re.compile(r"// Built on: (.*)")
NOTED = re.compile(r"// Note: (.*)")


def read(path):
    """The pipelines a log (or a list written before) names, in its order, and the device it says it ran on."""
    if path.endswith(".inc"):
        return read_list(path)
    keys, device = [], None
    seen = set()
    with open(path, encoding="utf-8", errors="replace") as log:
        for line in log:
            if device is None:
                said = DEVICE.search(line)
                if said:
                    device = said.group(1)
            built = BUILT.search(line)
            if not built:
                continue
            vertex, pixel, colour, depth, topology, samples, blend, mask, depth_control, mode = built.groups()
            # A device of render passes keys a pipeline by the depth and mode registers too: not a list for this.
            if int(depth_control, 16) or int(mode, 16):
                raise SystemExit(f"{path}: a pipeline keyed by the depth control or the mode: not a device of dynamic rendering")
            key = (vertex, pixel, int(colour), int(depth), int(topology), blend, int(mask, 16) & 0xF, int(samples))
            if key not in seen:
                seen.add(key)
                keys.append(key)
    return keys, device


def read_list(path):
    keys, device = [], None
    with open(path, encoding="utf-8") as file:
        for line in file:
            on = LISTED_ON.match(line)
            if on and device is None:
                device = on.group(1).strip()
            listed = LISTED.match(line)
            if listed:
                vertex, pixel, colour, depth, topology, blend, mask, samples = listed.groups()
                keys.append((vertex, pixel, int(colour), int(depth), int(topology), blend, int(mask, 16), int(samples)))
    return keys, device


def notes_of(path):
    """The notes a list written before has in its heading."""
    with open(path, encoding="utf-8") as file:
        return [noted.group(1).strip() for noted in map(NOTED.match, file) if noted]


def main(arguments):
    notes = []
    while "--note" in arguments:
        at = arguments.index("--note")
        if at + 1 >= len(arguments):
            raise SystemExit(__doc__)
        notes.append(arguments[at + 1])
        del arguments[at:at + 2]
    if len(arguments) < 2:
        raise SystemExit(__doc__)
    out, logs = arguments[0], arguments[1:]
    listed, seen, devices, counts, kept = [], set(), [], [], []
    for path in logs:
        keys, device = read(path)
        if path.endswith(".inc"):
            kept += [note for note in notes_of(path) if note not in kept]
        if device and device not in devices:
            devices.append(device)
        added = 0
        for key in keys:
            if key not in seen:
                seen.add(key)
                listed.append(key)
                added += 1
        counts.append((len(keys), added))
    notes = kept + [note for note in notes if note not in kept]
    runs = sum(1 for path in logs if not path.endswith(".inc"))
    lists = len(logs) - runs
    with open(out, "w", encoding="utf-8", newline="\n") as file:
        file.write("// Written by tools/known_pipelines.py from %sthe logs of %d run(s): %d pipelines (%s).\n"
                   % ("%d list(s) written before and " % lists if lists else "", runs, len(listed),
                      "; ".join("%d, %d of them new" % count for count in counts)))
        for note in notes:
            file.write("// Note: %s\n" % note)
        for device in devices:
            file.write("// Built on: %s\n" % device)
        file.write("// vertex program, pixel program, colour format, depth format, topology, blend control, colour mask, samples\n")
        for vertex, pixel, colour, depth, topology, blend, mask, samples in listed:
            file.write("{ 0x%sull, 0x%sull, %d, %d, %d, 0x%s, 0x%X, %d },\n"
                       % (vertex, pixel, colour, depth, topology, blend, mask, samples))
    print("%s: %d pipelines from %d source(s)" % (out, len(listed), len(logs)))


if __name__ == "__main__":
    main(sys.argv[1:])
