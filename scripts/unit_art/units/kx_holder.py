# SPDX-License-Identifier: GPL-3.0-or-later
"""Anycubic Kobra X spool holder: two white posts on the machine's top beam, each carrying a spool on either side
of it and a thin arm that rises above them to the tube guide.

Proportions are read off Anycubic's three-quarter product photo of the machine with four spools loaded. Three spools
is the printer with its fourth inlet fed by an ACE: the second post then carries one.
"""
from pathlib import Path

from .. import feeder, kit, spool
from ..kit import UnitDef

SPOOL_R = 0.25
PITCH = 0.238
CAP = (1.0 - 3 * PITCH) / 2
LANE_COUNTS = (3, 4)
BEAM_H, BEAM_D = 0.07, 0.16
SPOOL_Y = BEAM_D / 2 + 0.06
SPOOL_Z = BEAM_H + SPOOL_R + 0.09
POST_HALF, POST_D = 0.024, 0.05
GUIDE_Z = SPOOL_Z + SPOOL_R + 0.09
WHITE, SHADOW, METAL = "#e6e7e5", "#9b9d9c", "#c6c9cc"
_REPO = Path(__file__).resolve().parents[3]


def _box(sc, x0, x1, y0, y1, z0, z1, color):
    foot = [(x0, y0), (x0, y1), (x1, y1), (x1, y0)][::-1]
    sc.prism(foot, z0, z1, color, amb=0.82, dif=0.35, spec=0.1, power=16)
    sc.poly([(x, y, z1) for x, y in foot], kit.shift(color, 14))


def _centers(lanes):
    return [CAP + i * PITCH for i in range(lanes)]


def _posts():
    """One post between each pair of spools; the second stands there with one spool too."""
    return [CAP + PITCH / 2, CAP + 2.5 * PITCH]


def draw_art(sc, colors, tier):
    detail = tier == "full"
    c = spool.spool_constants(_REPO)
    width = 1.0
    sc.poly([(0.0, 0.0, 0), (width + 0.03, 0.0, 0), (width + 0.03, BEAM_D + 0.05, 0), (0, BEAM_D + 0.05, 0)], "#000", 0.45, blur=True)
    _box(sc, 0.04, width - 0.04, 0.0, BEAM_D, 0.0, BEAM_H, METAL)
    # Posts, arms and guides stand behind the spools, which overlap them.
    for x in _posts():
        y0, y1 = SPOOL_Y + 0.04, SPOOL_Y + 0.04 + POST_D
        _box(sc, x - POST_HALF, x + POST_HALF, y0, y1, BEAM_H, SPOOL_Z, WHITE)
        _box(sc, x - POST_HALF / 2, x + POST_HALF / 2, y0, y1, SPOOL_Z, GUIDE_Z, WHITE)
        _box(sc, x - 0.075, x + 0.075, y0, y1, GUIDE_Z, GUIDE_Z + 0.022, WHITE)
        if detail:
            for side in (-0.066, 0.066):
                _box(sc, x + side - 0.01, x + side + 0.01, y0 - 0.01, y0 + 0.01, GUIDE_Z - 0.02, GUIDE_Z, SHADOW)
    for lane, (xc, col) in enumerate(zip(_centers(len(colors)), colors)):
        spool.draw_spool(sc, (xc, SPOOL_Y, SPOOL_Z), SPOOL_R, col, c, lane, detail=detail)


_WHITE_RGB, _SHADOW_RGB = int(WHITE[1:], 16), int(SHADOW[1:], 16)
UNIT = UnitDef("kx_holder", 4, draw_art, feeder.tray_strip(_WHITE_RGB, _SHADOW_RGB), lane_variants=LANE_COUNTS)
# The four inlets merge inside the toolhead the spools feed.
UNIT.tray.combiner = "internal"
