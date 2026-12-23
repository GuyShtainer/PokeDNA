#!/usr/bin/env python3
"""b566_retail.py -- walk a retail Gen-3 game in headless mGBA and take the cartridge save back out.

usage: b566_retail.py ROM SAV OUTDIR SCRIPT
SCRIPT is a comma list of:
  wN       run N frames
  sNAME    screenshot -> OUTDIR/NAME.png
  xNAME    export the cartridge save (128 KiB) -> OUTDIR/NAME.sav
  KEY[*n]  press KEY n times (8 frames held, 16 settle). KEY: A B SELECT START RIGHT LEFT UP DOWN R L
The ROM and SAV given are only read."""
import os
import sys

import pdna_paths

sys.path.insert(0, str(pdna_paths.rec2mp4_vendor()))
import mgba.core, mgba.image, mgba.log, mgba.vfs  # noqa: E401,E402

KEYS = {"A": 0, "B": 1, "SELECT": 2, "START": 3, "RIGHT": 4, "LEFT": 5, "UP": 6, "DOWN": 7, "R": 8, "L": 9}


def main() -> None:
    rom, sav, out, script = sys.argv[1:5]
    mgba.log.silence()
    os.makedirs(out, exist_ok=True)
    core = mgba.core.load_path(rom)
    img = mgba.image.Image(*core.desired_video_dimensions())
    core.set_video_buffer(img)
    with open(sav, "rb") as f:
        data = f.read()
    vf = mgba.vfs.VFile.fromEmpty()          # our own buffer, so the game's flash writes can be read back
    vf.write(data, len(data))
    vf.seek(0, 0)
    core.load_save(vf)
    core.reset()

    def run(n: int) -> None:
        for _ in range(n):
            core.run_frame()

    for tok in script.split(","):
        tok = tok.strip()
        if not tok:
            continue
        key, _, times = tok.partition("*")
        if key in KEYS:
            for _ in range(int(times or 1)):
                core.set_keys(raw=1 << KEYS[key])
                run(8)
                core.set_keys(raw=0)
                run(16)
        elif tok[0] == "w":
            run(int(tok[1:]))
        elif tok[0] == "s":
            path = os.path.join(out, tok[1:] + ".png")
            img.to_pil().convert("RGB").save(path)
            print("shot", path)
        elif tok[0] == "x":
            path = os.path.join(out, tok[1:] + ".sav")
            vf.seek(0, 0)
            with open(path, "wb") as f:
                f.write(bytes(vf.read_all(131072)))
            print("save", path)
        else:
            sys.exit("unknown token: " + tok)


if __name__ == "__main__":
    main()
