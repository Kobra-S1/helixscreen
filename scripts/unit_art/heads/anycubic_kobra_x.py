# SPDX-License-Identifier: GPL-3.0-or-later
"""Anycubic Kobra X (ACE Gen2 toolhead): a tall white cover with a black glossy panel in its upper half and the
ANYCUBIC wordmark at its foot, the four-inlet fitting block on top and the cutter lever out of the right side.

Every dimension is a pixel measured off a square-on front photo of the head, enlarged four times, about column 452.
"""
import math

from ..head import Drawing, HeadDef, rounded, wordmark

PHOTO_CENTER, PHOTO_TOP, PHOTO_BOTTOM = 452, 260, 1540
BOTTOM, TOP = 0.05, 1.0
SCALE = (TOP - BOTTOM) / (PHOTO_BOTTOM - PHOTO_TOP)


def _x(px):
    return (px - PHOTO_CENTER) * SCALE


def _z(row):
    return TOP - (row - PHOTO_TOP) * SCALE


def _rect(x0, x1, top, bottom):
    return [(_x(x0), _z(bottom)), (_x(x1), _z(bottom)), (_x(x1), _z(top)), (_x(x0), _z(top))]


COVER, SCREEN, GLINT, BLOCK, COLLET_RING = "#e9eae8", "#15161a", "#3a3d45", "#4a4c50", "#dcdedb"
BLOCK_TOP_FACE, COLLET_EYE = "#17181a", "#9fc4dd"
LEVER, LETTERS, SCREEN_LETTERS, SLOT = "#26272b", "#8e918f", "#e8e9ea", "#141517"
DEPTH = 0.4
TIP = (0.0, 0.02, 0.0)
# The fitting block sits behind the cover's face.
BLOCK_FRONT, BLOCK_BACK = 0.07, 0.26
BLOCK_TOP = _z(116)
COLLET_Z = _z(82)
ENTRY = (0.0, (BLOCK_FRONT + BLOCK_BACK) / 2, COLLET_Z)


def draw_art(scene, tier):
    d = Drawing(scene, tier)
    cover = [(_x(128), _z(1540)), (_x(780), _z(1540)), (_x(792), _z(260)), (_x(112), _z(260))]
    # The nozzle hangs below the cover, so the cover is drawn over its shoulder.
    d.nozzle(TIP[0], TIP[1], BOTTOM + 0.03, r_top=0.04, r_tip=0.012, z_tip=TIP[2])
    d.solid(rounded(cover, 0.045), 0.0, DEPTH, COVER, bevel=0.02, amb=0.97, dif=0.18, spec=0.0)
    # The fitting block and the lever stand off the cover, so they are drawn over it.
    d.solid(_rect(330, 574, 116, 262), BLOCK_FRONT, BLOCK_BACK, BLOCK, amb=0.9, dif=0.3, spec=0.05)
    # Four fittings in two rows of two on the block's black top, the rear row first.
    d.scene.poly([(x, y, BLOCK_TOP + 0.001) for x, y in ((_x(340), BLOCK_FRONT + 0.008), (_x(564), BLOCK_FRONT + 0.008), (_x(564), BLOCK_BACK - 0.008), (_x(340), BLOCK_BACK - 0.008))], BLOCK_TOP_FACE)
    for y in (BLOCK_BACK - 0.05, BLOCK_FRONT + 0.05):
        for px in (392, 515):
            d.tube(_x(px), y, BLOCK_TOP, COLLET_Z, 40 * SCALE, COLLET_RING)
            d.scene.poly([(_x(px) + 20 * SCALE * math.cos(2 * math.pi * i / 14), y + 20 * SCALE * math.sin(2 * math.pi * i / 14), COLLET_Z + 0.001) for i in range(14)], COLLET_EYE)
    d.solid(_rect(800, 940, 1188, 1232), -0.02, 0.06, LEVER, amb=0.9, dif=0.3, spec=0.1)
    d.face(rounded(_rect(172, 732, 316, 968), 0.05), -0.001, SCREEN, amb=1.0, dif=0.0, spec=0.0)
    if not d.detail:
        return
    d.face([(_x(205), _z(350)), (_x(245), _z(350)), (_x(215), _z(930)), (_x(200), _z(930))], -0.002, GLINT, amb=1.0, dif=0.0, spec=0.0)
    d.face(_rect(420, 486, 160, 176), BLOCK_FRONT - 0.001, SLOT, amb=1.0, dif=0.0, spec=0.0)
    width, gap = 42 * SCALE, 11 * SCALE
    for text, px in (("ACE", 352), ("GEN2", 527)):
        wordmark(d, text, _x(px), _z(488), width, 50 * SCALE, gap, SCREEN_LETTERS, 0.008, -0.003)
    wordmark(d, "ANYCUBIC", _x(448), _z(1422), 36 * SCALE, 48 * SCALE, 13 * SCALE, LETTERS, 0.008, -0.003)


HEAD = HeadDef("anycubic_kobra_x", "ANYCUBIC_KOBRA_X", draw_art, TIP, entry=ENTRY)
