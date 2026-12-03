"""
Parametric 3D Enclosure Generator for Muse ESP32-S3 (Design A — Desktop Wedge)
Exports two watertight, print-ready binary STL files:
  1. muse_wedge_body.stl  (Thân hộp — flat base on Z=0)
  2. muse_wedge_lid.stl   (Nắp hộp — flat front-face down on Z=0, support-free)
And renders a 4-view shaded 3D inspection image.

All dimensions are in millimeters (mm). Adjust constants below to tune fit.
"""

import math
import os
import struct
import numpy as np
import manifold3d as m3d
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
from mpl_toolkits.mplot3d.art3d import Poly3DCollection

# ==============================================================================
# 1. PARAMETRIC DIMENSIONS (mm) — EDIT HERE TO CUSTOMIZE
# ==============================================================================
OUTER_W = 102.0         # Total enclosure width (X: -51 .. +51)
OUTER_D = 84.0          # Total enclosure depth (Y: 0 .. 84)
H_FRONT = 22.0          # Front edge height
H_REAR = 72.0           # Rear edge height
TOP_FLAT_D = 18.0       # Flat top rear ridge depth (Y = 66 .. 84)
SLOPE_RUN = OUTER_D - TOP_FLAT_D  # 66.0 mm horizontal run of sloped face
SLOPE_RISE = H_REAR - H_FRONT     # 50.0 mm vertical rise of sloped face
THETA_RAD = math.atan2(SLOPE_RISE, SLOPE_RUN)  # ~37.15 deg
THETA_DEG = math.degrees(THETA_RAD)
L_SLOPE = math.hypot(SLOPE_RUN, SLOPE_RISE)    # ~82.80 mm sloped face length

WALL = 2.6              # Shell wall thickness
FLOOR_T = 2.6           # Bottom floor thickness
LID_T = 2.6             # Front lid plate thickness
CORNER_R = 4.0          # Vertical outer corner fillet radius
CLEARANCE = 0.25        # 3D print fit clearance between lid & pocket/walls

# Perfboard 7x9 cm (90 x 70 mm, corner holes 84 x 64 mm)
BOARD_CENTER_Y = 41.0
BOARD_HOLE_DX = 42.0    # +/- 42 mm (84 mm span)
BOARD_HOLE_DY = 32.0    # +/- 32 mm (64 mm span -> Y = 9.0 and 73.0)
BOARD_BOSS_H = 5.0      # Boss height above inner floor (solder joint clearance)
BOARD_BOSS_OD = 6.6
BOARD_BOSS_ID = 2.2     # Pilot hole for M2.5 self-tapping/machine screw

# Left-wall Dual USB-C slot (at X = -51)
USBC_CENTER_Y = 38.0
USBC_CENTER_Z = 18.0
USBC_SLOT_W = 30.0
USBC_SLOT_H = 13.0

# Rear-wall 70x30 mm boxed oval speaker mount & grille (at Y = 84)
SPK_CENTER_Z = 51.0
SPK_MOUNT_DX = 31.5     # +/- 31.5 mm (63 mm horizontal hole spacing)
SPK_MOUNT_DZ = 12.0     # +/- 12.0 mm (24 mm vertical hole spacing)
SPK_BOSS_DEPTH = 3.5    # Inward protrusion from inner rear wall
SPK_BOSS_OD = 6.5
SPK_BOSS_ID = 2.6       # Pilot hole for M3 screw
GRILLE_SLOTS = 6
GRILLE_SLOT_W = 48.0
GRILLE_SLOT_H = 2.4
GRILLE_PITCH_Z = 4.2

# 4 Lid Corner Screws (in slope local coords u, v)
LID_SCREW_INSET_U = 5.5
LID_SCREW_INSET_V = 5.5
LID_SCREW_THROUGH_D = 2.8   # M2.5 clearance hole on lid
LID_SCREW_CSK_D = 5.4       # M2.5 countersink outer diameter
LID_SCREW_CSK_DEPTH = 1.5
LID_BOSS_OD = 7.2
LID_BOSS_ID = 2.2           # M2.5 pilot hole in body corner bosses

# ST7789 2.0" IPS LCD (Left side on front faceplate)
LCD_CENTER_U = -18.5
LCD_CENTER_V = L_SLOPE / 2.0
LCD_WIN_W = 32.0
LCD_WIN_H = 42.5
LCD_WIN_R = 1.2
LCD_PCB_HOLE_DX = 15.4      # 30.8 mm hole spacing
LCD_PCB_HOLE_DV = 26.2      # 52.4 mm hole spacing
LCD_BOSS_H = 4.0            # Height above inner lid surface
LCD_BOSS_OD = 5.0
LCD_BOSS_ID = 1.8           # Pilot hole for M2 screw

# External Push-to-Talk Button (Right-lower on front faceplate)
PTT_CENTER_U = 24.0
PTT_CENTER_V = 28.0
PTT_HOLE_D = 12.4           # Fits standard 12 mm panel-mount round push button

# INMP441 Mic Pinhole + Acoustic Foam Seal Cup (Right-upper on front faceplate)
MIC_CENTER_U = 24.0
MIC_CENTER_V = 58.0
MIC_PINHOLE_D = 2.8
MIC_CUP_ID = 14.6           # Fits 14 mm round INMP441 PCB + thin foam ring
MIC_CUP_OD = 18.2
MIC_CUP_H = 5.0             # Depth above inner lid surface
MIC_WIRE_NOTCH_W = 5.0      # Bottom wire-exit notch width

# Output Paths
OUT_DIR = r"d:\MUSEAIESP\enclosure"
BODY_STL_PATH = os.path.join(OUT_DIR, "muse_wedge_body.stl")
LID_STL_PATH = os.path.join(OUT_DIR, "muse_wedge_lid.stl")
PREVIEW_PNG_PATH = r"C:\Users\Longvip\.gemini\antigravity\brain\139e498d-64f7-4928-bb59-b79afd2ca65f\enclosure_3d_preview.png"

CIRC_SEG = 48


# ==============================================================================
# 2. GEOMETRY HELPERS (manifold3d)
# ==============================================================================
def rounded_rect_cs(w: float, h: float, r: float, segs: int = 24) -> m3d.CrossSection:
    """2D rounded rectangle centered at (0, 0)."""
    r = max(0.05, min(r, w / 2.0 - 0.01, h / 2.0 - 0.01))
    cs = m3d.CrossSection.square([w - 2 * r, h - 2 * r], center=True)
    return cs.offset(r, m3d.JoinType.Round, circular_segments=segs)


def pill_cs(w: float, h: float, segs: int = 24) -> m3d.CrossSection:
    """2D horizontal pill/slot centered at (0, 0)."""
    r = min(w, h) / 2.0 - 0.005
    return rounded_rect_cs(w, h, r, segs=segs)


def frustum_cone(r_bot: float, r_top: float, h: float, segs: int = CIRC_SEG) -> m3d.Manifold:
    """Cylinder/frustum along +Z from z=0 to z=h."""
    return m3d.Manifold.cylinder(h, r_bot, r_top, circular_segments=segs)


def boss_tube(od: float, id_: float, h: float, segs: int = 36) -> m3d.Manifold:
    """Hollow cylindrical screw boss along +Z from z=0 to z=h."""
    outer = frustum_cone(od / 2.0, od / 2.0, h, segs=segs)
    if id_ <= 0:
        return outer
    inner = frustum_cone(id_ / 2.0, id_ / 2.0, h + 0.4, segs=segs).translate([0, 0, -0.2])
    return outer - inner


def slope_to_body_transform(m: m3d.Manifold) -> m3d.Manifold:
    """
    Rigid transform (det = +1) mapping Lid print-bed coordinates (x_stl, y_stl, z_stl)
    into Body coordinates (X, Y, Z):
      X = x_stl
      Y = (L_SLOPE - y_stl) * cos(THETA) + z_stl * sin(THETA)
      Z = H_FRONT + (L_SLOPE - y_stl) * sin(THETA) - z_stl * cos(THETA)
    """
    return m.rotate([180.0 + THETA_DEG, 0.0, 0.0]).translate([
        0.0,
        L_SLOPE * math.cos(THETA_RAD),
        H_FRONT + L_SLOPE * math.sin(THETA_RAD),
    ])


def slope_point_to_body(u: float, v: float, w_in: float):
    """Analytical mapping from (u, v, w_in) to Body (X, Y, Z) for verification."""
    x = u
    y = v * math.cos(THETA_RAD) + w_in * math.sin(THETA_RAD)
    z = H_FRONT + v * math.sin(THETA_RAD) - w_in * math.cos(THETA_RAD)
    return (x, y, z)


# ==============================================================================
# 3. BUILD PART 1 — THÂN HỘP (WEDGE BODY SHELL)
# ==============================================================================
def build_body() -> m3d.Manifold:
    # Inward unit normal to sloped front face
    nx_in, ny_in, nz_in = 0.0, math.sin(THETA_RAD), -math.cos(THETA_RAD)

    # 3.1 Outer Wedge Envelope (X: -51..+51, Y: 0..84, Z: 0..72)
    outer_prism = m3d.Manifold.extrude(
        rounded_rect_cs(OUTER_W, OUTER_D, CORNER_R, segs=32),
        H_REAR + 10.0
    ).translate([0.0, OUTER_D / 2.0, 0.0])

    # Trim top flat roof: keep z <= H_REAR -> dot((0,0,-1), p) >= -H_REAR
    outer_wedge = outer_prism.trim_by_plane([0.0, 0.0, -1.0], -H_REAR)
    # Trim sloped face: keep dot(N_in, p - (0, 0, H_FRONT)) >= 0
    d_slope_outer = nz_in * H_FRONT
    outer_wedge = outer_wedge.trim_by_plane([nx_in, ny_in, nz_in], d_slope_outer)

    # 3.2 Inner Cavity
    inner_w = OUTER_W - 2.0 * WALL
    inner_d = OUTER_D - 2.0 * WALL
    inner_r = max(0.8, CORNER_R - WALL)
    inner_prism = m3d.Manifold.extrude(
        rounded_rect_cs(inner_w, inner_d, inner_r, segs=24),
        H_REAR + 10.0
    ).translate([0.0, OUTER_D / 2.0, FLOOR_T])

    # Trim inner ceiling: keep z <= H_REAR - WALL
    inner_cavity = inner_prism.trim_by_plane([0.0, 0.0, -1.0], -(H_REAR - WALL))
    # Inner sloped opening runs cleanly through the sloped wall
    shell = outer_wedge - inner_cavity

    # 3.3 Cut Lid Pocket on sloped face so the flat-printed lid drops in flush
    # Pocket spans full width (flush on X=+-51) and v in [0, L_SLOPE], w_in in [-2, LID_T]
    pocket_box = m3d.Manifold.cube([OUTER_W + 2.0, L_SLOPE, LID_T + 2.0], center=False)
    # Place in lid-bed coords: x in [-(OUTER_W/2+1)..], y_stl in [0..L_SLOPE], z_stl in [-2..LID_T]
    pocket_box = pocket_box.translate([-(OUTER_W / 2.0 + 1.0), 0.0, -2.0])
    pocket_in_body = slope_to_body_transform(pocket_box)
    shell = shell - pocket_in_body

    # 3.4 Add 4 Perfboard Floor Bosses (90x70 mm perfboard, holes at +/-42, 41 +/- 32)
    for bx in (-BOARD_HOLE_DX, BOARD_HOLE_DX):
        for by in (BOARD_CENTER_Y - BOARD_HOLE_DY, BOARD_CENTER_Y + BOARD_HOLE_DY):
            boss = boss_tube(BOARD_BOSS_OD, BOARD_BOSS_ID, BOARD_BOSS_H + 0.5).translate([bx, by, FLOOR_T - 0.5])
            shell = shell + boss

    # 3.5 Add 4 Lid Corner Mounting Bosses inside the sloped opening corners
    # Each boss extends inward along N_in from w_in = LID_T to w_in = LID_T + 8.5 mm,
    # with gusseted solid support anchored into the side walls.
    corner_u = OUTER_W / 2.0 - LID_SCREW_INSET_U
    corner_vs = (LID_SCREW_INSET_V, L_SLOPE - LID_SCREW_INSET_V)
    for cu in (-corner_u, corner_u):
        for cv in corner_vs:
            # Build boss in lid-bed coords starting at z_stl = LID_T and going inward to LID_T + 9.0
            y_stl = L_SLOPE - cv
            boss_solid = frustum_cone(LID_BOSS_OD / 2.0, LID_BOSS_OD / 2.0 + 0.8, 9.5, segs=32)
            # Bridge wing connecting boss outward to side wall so it is strongly anchored
            wing_sign = 1.0 if cu > 0 else -1.0
            wing = m3d.Manifold.cube([4.5, LID_BOSS_OD, 9.5], center=True).translate([
                wing_sign * 2.25, 0.0, 4.75
            ])
            boss_unit = (boss_solid + wing).translate([cu, y_stl, LID_T])
            boss_in_body = slope_to_body_transform(boss_unit)
            # Keep inside outer wedge envelope
            boss_in_body = boss_in_body.trim_by_plane([0.0, 0.0, -1.0], -H_REAR)
            boss_in_body = boss_in_body.trim_by_plane([0.0, 0.0, 1.0], FLOOR_T - 0.2)
            boss_in_body = boss_in_body.trim_by_plane([0.0, -1.0, 0.0], -(OUTER_D - WALL + 0.2))
            boss_in_body = boss_in_body.trim_by_plane([0.0, 1.0, 0.0], WALL - 0.2)
            boss_in_body = boss_in_body.trim_by_plane([1.0, 0.0, 0.0], -(OUTER_W / 2.0 - 0.5))
            boss_in_body = boss_in_body.trim_by_plane([-1.0, 0.0, 0.0], -(OUTER_W / 2.0 - 0.5))
            shell = shell + boss_in_body

    # Drill 4 clean pilot holes for the lid corner bosses
    for cu in (-corner_u, corner_u):
        for cv in corner_vs:
            y_stl = L_SLOPE - cv
            hole = frustum_cone(LID_BOSS_ID / 2.0, LID_BOSS_ID / 2.0, 8.2, segs=28).translate([cu, y_stl, LID_T - 0.2])
            shell = shell - slope_to_body_transform(hole)

    # 3.6 Add 4 Internal Rear-Wall Speaker Bosses (70x30 mm boxed speaker, 63x24 mm holes)
    for sx in (-SPK_MOUNT_DX, SPK_MOUNT_DX):
        for sz in (SPK_CENTER_Z - SPK_MOUNT_DZ, SPK_CENTER_Z + SPK_MOUNT_DZ):
            # Extrude along +Y then place on inner rear wall (Y = OUTER_D - WALL) pointing -Y
            spk_boss = boss_tube(SPK_BOSS_OD, SPK_BOSS_ID, SPK_BOSS_DEPTH + 0.5)
            spk_boss = spk_boss.rotate([90.0, 0.0, 0.0]).translate([sx, OUTER_D - WALL + 0.5, sz])
            shell = shell + spk_boss

    # 3.7 Cut Dual USB-C Pill Slot on Left Wall (X = -OUTER_W/2)
    usbc_cut = m3d.Manifold.extrude(
        pill_cs(USBC_SLOT_W, USBC_SLOT_H, segs=24),
        WALL + 6.0
    )
    # Extrude was along +Z (0..WALL+6); rotate so length is along X, slot width along Y, height along Z
    usbc_cut = usbc_cut.rotate([0.0, 90.0, 0.0]).rotate([90.0, 0.0, 0.0])
    # Wait: verify axes of rotate([0,90,0]) then rotate([90,0,0]):
    # Start: width=30 along X, height=13 along Y, depth=WALL+6 along Z.
    # Rotate Y +90: X->-Z, Y->Y, Z->X  => width=30 along Z, height=13 along Y, depth along X.
    # Instead: first rotate X +90 (Y->Z, Z->-Y), then rotate Z +90 (X->Y, Y->-X)!
    usbc_cut = m3d.Manifold.extrude(
        pill_cs(USBC_SLOT_W, USBC_SLOT_H, segs=24),
        WALL + 6.0
    ).translate([0.0, 0.0, -(WALL + 6.0) / 2.0])
    usbc_cut = usbc_cut.rotate([90.0, 0.0, 0.0]).rotate([0.0, 0.0, 90.0])
    # Now: X = depth (wall cut), Y = 30 mm slot width, Z = 13 mm slot height!
    usbc_cut = usbc_cut.translate([-OUTER_W / 2.0 + WALL / 2.0, USBC_CENTER_Y, USBC_CENTER_Z])
    shell = shell - usbc_cut

    # 3.8 Cut 6 Horizontal Speaker Grille Slots on Rear Wall (Y = OUTER_D)
    start_z = SPK_CENTER_Z - ((GRILLE_SLOTS - 1) / 2.0) * GRILLE_PITCH_Z
    for i in range(GRILLE_SLOTS):
        gz = start_z + i * GRILLE_PITCH_Z
        slot = m3d.Manifold.extrude(
            pill_cs(GRILLE_SLOT_W, GRILLE_SLOT_H, segs=16),
            WALL + 6.0
        ).translate([0.0, 0.0, -(WALL + 6.0) / 2.0])
        slot = slot.rotate([90.0, 0.0, 0.0]).translate([0.0, OUTER_D - WALL / 2.0, gz])
        shell = shell - slot

    return shell


# ==============================================================================
# 4. BUILD PART 2 — NẮP HỘP (SLOPED FRONT FACEPLATE, PRINT-FLAT ON Z=0)
# ==============================================================================
def build_lid() -> m3d.Manifold:
    """
    Built directly in print-bed coordinates (x_stl, y_stl, z_stl):
      - z_stl = 0 is the outer matte front face (lies flat on build plate!)
      - +z_stl goes INWARD into the enclosure
      - x_stl = u (-51 Left .. +51 Right)
      - y_stl = L_SLOPE - v (0 = top edge of slope, L_SLOPE = bottom edge of slope)
    """
    lid_w = OUTER_W
    lid_h = L_SLOPE - 2.0 * CLEARANCE

    # 4.1 Base Faceplate (thickness = LID_T = 2.6 mm, centered at y_stl = L_SLOPE/2)
    plate = m3d.Manifold.extrude(
        rounded_rect_cs(lid_w, lid_h, CORNER_R, segs=32),
        LID_T
    ).translate([0.0, L_SLOPE / 2.0, 0.0])

    # 4.2 Internal Alignment Step Rim (slides inside body inner walls)
    rim_outer_w = OUTER_W - 2.0 * (WALL + CLEARANCE)
    rim_outer_h = L_SLOPE - 2.0 * (WALL + CLEARANCE + 0.35)
    rim_thick = 1.8
    rim_h = 2.2
    rim_r_out = max(0.8, CORNER_R - WALL - CLEARANCE)
    rim_r_in = max(0.4, rim_r_out - rim_thick)

    rim_cs = (
        rounded_rect_cs(rim_outer_w, rim_outer_h, rim_r_out, segs=24)
        - rounded_rect_cs(rim_outer_w - 2.0 * rim_thick, rim_outer_h - 2.0 * rim_thick, rim_r_in, segs=24)
    )
    rim = m3d.Manifold.extrude(rim_cs, rim_h + 0.2).translate([0.0, L_SLOPE / 2.0, LID_T - 0.2])

    # Notch rim around the 4 corner screw boss footprints so rim never collides with body corner bosses
    corner_u = OUTER_W / 2.0 - LID_SCREW_INSET_U
    corner_vs = (LID_SCREW_INSET_V, L_SLOPE - LID_SCREW_INSET_V)
    for cu in (-corner_u, corner_u):
        for cv in corner_vs:
            y_stl = L_SLOPE - cv
            notch = frustum_cone(LID_BOSS_OD / 2.0 + 1.2, LID_BOSS_OD / 2.0 + 1.2, rim_h + 1.0, segs=28)
            rim = rim - notch.translate([cu, y_stl, LID_T - 0.5])

    lid = plate + rim

    # 4.3 ST7789 2.0" LCD Cutout + Front Bezel Chamfer + 4 M2 PCB Bosses
    lcd_y = L_SLOPE - LCD_CENTER_V
    lcd_cut = m3d.Manifold.extrude(
        rounded_rect_cs(LCD_WIN_W, LCD_WIN_H, LCD_WIN_R, segs=16),
        LID_T + 2.0
    ).translate([LCD_CENTER_U, lcd_y, -1.0])

    # 1.0 mm 45-deg front chamfer around screen window (at z_stl = 0..1.0)
    win_cs_front = rounded_rect_cs(LCD_WIN_W + 2.0, LCD_WIN_H + 2.0, LCD_WIN_R + 0.8, segs=16)
    win_cs_inner = rounded_rect_cs(LCD_WIN_W, LCD_WIN_H, LCD_WIN_R, segs=16)
    # Build frustum loft via hull of thin slices
    c_bot = m3d.Manifold.extrude(win_cs_front, 0.05).translate([LCD_CENTER_U, lcd_y, -0.05])
    c_top = m3d.Manifold.extrude(win_cs_inner, 0.05).translate([LCD_CENTER_U, lcd_y, 1.0])
    chamfer = m3d.Manifold.hull(c_bot + c_top)
    lid = lid - lcd_cut - chamfer

    for dx in (-LCD_PCB_HOLE_DX, LCD_PCB_HOLE_DX):
        for dv in (-LCD_PCB_HOLE_DV, LCD_PCB_HOLE_DV):
            by = L_SLOPE - (LCD_CENTER_V + dv)
            b = boss_tube(LCD_BOSS_OD, LCD_BOSS_ID, LCD_BOSS_H + 0.3, segs=28)
            lid = lid + b.translate([LCD_CENTER_U + dx, by, LID_T - 0.3])

    # 4.4 External PTT Button Hole (Ø12.4 mm, Right-lower)
    ptt_y = L_SLOPE - PTT_CENTER_V
    ptt_hole = frustum_cone(PTT_HOLE_D / 2.0, PTT_HOLE_D / 2.0, LID_T + 2.0, segs=40)
    lid = lid - ptt_hole.translate([PTT_CENTER_U, ptt_y, -1.0])

    # 4.5 INMP441 Mic Pinhole + Acoustic Foam Seal Cup (Right-upper)
    mic_y = L_SLOPE - MIC_CENTER_V
    mic_pinhole = frustum_cone(MIC_PINHOLE_D / 2.0, MIC_PINHOLE_D / 2.0, LID_T + 2.0, segs=32)
    mic_csk = frustum_cone((MIC_PINHOLE_D + 1.2) / 2.0, MIC_PINHOLE_D / 2.0, 0.7, segs=32)
    lid = lid - mic_pinhole.translate([MIC_CENTER_U, mic_y, -1.0]) - mic_csk.translate([MIC_CENTER_U, mic_y, -0.05])

    mic_cup = boss_tube(MIC_CUP_OD, MIC_CUP_ID, MIC_CUP_H + 0.3, segs=48).translate([MIC_CENTER_U, mic_y, LID_T - 0.3])
    # Wire-exit notch pointing toward -v (which is +y_stl in bed coords!)
    wire_notch = m3d.Manifold.cube([MIC_WIRE_NOTCH_W, MIC_CUP_OD / 2.0 + 2.0, MIC_CUP_H + 1.0], center=True)
    wire_notch = wire_notch.translate([MIC_CENTER_U, mic_y + MIC_CUP_OD / 4.0 + 1.0, LID_T + MIC_CUP_H / 2.0])
    mic_cup = mic_cup - wire_notch
    lid = lid + mic_cup

    # 4.6 4 Corner M2.5 Countersunk Screw Holes
    for cu in (-corner_u, corner_u):
        for cv in corner_vs:
            y_stl = L_SLOPE - cv
            thru = frustum_cone(LID_SCREW_THROUGH_D / 2.0, LID_SCREW_THROUGH_D / 2.0, LID_T + 2.0, segs=28)
            csk = frustum_cone(LID_SCREW_CSK_D / 2.0, LID_SCREW_THROUGH_D / 2.0, LID_SCREW_CSK_DEPTH + 0.1, segs=28)
            lid = lid - thru.translate([cu, y_stl, -1.0]) - csk.translate([cu, y_stl, -0.05])

    return lid


# ==============================================================================
# 5. BINARY STL WRITER & GEOMETRIC VERIFICATION
# ==============================================================================
def write_binary_stl(manifold_obj: m3d.Manifold, path: str, header_text: str):
    """Export a manifold3d Manifold to a standard binary STL file."""
    mesh = manifold_obj.to_mesh()
    verts = np.asarray(mesh.vert_properties, dtype=np.float32)[:, :3]
    tris = np.asarray(mesh.tri_verts, dtype=np.int32)

    p0 = verts[tris[:, 0]]
    p1 = verts[tris[:, 1]]
    p2 = verts[tris[:, 2]]
    normals = np.cross(p1 - p0, p2 - p0)
    norms = np.linalg.norm(normals, axis=1, keepdims=True)
    norms[norms == 0] = 1.0
    normals = (normals / norms).astype(np.float32)

    os.makedirs(os.path.dirname(path), exist_ok=True)
    header = header_text.encode("ascii", errors="ignore")[:80].ljust(80, b" ")
    n_tris = len(tris)

    dtype_rec = np.dtype([
        ("normal", "<f4", (3,)),
        ("v0", "<f4", (3,)),
        ("v1", "<f4", (3,)),
        ("v2", "<f4", (3,)),
        ("attr", "<u2"),
    ])
    records = np.empty(n_tris, dtype=dtype_rec)
    records["normal"] = normals
    records["v0"] = p0
    records["v1"] = p1
    records["v2"] = p2
    records["attr"] = 0

    with open(path, "wb") as f:
        f.write(header)
        f.write(struct.pack("<I", n_tris))
        records.tofile(f)

    return verts, tris


def verify_and_report(name: str, m: m3d.Manifold, path: str):
    status = m.status()
    bbox = m.bounding_box()
    vol = m.volume()
    ntri = m.num_tri()
    size_kb = os.path.getsize(path) / 1024.0
    print(f"[{name}]")
    print(f"  File       : {path} ({size_kb:.1f} KB)")
    print(f"  Status     : {status} | Triangles: {ntri} | Volume: {vol:.1f} mm^3 ({vol/1000:.2f} cm^3)")
    print(f"  BBox (mm)  : X=[{bbox[0]:.2f}, {bbox[3]:.2f}], Y=[{bbox[1]:.2f}, {bbox[4]:.2f}], Z=[{bbox[2]:.2f}, {bbox[5]:.2f}]")
    assert str(status) == "Error.NoError" or "NoError" in str(status), f"Manifold error in {name}: {status}"
    assert vol > 1000.0, f"Unexpectedly small volume in {name}: {vol}"


# ==============================================================================
# 6. 4-VIEW SHADED 3D PREVIEW RENDERER
# ==============================================================================
def render_preview(body_verts, body_tris, lid_verts, lid_tris, out_png: str):
    fig = plt.figure(figsize=(14, 11), dpi=180, facecolor="#F4F6F9")
    fig.text(0.03, 0.96, "MUSE ESP32-S3 (DESIGN A — DESKTOP WEDGE) — FILE IN 3D (.STL)",
             fontsize=16, fontweight="bold", color="#0F172A")
    fig.text(0.03, 0.935,
             "Kiểm tra hình học 2 file tách rời: muse_wedge_body.stl (Thân hộp) & muse_wedge_lid.stl (Nắp hộp nằm úp phẳng Z=0)",
             fontsize=10.5, color="#475569")

    views = [
        (1, body_verts, body_tris, "1. Thân hộp — Góc trước-trái (Khe USB-C & 4 trụ mạch 7×9 cm)", 28, -130, "#CBD5E1"),
        (2, body_verts, body_tris, "2. Thân hộp — Góc sau-phải (6 khe lưới loa & 4 trụ bắt loa 70×30)", 26, 48, "#CBD5E1"),
        (3, lid_verts, lid_tris, "3. Nắp hộp — Mặt ngoài (Cửa sổ màn hình trái, PTT & Mic phải)", -68, -90, "#F8FAFC"),
        (4, lid_verts, lid_tris, "4. Nắp hộp — Mặt trong (Gờ định vị, 4 trụ ST7789, cốc đệm Mic)", 60, -90, "#E2E8F0"),
    ]

    light_dir = np.array([0.45, -0.55, 0.70])
    light_dir /= np.linalg.norm(light_dir)

    for idx, verts, tris, title, elev, azim, base_hex in views:
        ax = fig.add_subplot(2, 2, idx, projection="3d", facecolor="#FFFFFF")
        p0 = verts[tris[:, 0]]
        p1 = verts[tris[:, 1]]
        p2 = verts[tris[:, 2]]
        tri_verts = np.stack([p0, p1, p2], axis=1)

        normals = np.cross(p1 - p0, p2 - p0)
        norms = np.linalg.norm(normals, axis=1, keepdims=True)
        norms[norms == 0] = 1.0
        normals /= norms

        # Compute shading intensity relative to view-side light
        if elev < 0:
            ld = np.array([0.35, -0.45, -0.82])
        else:
            ld = light_dir
        ld /= np.linalg.norm(ld)
        intensity = 0.42 + 0.52 * np.clip(normals @ ld, 0.0, 1.0)

        base_rgb = np.array(matplotlib.colors.to_rgb(base_hex))
        face_colors = np.clip(base_rgb[None, :] * intensity[:, None], 0.0, 1.0)
        rgba = np.column_stack([face_colors, np.ones(len(tris))])

        coll = Poly3DCollection(tri_verts, facecolors=rgba, edgecolors="none", antialiased=False)
        ax.add_collection3d(coll)

        mins = verts.min(axis=0)
        maxs = verts.max(axis=0)
        span = (maxs - mins).max() * 0.56
        centers = (mins + maxs) / 2.0
        ax.set_xlim(centers[0] - span, centers[0] + span)
        ax.set_ylim(centers[1] - span, centers[1] + span)
        ax.set_zlim(centers[2] - span, centers[2] + span)
        ax.set_box_aspect([1, 1, 1])
        ax.view_init(elev=elev, azim=azim)
        ax.set_title(title, fontsize=10.2, fontweight="bold", color="#1E293B", pad=6)
        ax.set_xlabel("X (mm)", fontsize=8, labelpad=2)
        ax.set_ylabel("Y (mm)", fontsize=8, labelpad=2)
        ax.set_zlabel("Z (mm)", fontsize=8, labelpad=2)
        ax.tick_params(labelsize=7)

    plt.tight_layout(rect=[0.01, 0.01, 0.99, 0.92])
    plt.savefig(out_png, dpi=180)
    plt.close(fig)
    print(f"[Preview] Saved 4-view render: {out_png}")


def main():
    print(f"Slope theta = {THETA_DEG:.2f} deg, Slope length = {L_SLOPE:.2f} mm")
    body = build_body()
    lid = build_lid()

    bv, bt = write_binary_stl(body, BODY_STL_PATH, "Muse ESP32-S3 Design A Wedge Body (mm)")
    lv, lt = write_binary_stl(lid, LID_STL_PATH, "Muse ESP32-S3 Design A Wedge Lid Flat Z=0 (mm)")

    verify_and_report("BODY (Thân hộp)", body, BODY_STL_PATH)
    verify_and_report("LID (Nắp hộp)", lid, LID_STL_PATH)

    # Mathematical alignment check: assembled lid vs body
    lid_assembled = slope_to_body_transform(lid)
    abbox = lid_assembled.bounding_box()
    print(f"[Assembly Check] Assembled Lid BBox: X=[{abbox[0]:.2f}, {abbox[3]:.2f}], Y=[{abbox[1]:.2f}, {abbox[4]:.2f}], Z=[{abbox[2]:.2f}, {abbox[5]:.2f}]")
    print(f"  LCD center in Body : {slope_point_to_body(LCD_CENTER_U, LCD_CENTER_V, 0.0)} (Left X < 0)")
    print(f"  PTT center in Body : {slope_point_to_body(PTT_CENTER_U, PTT_CENTER_V, 0.0)} (Right X > 0)")
    print(f"  Mic center in Body : {slope_point_to_body(MIC_CENTER_U, MIC_CENTER_V, 0.0)} (Right-Top X > 0)")

    # Refine temporary preview copies so Matplotlib painter's algorithm has zero long-triangle sorting glitches
    bm = body.refine_to_length(3.5).to_mesh()
    lm = lid.refine_to_length(3.0).to_mesh()
    bv = np.asarray(bm.vert_properties, dtype=np.float32)[:, :3]
    bt = np.asarray(bm.tri_verts, dtype=np.int32)
    lv = np.asarray(lm.vert_properties, dtype=np.float32)[:, :3]
    lt = np.asarray(lm.tri_verts, dtype=np.int32)
    render_preview(bv, bt, lv, lt, PREVIEW_PNG_PATH)


if __name__ == "__main__":
    main()
