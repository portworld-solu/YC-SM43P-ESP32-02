# -*- coding: utf-8 -*-
"""Resize Emote Pack GIFs into spiffs_image/gif for LVGL lv_gif demo (default 200px)."""
from __future__ import annotations

import argparse
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "spiffs_image" / "efc_src"
DST = ROOT / "spiffs_image" / "gif"


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--max-side", type=int, default=200)
    ap.add_argument("--limit", type=int, default=0)
    args = ap.parse_args()
    DST.mkdir(parents=True, exist_ok=True)
    gifs = sorted(SRC.glob("*.gif"))
    if args.limit > 0:
        gifs = gifs[: args.limit]
    if not gifs:
        print(f"no source GIFs in {SRC}")
        return 1
    ok = 0
    for g in gifs:
        im = Image.open(g)
        frames = []
        durations = []
        try:
            while True:
                fr = im.convert("RGBA")
                if max(fr.size) > args.max_side:
                    fr.thumbnail((args.max_side, args.max_side), Image.Resampling.LANCZOS)
                frames.append(fr)
                durations.append(im.info.get("duration", 80))
                im.seek(im.tell() + 1)
        except EOFError:
            pass
        if not frames:
            continue
        out = DST / g.name.split("[")[0].rstrip("_ ").replace(" ", "_")
        if not out.suffix:
            out = out.with_suffix(".gif")
        frames[0].save(
            out,
            save_all=True,
            append_images=frames[1:],
            duration=durations,
            loop=0,
            disposal=2,
            optimize=True,
        )
        print(f"ok {out.name} {frames[0].size} {len(frames)}f")
        ok += 1
    print(f"prepared {ok}/{len(gifs)} → {DST}")
    return 0 if ok else 3


if __name__ == "__main__":
    raise SystemExit(main())
