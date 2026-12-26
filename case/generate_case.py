"""Parametric 3D-printable enclosure for ESP32-S3-DevKitC-1 (N16R8) + Adafruit-style SCD30 I2C carrier.

Dimensions & engineering references:
- SCD30 I2C carrier PCB (Adafruit PID 4867 / done.land purple STEMMA QT carrier):
    51.0 x 25.4 mm, 4x M2.5 mounting holes at 45.72 x 20.32 mm pitch (1.8" x 0.8").
    Sensirion SCD30 module on top: 35.0 x 23.0 x 7.0 mm (zero contact with NDIR optical cell).
- ESP32-S3-DevKitC-1 / N16R8 (dual USB-C, 2x22 soldered pin headers):
    25.4..28.0 mm wide x 62.7..69.0 mm long. Supported via central inter-header rib and end ledges
    at 14.0 mm clearance above inner floor so soldered downward pins + female DuPont wires fit cleanly.
- Thermal isolation (Sensirion Design-In Guide):
    3.0 mm full-height internal thermal partition wall separating ESP32-S3 heat from SCD30 chamber,
    with 3-sided passive diffusion vents around SCD30 and dedicated exhaust vents over ESP32-S3.
- Printability:
    100% flat base bottom (Z=0) and flat lid top (flipped to Z=0 in lid STL) -> ZERO supports needed.
- Fasteners:
    4x M3 corner lid screws (3.4 mm clearance + 6.2 mm counterbore in lid; 2.9 mm pilot in base).
"""

import math
import os
import FreeCAD
import MeshPart
import Part
from FreeCAD import Vector

# ==============================================================================
# Parametric Dimensions (all in mm)
# ==============================================================================
OUTER_L = 92.0           # X length
OUTER_W = 76.0           # Y width
BASE_H = 26.8            # Base box height (Z = 0 .. 26.8)
LID_H = 3.2              # Lid top plate thickness (assembled Z = 26.8 .. 30.0)
WALL_T = 2.4             # Perimeter wall thickness
FLOOR_T = 2.4            # Bottom floor thickness
BAFFLE_T = 3.0           # Internal thermal barrier wall thickness
OUTER_FILLET_R = 3.0     # Vertical outer corner radius
LIP_H = 2.0              # Lid inner alignment lip height
LIP_T = 1.6              # Lid inner alignment lip wall thickness
FDM_CLEARANCE = 0.30     # Lid-to-base lip clearance

# Corner M3 lid fastener bosses
M3_BOSS_OD = 8.0
M3_PILOT_DIA = 2.9       # Self-tapping M3 into PLA/PETG
M3_PILOT_DEPTH = 12.0
M3_CLEAR_DIA = 3.4       # M3 through-hole in lid
M3_CBORE_DIA = 6.2       # M3 socket/pan head counterbore
M3_CBORE_DEPTH = 1.8     # Leaves 1.4 mm solid flange in 3.2 mm lid
M3_BOSS_CENTERS = [
    (6.6, 6.6),
    (OUTER_L - 6.6, 6.6),
    (6.6, OUTER_W - 6.6),
    (OUTER_L - 6.6, OUTER_W - 6.6),
]

# Chamber Y boundaries
FRONT_INNER_Y = WALL_T                    # 2.4
BAFFLE_Y0 = 31.4                          # Front SCD30 chamber: Y = 2.4 .. 31.4 (29.0 mm clear)
BAFFLE_Y1 = BAFFLE_Y0 + BAFFLE_T          # 34.4
REAR_INNER_Y = OUTER_W - WALL_T           # 73.6 (Rear ESP32 chamber: Y = 34.4 .. 73.6)

# SCD30 Adafruit-style carrier (51.0 x 25.4 mm, 4x M2.5 at 45.72 x 20.32 mm)
SCD_CENTER_X = 39.5
SCD_CENTER_Y = 0.5 * (FRONT_INNER_Y + BAFFLE_Y0)  # 16.9
SCD_HOLE_DX = 45.72 / 2.0                 # 22.86
SCD_HOLE_DY = 20.32 / 2.0                 # 10.16
SCD_STANDOFF_H = 5.0                      # Above inner floor -> top at Z = 7.4 mm
SCD_STANDOFF_OD = 5.6
SCD_PILOT_DIA = 2.2                       # M2.5 self-tapping pilot
SCD_PILOT_DEPTH = 4.5
SCD_HOLES = [
    (SCD_CENTER_X - SCD_HOLE_DX, SCD_CENTER_Y - SCD_HOLE_DY),
    (SCD_CENTER_X + SCD_HOLE_DX, SCD_CENTER_Y - SCD_HOLE_DY),
    (SCD_CENTER_X - SCD_HOLE_DX, SCD_CENTER_Y + SCD_HOLE_DY),
    (SCD_CENTER_X + SCD_HOLE_DX, SCD_CENTER_Y + SCD_HOLE_DY),
]

# ESP32-S3-DevKitC-1 / N16R8 bay (fits 25.4..28.0 mm W x 62.7..69.0 mm L with downward pins)
ESP_CENTER_Y = 49.7                       # Spans Y = 35.4 .. 64.0 (28.6 mm nominal bay)
ESP_PCB_SEAT_Z = FLOOR_T + 14.0           # 16.4 mm -> 14.0 mm below PCB for pins + DuPont plugs
ESP_BAY_X0 = WALL_T                       # 2.4 mm (USB-C flush to left wall)
ESP_BAY_X1 = WALL_T + 70.0                # 72.4 mm (accommodates up to 69 mm clone + clearance)
ESP_CENTER_RIB_W = 10.0                   # Centered between 2x22 header rows (>= 20.3 mm gap)

# Dual USB-C cutout on left wall (X = 0 .. WALL_T)
USBC_CUT_W = 22.0                         # Covers both USB-C ports + cable boots
USBC_CUT_H = 9.2
USBC_CUT_Z0 = ESP_PCB_SEAT_Z - 0.2        # 16.2 .. 25.4 mm

# Internal baffle wire pass-through notch (open top for easy drop-in assembly)
WIRE_NOTCH_X0 = 68.0
WIRE_NOTCH_X1 = 76.0
WIRE_NOTCH_Z0 = 12.0


def make_rounded_box(length, width, height, radius, origin=Vector(0, 0, 0)):
    """Create a vertical prism with rounded XY corners."""
    box = Part.makeBox(length, width, height, origin)
    vertical_edges = [
        e for e in box.Edges
        if abs(e.Vertexes[0].Point.x - e.Vertexes[1].Point.x) < 1e-4
        and abs(e.Vertexes[0].Point.y - e.Vertexes[1].Point.y) < 1e-4
    ]
    return box.makeFillet(radius, vertical_edges)


def make_hex_prism_z(cx, cy, radius, z0, height):
    """Regular pointy-top hexagonal prism extruded along +Z."""
    pts = [
        Vector(
            cx + radius * math.sin(math.radians(60.0 * k)),
            cy + radius * math.cos(math.radians(60.0 * k)),
            z0,
        )
        for k in range(6)
    ]
    pts.append(pts[0])
    wire = Part.makePolygon(pts)
    face = Part.Face(wire)
    return face.extrude(Vector(0, 0, height))


def make_honeycomb_cutters(cx, cy, cols_outer, rows, hex_r, pitch_x, z0, height):
    """Build a symmetric staggered honeycomb grid of vertical hexagonal cutters."""
    pitch_y = pitch_x * math.sqrt(3.0) / 2.0
    cutters = []
    mid_row = (rows - 1) / 2.0
    for r_idx in range(rows):
        y = cy + (r_idx - mid_row) * pitch_y
        # Center row (or alternating rows) gets +1 hex for a clean symmetric honeycomb silhouette
        is_wide_row = (r_idx % 2 == 1)
        n_cols = cols_outer + 1 if is_wide_row else cols_outer
        mid_col = (n_cols - 1) / 2.0
        for c_idx in range(n_cols):
            x = cx + (c_idx - mid_col) * pitch_x
            cutters.append(make_hex_prism_z(x, y, hex_r, z0, height))
    return cutters


def make_wall_slot_y(cx, z_center, slot_w, slot_h, y0, depth_y):
    """Vertical rounded vent slot cutting through a Y-normal wall (front/rear)."""
    r = slot_w / 2.0
    span_z = max(0.0, slot_h - slot_w)
    c1 = Part.makeCylinder(r, depth_y, Vector(cx, y0, z_center - span_z / 2.0), Vector(0, 1, 0))
    c2 = Part.makeCylinder(r, depth_y, Vector(cx, y0, z_center + span_z / 2.0), Vector(0, 1, 0))
    shape = c1.fuse(c2)
    if span_z > 1e-4:
        shape = shape.fuse(Part.makeBox(slot_w, depth_y, span_z, Vector(cx - r, y0, z_center - span_z / 2.0)))
    return shape


def build_base():
    """Build the lower enclosure body (100% flat Z=0 bottom for zero-support FDM printing)."""
    # 1. Outer shell hollowed out
    outer = make_rounded_box(OUTER_L, OUTER_W, BASE_H, OUTER_FILLET_R)
    inner_r = max(0.8, OUTER_FILLET_R - WALL_T)
    cavity = make_rounded_box(
        OUTER_L - 2 * WALL_T,
        OUTER_W - 2 * WALL_T,
        BASE_H - FLOOR_T + 1.0,
        inner_r,
        Vector(WALL_T, WALL_T, FLOOR_T),
    )
    base = outer.cut(cavity)

    # 2. Internal thermal isolation partition wall (Y = BAFFLE_Y0 .. BAFFLE_Y1)
    baffle = Part.makeBox(
        OUTER_L - 2 * WALL_T + 0.6,
        BAFFLE_T,
        BASE_H - FLOOR_T + 0.2,
        Vector(WALL_T - 0.3, BAFFLE_Y0, FLOOR_T - 0.2),
    )
    base = base.fuse(baffle)

    # 3. Four corner M3 lid-screw bosses, clipped strictly inside the outer rounded envelope
    boss_r = M3_BOSS_OD / 2.0
    for bx, by in M3_BOSS_CENTERS:
        boss = Part.makeCylinder(boss_r, BASE_H - FLOOR_T + 0.2, Vector(bx, by, FLOOR_T - 0.2))
        # Connect boss solidly to the two adjacent corner walls, strictly inside outer shell
        x0 = 0.0 if bx < OUTER_L / 2.0 else bx
        xw = bx if bx < OUTER_L / 2.0 else (OUTER_L - bx)
        y0 = 0.0 if by < OUTER_W / 2.0 else by
        yw = by if by < OUTER_W / 2.0 else (OUTER_W - by)
        web_x = Part.makeBox(xw, M3_BOSS_OD, BASE_H - FLOOR_T + 0.2, Vector(x0, by - boss_r, FLOOR_T - 0.2))
        web_y = Part.makeBox(M3_BOSS_OD, yw, BASE_H - FLOOR_T + 0.2, Vector(bx - boss_r, y0, FLOOR_T - 0.2))
        corner_block = Part.makeBox(xw, yw, BASE_H - FLOOR_T + 0.2, Vector(x0, y0, FLOOR_T - 0.2))
        boss_assy = boss.fuse(web_x).fuse(web_y).fuse(corner_block).common(outer)
        base = base.fuse(boss_assy)

    # 4. Four M2.5 standoff bosses for the Adafruit-style SCD30 carrier PCB
    for sx, sy in SCD_HOLES:
        standoff = Part.makeCylinder(SCD_STANDOFF_OD / 2.0, SCD_STANDOFF_H + 0.2, Vector(sx, sy, FLOOR_T - 0.2))
        base = base.fuse(standoff)

    # 5. ESP32-S3-DevKitC-1 N16R8 cradle (fits both 25.4 mm official and 28.0 mm clones with soldered pins)
    rib_h = ESP_PCB_SEAT_Z - FLOOR_T
    center_rib = Part.makeBox(
        64.5,
        ESP_CENTER_RIB_W,
        rib_h + 0.2,
        Vector(ESP_BAY_X0 - 0.3, ESP_CENTER_Y - ESP_CENTER_RIB_W / 2.0, FLOOR_T - 0.2),
    )
    usb_ledge = Part.makeBox(
        4.5,
        24.0,
        rib_h + 0.2,
        Vector(ESP_BAY_X0 - 0.3, ESP_CENTER_Y - 12.0, FLOOR_T - 0.2),
    )
    ant_shelf = Part.makeBox(
        4.2,
        24.0,
        rib_h + 0.2,
        Vector(ESP_BAY_X1 - 4.0, ESP_CENTER_Y - 12.0, FLOOR_T - 0.2),
    )
    ant_stop = Part.makeBox(
        2.4,
        28.6,
        rib_h + 4.7,
        Vector(ESP_BAY_X1, ESP_CENTER_Y - 14.3, FLOOR_T - 0.2),
    )
    base = base.fuse(center_rib).fuse(usb_ledge).fuse(ant_shelf).fuse(ant_stop)

    # Side alignment guide posts at Y = ESP_CENTER_Y +/- 14.3 (open pin channels along full length)
    for gx in (12.0, 58.0):
        base = base.fuse(Part.makeBox(6.0, 1.2, rib_h + 3.7, Vector(gx, BAFFLE_Y1 - 0.2, FLOOR_T - 0.2)))
        base = base.fuse(Part.makeBox(6.0, 2.2, rib_h + 3.7, Vector(gx, ESP_CENTER_Y + 14.3, FLOOR_T - 0.2)))

    base = base.removeSplitter()

    # ==========================================================================
    # Subtractive Cuts (screw pilots, USB-C port, wire notch, vents)
    # ==========================================================================
    cutters = []

    # Corner M3 pilot holes (blind from top Z = BASE_H downward)
    for bx, by in M3_BOSS_CENTERS:
        cutters.append(
            Part.makeCylinder(M3_PILOT_DIA / 2.0, M3_PILOT_DEPTH + 0.5,
                              Vector(bx, by, BASE_H - M3_PILOT_DEPTH))
        )

    # SCD30 M2.5 standoff pilot holes
    for sx, sy in SCD_HOLES:
        cutters.append(
            Part.makeCylinder(SCD_PILOT_DIA / 2.0, SCD_PILOT_DEPTH + 0.5,
                              Vector(sx, sy, FLOOR_T + SCD_STANDOFF_H - SCD_PILOT_DEPTH))
        )

    # Dual USB-C cutout on left outer wall (X = -1 .. WALL_T + 1)
    cutters.append(
        Part.makeBox(
            WALL_T + 2.0,
            USBC_CUT_W,
            USBC_CUT_H,
            Vector(-1.0, ESP_CENTER_Y - USBC_CUT_W / 2.0, USBC_CUT_Z0),
        )
    )

    # Internal thermal baffle wire pass-through notch (open at top for easy drop-in wiring)
    cutters.append(
        Part.makeBox(
            WIRE_NOTCH_X1 - WIRE_NOTCH_X0,
            BAFFLE_T + 2.0,
            BASE_H - WIRE_NOTCH_Z0 + 1.0,
            Vector(WIRE_NOTCH_X0, BAFFLE_Y0 - 1.0, WIRE_NOTCH_Z0),
        )
    )

    # Front SCD30 passive diffusion vents (9 vertical rounded slots, zero-support FDM)
    for i in range(9):
        vx = 20.3 + i * 4.8
        cutters.append(make_wall_slot_y(vx, 15.0, 2.6, 13.0, -1.0, WALL_T + 2.0))

    # Rear ESP32-S3 heat exhaust vents (8 vertical rounded slots along rear wall)
    for i in range(8):
        vx = 18.0 + i * 6.2
        cutters.append(make_wall_slot_y(vx, 16.0, 2.8, 12.0, OUTER_W - WALL_T - 1.0, WALL_T + 2.0))

    # Right-side SCD30 cross-ventilation slots (front chamber only, clear of right M3 boss)
    for vy in (14.5, 20.0, 25.5):
        r = 1.3
        span_z = 9.0
        c1 = Part.makeCylinder(r, WALL_T + 2.0, Vector(OUTER_L - WALL_T - 1.0, vy, 15.0 - span_z / 2.0), Vector(1, 0, 0))
        c2 = Part.makeCylinder(r, WALL_T + 2.0, Vector(OUTER_L - WALL_T - 1.0, vy, 15.0 + span_z / 2.0), Vector(1, 0, 0))
        slot = c1.fuse(c2).fuse(
            Part.makeBox(WALL_T + 2.0, 2 * r, span_z, Vector(OUTER_L - WALL_T - 1.0, vy - r, 15.0 - span_z / 2.0))
        )
        cutters.append(slot)

    # Left-side SCD30 cross-ventilation slots (front chamber only, clear of front-left M3 boss)
    for vy in (14.5, 20.0, 25.5):
        r = 1.3
        span_z = 9.0
        c1 = Part.makeCylinder(r, WALL_T + 2.0, Vector(-1.0, vy, 15.0 - span_z / 2.0), Vector(1, 0, 0))
        c2 = Part.makeCylinder(r, WALL_T + 2.0, Vector(-1.0, vy, 15.0 + span_z / 2.0), Vector(1, 0, 0))
        slot = c1.fuse(c2).fuse(
            Part.makeBox(WALL_T + 2.0, 2 * r, span_z, Vector(-1.0, vy - r, 15.0 - span_z / 2.0))
        )
        cutters.append(slot)

    base = base.cut(Part.makeCompound(cutters)).removeSplitter()
    return base


def build_lid():
    """Build the top lid in assembled position (Z = BASE_H .. BASE_H + LID_H)."""
    z_top_base = BASE_H

    # 1. Outer lid cap matching base footprint & corner radius
    lid = make_rounded_box(OUTER_L, OUTER_W, LID_H, OUTER_FILLET_R, Vector(0, 0, z_top_base))

    # 2. Inner perimeter alignment lip (segmented cleanly away from corner M3 bosses & baffle)
    lip_inset = WALL_T + FDM_CLEARANCE
    lip_z0 = z_top_base - LIP_H

    front_lip = Part.makeBox(OUTER_L - 26.0, LIP_T, LIP_H + 0.2, Vector(13.0, lip_inset, lip_z0))
    rear_lip = Part.makeBox(OUTER_L - 26.0, LIP_T, LIP_H + 0.2, Vector(13.0, OUTER_W - lip_inset - LIP_T, lip_z0))
    right_lip_front = Part.makeBox(LIP_T, 16.0, LIP_H + 0.2, Vector(OUTER_L - lip_inset - LIP_T, 13.0, lip_z0))
    right_lip_rear = Part.makeBox(LIP_T, 24.0, LIP_H + 0.2, Vector(OUTER_L - lip_inset - LIP_T, 37.5, lip_z0))
    left_lip_front = Part.makeBox(LIP_T, 16.0, LIP_H + 0.2, Vector(lip_inset, 13.0, lip_z0))
    baffle_seal = Part.makeBox(60.0, 1.4, LIP_H + 0.2, Vector(6.0, BAFFLE_Y1 + FDM_CLEARANCE, lip_z0))

    lid = lid.fuse(front_lip).fuse(rear_lip).fuse(right_lip_front).fuse(right_lip_rear)
    lid = lid.fuse(left_lip_front).fuse(baffle_seal)

    # Gentle ESP32-S3 hold-down pads on outer PCB edge strips (completely outside the 18 mm WROOM RF shield!)
    # WROOM shield spans Y = ESP_CENTER_Y +/- 9.0; pads sit at +/- 10.2 .. +/- 12.6 (X = 66.5 .. 69.5)
    hold_z0 = ESP_PCB_SEAT_Z + 2.0
    hold_h = z_top_base - hold_z0 + 0.2
    for hy in (ESP_CENTER_Y - 12.6, ESP_CENTER_Y + 10.2):
        lid = lid.fuse(Part.makeBox(3.0, 2.4, hold_h, Vector(66.5, hy, hold_z0)))

    lid = lid.removeSplitter()

    # ==========================================================================
    # Lid Subtractive Cuts (4x M3 counterbored holes, vents, BOOT/RST access)
    # ==========================================================================
    cutters = []

    for bx, by in M3_BOSS_CENTERS:
        cutters.append(Part.makeCylinder(M3_CLEAR_DIA / 2.0, LID_H + 2.0, Vector(bx, by, z_top_base - 1.0)))
        cutters.append(Part.makeCylinder(M3_CBORE_DIA / 2.0, M3_CBORE_DEPTH + 1.0,
                                         Vector(bx, by, z_top_base + LID_H - M3_CBORE_DEPTH)))

    # Top hexagonal honeycomb diffusion grille over SCD30 chamber (symmetric 3-row honeycomb)
    cutters.extend(
        make_honeycomb_cutters(
            cx=SCD_CENTER_X,
            cy=SCD_CENTER_Y,
            cols_outer=7,
            rows=3,
            hex_r=2.6,
            pitch_x=6.2,
            z0=z_top_base - 1.0,
            height=LID_H + 2.0,
        )
    )

    # Top hexagonal honeycomb heat-exhaust grille over ESP32-S3 chamber (clear of BOOT/RST & hold-down pads)
    cutters.extend(
        make_honeycomb_cutters(
            cx=41.0,
            cy=ESP_CENTER_Y,
            cols_outer=7,
            rows=3,
            hex_r=2.6,
            pitch_x=6.2,
            z0=z_top_base - 1.0,
            height=LID_H + 2.0,
        )
    )

    # BOOT (GPIO 0) & RST pinhole access near USB-C end of ESP32-S3
    for by in (ESP_CENTER_Y - 5.2, ESP_CENTER_Y + 5.2):
        cutters.append(Part.makeCylinder(2.1, LID_H + 2.0, Vector(11.0, by, z_top_base - 1.0)))

    lid = lid.cut(Part.makeCompound(cutters)).removeSplitter()
    return lid


# ==============================================================================
# Build, Register in FreeCAD Doc, and Export Print-Ready STLs
# ==============================================================================
base_shape = build_base()
lid_shape = build_lid()

base_obj = doc.addObject("Part::Feature", "EnclosureBase")
base_obj.Shape = base_shape

lid_obj = doc.addObject("Part::Feature", "EnclosureLid")
lid_obj.Shape = lid_shape

doc.recompute()

out_dir = os.path.dirname(os.path.abspath(__file__)) if "__file__" in globals() else work_dir
os.makedirs(out_dir, exist_ok=True)

base_stl_path = os.path.join(out_dir, "scd30_esp32s3_base.stl")
lid_stl_path = os.path.join(out_dir, "scd30_esp32s3_lid.stl")
base_step_path = os.path.join(out_dir, "scd30_esp32s3_base.step")
lid_step_path = os.path.join(out_dir, "scd30_esp32s3_lid.step")

# Base sits flat on Z = 0 as-is; lid flips 180 deg around X so top face sits flat on Z = 0
lid_print = lid_shape.copy()
lid_print.rotate(Vector(OUTER_L / 2.0, OUTER_W / 2.0, BASE_H + LID_H), Vector(1, 0, 0), 180.0)
lid_print.translate(Vector(0, 0, -(BASE_H + LID_H)))

base_shape.exportStep(base_step_path)
lid_print.exportStep(lid_step_path)

for label, path, shp in [
    ("BASE", base_stl_path, base_shape),
    ("LID", lid_stl_path, lid_print),
]:
    mesh = MeshPart.meshFromShape(Shape=shp, LinearDeflection=0.05, AngularDeflection=0.25, Relative=False)
    mesh.write(path)
    print(f"EXPORTED_{label}_STL:", path, "vol_mm3:", round(shp.Volume, 1),
          "solid:", mesh.isSolid(), "valid_brep:", shp.isValid(),
          "facets:", mesh.CountFacets)
