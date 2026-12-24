#!/usr/bin/env python3
"""Turns the Sora TTFs in tools/fonts/sora into LVGL fonts in src/fonts.

The 480x272 printing screen is drawn in Sora at the sizes in its mockup. Bigger
screens scale those sizes with the screen height. Each weight/size pair is one
file, so a board only links the sizes its screen uses.

    python3 tools/make_fonts.py
"""
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "tools" / "fonts" / "sora"
OUT = ROOT / "src" / "fonts"

# Mockup pixels at 480x272, then the same sizes scaled to 480x320 and 800x480.
SIZES = {
    400: [11, 12, 13, 14, 19],
    600: [10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 25, 26, 28, 30],
    700: [13, 14, 16, 17, 20, 22, 25, 26, 28, 30, 34, 39, 40, 60],
}
WEIGHT_FILE = {400: "Sora-Regular.ttf", 600: "Sora-SemiBold.ttf", 700: "Sora-Bold.ttf"}
RANGE = "0x20-0x7E,0xB0"  # Latin, digits, punctuation, degree


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    for weight, sizes in SIZES.items():
        ttf = SRC / WEIGHT_FILE[weight]
        for size in sizes:
            name = f"sora_{weight}_{size}"
            dest = OUT / f"{name}.c"
            subprocess.check_call([
                "npx", "--yes", "lv_font_conv",
                "--font", str(ttf.relative_to(ROOT)),
                "--size", str(size),
                "--bpp", "4",
                "--format", "lvgl",
                "--lv-include", "lvgl.h",
                "--range", RANGE,
                "--force-fast-kern-format",
                "--no-compress",
                "-o", str(dest.relative_to(ROOT)),
            ], cwd=ROOT)
            # lv_font_conv writes the paths it was given into the header comment.
            text = dest.read_text().replace(str(ROOT) + "/", "")
            dest.write_text(guard(name) + text + "#endif\n")
            print(f"wrote {dest.relative_to(ROOT)}")


SET272 = {
    "sora_400_11", "sora_400_12", "sora_400_13", "sora_400_14",
    "sora_600_10", "sora_600_11", "sora_600_12", "sora_600_13", "sora_600_14", "sora_600_15", "sora_600_16", "sora_600_17",
    "sora_700_13", "sora_700_14", "sora_700_17", "sora_700_22", "sora_700_28", "sora_700_34",
}
SET320 = {
    "sora_400_13", "sora_600_13", "sora_600_16", "sora_600_18", "sora_600_19", "sora_600_20",
    "sora_700_16", "sora_700_20", "sora_700_26", "sora_700_40",
}
SET480 = {
    "sora_400_19", "sora_600_20", "sora_600_25", "sora_600_26", "sora_600_28", "sora_600_30",
    "sora_700_25", "sora_700_30", "sora_700_39", "sora_700_60",
}


def guard(name):
    conds = []
    if name in SET272:
        conds.append("SCREEN_H == 272")
    if name in SET320:
        conds.append("SCREEN_H == 320")
    if name in SET480:
        conds.append("SCREEN_H >= 480")
    return "#if !defined(SCREEN_H) || " + " || ".join(conds) + "\n"


if __name__ == "__main__":
    main()
