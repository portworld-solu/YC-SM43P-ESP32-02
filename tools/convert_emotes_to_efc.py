# -*- coding: utf-8 -*-
"""Convert Emote Pack GIFs under spiffs_image/efc_src → spiffs_image/efc/*.efc

Uses the Python encoder shipped with espressif/esp_efc_codec:

  managed_components/espressif__esp_efc_codec/pc/efc_py.py  (encode_frames)

No FFmpeg required — Pillow loads GIF frames → RGB565 → EFC (tile=4, zlib+PRED).

Requires: Python 3 + numpy + pillow

Usage (from project root, after idf.py reconfigure):
  python tools/convert_emotes_to_efc.py
  python tools/convert_emotes_to_efc.py --limit 6
"""
from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "spiffs_image" / "efc_src"
DST = ROOT / "spiffs_image" / "efc"
PC = ROOT / "managed_components" / "espressif__esp_efc_codec" / "pc"


def stem_name(gif: Path) -> str:
    base = re.sub(r"\[[^\]]*\]", "", gif.stem)
    base = base.strip().rstrip("_").replace(" ", "_")
    return base or gif.stem


def rgb_to_rgb565(rgb: np.ndarray) -> np.ndarray:
    r = (rgb[..., 0].astype(np.uint16) >> 3) & 0x1F
    g = (rgb[..., 1].astype(np.uint16) >> 2) & 0x3F
    b = (rgb[..., 2].astype(np.uint16) >> 3) & 0x1F
    return np.ascontiguousarray((r << 11) | (g << 5) | b, dtype="<u2")


def load_gif_rgb565(path: Path, max_side: int) -> np.ndarray:
    im = Image.open(path)
    frames = []
    # Composite onto a stable canvas so disposal methods stay correct.
    canvas = Image.new("RGBA", im.size, (0, 0, 0, 255))
    try:
        while True:
            frame = im.convert("RGBA")
            canvas.paste(frame, (0, 0), frame)
            rgb_img = canvas.convert("RGB")
            if max_side > 0 and max(rgb_img.size) > max_side:
                rgb_img.thumbnail((max_side, max_side), Image.Resampling.LANCZOS)
            rgb = np.asarray(rgb_img, dtype=np.uint8)
            frames.append(rgb_to_rgb565(rgb))
            im.seek(im.tell() + 1)
    except EOFError:
        pass
    if not frames:
        raise RuntimeError(f"no frames in {path.name}")
    return np.stack(frames, axis=0)


def main() -> int:
    ap = argparse.ArgumentParser(description="GIF → EFC via esp_efc_codec efc_py.encode_frames")
    ap.add_argument("--limit", type=int, default=0, help="convert at most N GIFs (0=all)")
    ap.add_argument("--max-side", type=int, default=320,
                    help="downscale longest side before encode (0=keep native; default 320 for 480 panels)")
    ap.add_argument("--no-compress", action="store_true", help="disable zlib container")
    ap.add_argument("--legacy", action="store_true", help="legacy tile opcodes (no PRED)")
    args = ap.parse_args()

    DST.mkdir(parents=True, exist_ok=True)
    if not SRC.is_dir():
        print(f"missing GIF sources: {SRC}")
        return 1
    if not (PC / "efc_py.py").is_file():
        print(f"efc_py.py not found: {PC / 'efc_py.py'}")
        print("Run: idf.py reconfigure")
        return 2

    sys.path.insert(0, str(PC))
    import efc_py  # noqa: E402

    gifs = sorted(SRC.glob("*.gif"))
    if not gifs:
        print(f"no GIFs in {SRC}")
        return 1
    if args.limit > 0:
        gifs = gifs[: args.limit]

    ok = 0
    for g in gifs:
        out = DST / f"{stem_name(g)}.efc"
        print(f"encode {g.name} ...")
        try:
            frames = load_gif_rgb565(g, args.max_side)
            blob = efc_py.encode_frames(
                frames,
                tile=4,
                compress=not args.no_compress,
                legacy=args.legacy,
            )
            out.write_bytes(blob)
            print(f"ok  {out.name}  {frames.shape[0]}f {frames.shape[2]}x{frames.shape[1]}  "
                  f"{len(blob)/1024:.1f} KiB")
            ok += 1
        except Exception as e:
            print(f"fail {g.name}: {e}")
    print(f"converted {ok}/{len(gifs)} — rebuild & flash storage")
    return 0 if ok else 3


if __name__ == "__main__":
    raise SystemExit(main())
