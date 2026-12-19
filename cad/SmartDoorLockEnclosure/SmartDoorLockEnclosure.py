# Parametric 3D Smart Door Lock Enclosure Generator for Autodesk Fusion 360
# Hardware accommodated:
#   - 16x2 I2C LCD (80x36mm PCB, 72.4x25.4mm bezel window, 75x31mm M3 mounts)
#   - 4x4 Membrane Keypad (69x76.5mm pad + bottom ribbon cable pass-through)
#   - RFID-RC522 (60x40mm) internal pocket behind 1.5mm thin tap-wall + embossed icon
#   - 12V Cabinet Solenoid Door Lock (~54x42x28.5mm) with right-side bolt exit slot + flange bosses
#   - 2x 170-pin Mini Breadboards side-by-side (70x47mm) + ESP32 DEVKIT V1 + Buzzer
#   - LM2596 DC-DC Buck Converter (43x21mm) + top ventilation slots
#   - 1-Channel 12V Relay Module (43x17.5mm)
#   - 12V DC Barrel Jack bottom entry + cradle & Left-side Micro-USB access slot

import adsk.core
import adsk.fusion
import traceback
import math
import os


LOG_PATH = os.path.join(os.path.dirname(os.path.abspath(__file__)), "last_run.log")


def log(msg):
    try:
        with open(LOG_PATH, "a", encoding="utf-8") as f:
            f.write(msg + "\n")
    except Exception:
        pass


def mm(val):
    """Convert millimeters to Fusion 360 internal units (centimeters)."""
    return float(val) / 10.0


def add_user_param(design, name, val_mm, comment=""):
    try:
        up = design.userParameters
        existing = up.itemByName(name)
        if existing:
            existing.expression = f"{val_mm} mm"
        else:
            up.add(name, adsk.core.ValueInput.createByString(f"{val_mm} mm"), "mm", comment)
    except Exception as e:
        log(f"Param warn ({name}): {e}")


def make_offset_plane(comp, base_plane, axis_vec, target_mm):
    """Create a construction plane offset to an exact world coordinate along axis_vec."""
    n = base_plane.geometry.normal
    dot = n.x * axis_vec[0] + n.y * axis_vec[1] + n.z * axis_vec[2]
    signed_dist = mm(target_mm) if dot >= 0 else -mm(target_mm)
    planes = comp.constructionPlanes
    inp = planes.createInput()
    inp.setByOffset(base_plane, adsk.core.ValueInput.createByReal(signed_dist))
    return planes.add(inp)


def sketch_rounded_rect(sketch, cx, cy, w, h, r):
    """Draw a guaranteed-closed rounded rectangle (in mm) by chaining exact SketchPoints."""
    lines = sketch.sketchCurves.sketchLines
    arcs = sketch.sketchCurves.sketchArcs
    hw = w / 2.0
    hh = h / 2.0
    r = min(r, hw - 0.5, hh - 0.5)

    p_start = adsk.core.Point3D.create(mm(cx - hw + r), mm(cy - hh), 0)
    p_br_b  = adsk.core.Point3D.create(mm(cx + hw - r), mm(cy - hh), 0)
    p_tr_r  = adsk.core.Point3D.create(mm(cx + hw),     mm(cy + hh - r), 0)
    p_tl_t  = adsk.core.Point3D.create(mm(cx - hw + r), mm(cy + hh), 0)
    p_bl_l  = adsk.core.Point3D.create(mm(cx - hw),     mm(cy - hh + r), 0)

    c_br = adsk.core.Point3D.create(mm(cx + hw - r), mm(cy - hh + r), 0)
    c_tr = adsk.core.Point3D.create(mm(cx + hw - r), mm(cy + hh - r), 0)
    c_tl = adsk.core.Point3D.create(mm(cx - hw + r), mm(cy + hh - r), 0)
    c_bl = adsk.core.Point3D.create(mm(cx - hw + r), mm(cy - hh + r), 0)

    l1 = lines.addByTwoPoints(p_start, p_br_b)
    a1 = arcs.addByCenterStartSweep(c_br, l1.endSketchPoint, math.pi / 2.0)
    l2 = lines.addByTwoPoints(a1.endSketchPoint, p_tr_r)
    a2 = arcs.addByCenterStartSweep(c_tr, l2.endSketchPoint, math.pi / 2.0)
    l3 = lines.addByTwoPoints(a2.endSketchPoint, p_tl_t)
    a3 = arcs.addByCenterStartSweep(c_tl, l3.endSketchPoint, math.pi / 2.0)
    l4 = lines.addByTwoPoints(a3.endSketchPoint, p_bl_l)
    arcs.addByCenterStartSweep(c_bl, l4.endSketchPoint, math.pi / 2.0)

    # Safety fallback if any profile fails to close
    if sketch.profiles.count == 0:
        log("Rounded rect had 0 profiles; falling back to plain rectangle")
        sketch_rect(sketch, cx, cy, w, h)


def sketch_rect(sketch, cx, cy, w, h):
    """Add a centered rectangle in mm on the given sketch."""
    lines = sketch.sketchCurves.sketchLines
    p1 = adsk.core.Point3D.create(mm(cx - w / 2.0), mm(cy - h / 2.0), 0)
    p2 = adsk.core.Point3D.create(mm(cx + w / 2.0), mm(cy + h / 2.0), 0)
    lines.addTwoPointRectangle(p1, p2)


def sketch_circle(sketch, cx, cy, dia):
    """Add a circle in mm on the given sketch."""
    circles = sketch.sketchCurves.sketchCircles
    circles.addByCenterRadius(adsk.core.Point3D.create(mm(cx), mm(cy), 0), mm(dia / 2.0))


def collect_all_profiles(sketch):
    coll = adsk.core.ObjectCollection.create()
    for i in range(sketch.profiles.count):
        coll.add(sketch.profiles.item(i))
    return coll


def extrude_profiles(comp, profiles, dist_mm, operation, target_body=None):
    """Safely extrude profile(s) in positive or negative direction using modern OneSideExtent."""
    extrudes = comp.features.extrudeFeatures
    inp = extrudes.createInput(profiles, operation)

    direction = (
        adsk.fusion.ExtentDirections.PositiveExtentDirection
        if dist_mm >= 0
        else adsk.fusion.ExtentDirections.NegativeExtentDirection
    )
    extent_def = adsk.fusion.DistanceExtentDefinition.create(
        adsk.core.ValueInput.createByReal(mm(abs(dist_mm)))
    )
    inp.setOneSideExtent(extent_def, direction)

    # IMPORTANT: participantBodies is only valid for Cut / Intersect in Fusion 360 API!
    if target_body is not None and operation in (
        adsk.fusion.FeatureOperations.CutFeatureOperation,
        adsk.fusion.FeatureOperations.IntersectFeatureOperation,
    ):
        inp.participantBodies = [target_body]

    return extrudes.add(inp)


def extrude_cut_symmetric(comp, profiles, half_dist_mm, target_body=None):
    """Symmetric cut extending +/- half_dist_mm on BOTH sides of the sketch plane."""
    extrudes = comp.features.extrudeFeatures
    inp = extrudes.createInput(profiles, adsk.fusion.FeatureOperations.CutFeatureOperation)
    # isFullLength = False -> extends half_dist_mm in BOTH directions (total = 2 * half_dist_mm)
    inp.setSymmetricExtent(adsk.core.ValueInput.createByReal(mm(half_dist_mm)), False)
    if target_body is not None:
        inp.participantBodies = [target_body]
    return extrudes.add(inp)


def pick_largest_profile(sketch):
    best_prof = None
    best_span = -1.0
    for i in range(sketch.profiles.count):
        p = sketch.profiles.item(i)
        bb = p.boundingBox
        span = (bb.maxPoint.x - bb.minPoint.x) + (bb.maxPoint.y - bb.minPoint.y)
        if span > best_span:
            best_span = span
            best_prof = p
    return best_prof


def extrude_ring_wall(comp, plane, cx, cy, inner_w, inner_h, wall_t, height_mm):
    """Create a rectangular retaining cradle wall around an internal module."""
    sk = comp.sketches.add(plane)
    sketch_rect(sk, cx, cy, inner_w + 2.0 * wall_t, inner_h + 2.0 * wall_t)
    sketch_rect(sk, cx, cy, inner_w, inner_h)
    prof = pick_largest_profile(sk)
    if prof is not None:
        return extrude_profiles(comp, prof, height_mm, adsk.fusion.FeatureOperations.JoinFeatureOperation)
    return None


def add_standoff_boss(comp, plane, cx, cy, outer_dia, hole_dia, height_mm):
    """Create a cylindrical screw boss with pilot hole."""
    sk = comp.sketches.add(plane)
    sketch_circle(sk, cx, cy, outer_dia)
    if hole_dia > 0:
        sketch_circle(sk, cx, cy, hole_dia)
    prof = pick_largest_profile(sk)
    if prof is not None:
        return extrude_profiles(comp, prof, height_mm, adsk.fusion.FeatureOperations.JoinFeatureOperation)
    return None


def build_main_housing(root_comp, P):
    """Component 1: Main Enclosure Housing (Z = 0 to body_depth)."""
    log("Building Main_Housing...")
    occ = root_comp.occurrences.addNewComponent(adsk.core.Matrix3D.create())
    comp = occ.component
    comp.name = "Main_Housing"

    W = P["W"]
    H = P["H"]
    wall = P["wall"]
    D = P["body_depth"]

    xy = comp.xYConstructionPlane
    yz = comp.yZConstructionPlane
    xz = comp.xZConstructionPlane

    # 1. Outer Solid Block with exact 8mm rounded corners (Z = 0 -> D)
    sk_outer = comp.sketches.add(xy)
    sketch_rounded_rect(sk_outer, 0, 0, W, H, P["corner_r"])
    ext_outer = extrude_profiles(comp, sk_outer.profiles.item(0), D, adsk.fusion.FeatureOperations.NewBodyFeatureOperation)
    body = ext_outer.bodies.item(0)
    body.name = "Housing_Body"
    log("  [OK] Outer housing block")

    # 2. Inner Hollow Cavity with matching 5mm rounded corners (Z = wall -> D)
    plane_floor = make_offset_plane(comp, xy, (0, 0, 1), wall)
    sk_cav = comp.sketches.add(plane_floor)
    sketch_rounded_rect(sk_cav, 0, 0, W - 2.0 * wall, H - 2.0 * wall, max(1.0, P["corner_r"] - wall))
    extrude_profiles(comp, sk_cav.profiles.item(0), D - wall + 1.0, adsk.fusion.FeatureOperations.CutFeatureOperation, body)
    log("  [OK] Inner hollow cavity")

    # 3. Four Corner M3 Screw Bosses tucked inside the 4 rounded corners
    boss_x = (W / 2.0 - wall) - 5.5
    boss_y = (H / 2.0 - wall) - 5.5
    for sx in (-1, 1):
        for sy in (-1, 1):
            add_standoff_boss(comp, plane_floor, sx * boss_x, sy * boss_y, 9.0, 2.7, D - wall - 0.2)
    log("  [OK] Corner M3 bosses")

    # 4. Internal Module Cradles on Inner Floor (Z = wall)
    # 4a. Two 170-pin Mini Breadboards + ESP32 + Buzzer Bay (Bottom-Left)
    extrude_ring_wall(comp, plane_floor, -39.0, -30.0, 72.5, 50.5, 2.0, 7.0)

    # 4b. LM2596 DC-DC Buck Converter Bay (Top-Left, 44x22mm)
    extrude_ring_wall(comp, plane_floor, -46.0, 55.0, 44.5, 22.5, 1.8, 6.0)

    # 4c. 1-Channel 12V Relay Module Bay (Center-Upper, 44x19mm)
    extrude_ring_wall(comp, plane_floor, -2.0, 21.5, 44.5, 19.5, 1.8, 6.0)

    # 4d. 12V Solenoid Lock Bay (Right-Upper, X = +26..+81, Y_center = +42)
    sk_sol_stop = comp.sketches.add(plane_floor)
    sketch_rect(sk_sol_stop, 25.2, 42.0, 2.0, 44.0)
    extrude_profiles(comp, sk_sol_stop.profiles.item(0), 14.0, adsk.fusion.FeatureOperations.JoinFeatureOperation)

    for fx in (38.0, 66.0):
        for fy in (42.0 - 26.5, 42.0 + 26.5):
            add_standoff_boss(comp, plane_floor, fx, fy, 7.5, 3.0, 4.0)

    # 4e. 12V DC Barrel Jack Internal Retention Cradle (Bottom-Right)
    extrude_ring_wall(comp, plane_floor, 45.0, -73.0, 10.5, 13.0, 1.8, 12.0)
    log("  [OK] Internal module cradles")

    # 5. Side & Back Cutouts
    # 5a. RIGHT WALL (+X = W/2): Solenoid Latch Bolt Exit Slot (Y = +42, Z = 17.5, size 15x15mm)
    plane_right = make_offset_plane(comp, yz, (1, 0, 0), W / 2.0)
    sk_bolt = comp.sketches.add(plane_right)
    pb1 = sk_bolt.modelToSketchSpace(adsk.core.Point3D.create(mm(W / 2.0), mm(42.0 - 7.5), mm(17.5 - 7.5)))
    pb2 = sk_bolt.modelToSketchSpace(adsk.core.Point3D.create(mm(W / 2.0), mm(42.0 + 7.5), mm(17.5 + 7.5)))
    sk_bolt.sketchCurves.sketchLines.addTwoPointRectangle(pb1, pb2)
    extrude_cut_symmetric(comp, sk_bolt.profiles.item(0), 6.0, body)

    # 5b. LEFT WALL (-X = -W/2): Micro-USB Service Access Slot (Y = -30, Z = 17, size 16x10mm)
    plane_left = make_offset_plane(comp, yz, (1, 0, 0), -W / 2.0)
    sk_usb = comp.sketches.add(plane_left)
    pu1 = sk_usb.modelToSketchSpace(adsk.core.Point3D.create(mm(-W / 2.0), mm(-30.0 - 8.0), mm(17.0 - 5.0)))
    pu2 = sk_usb.modelToSketchSpace(adsk.core.Point3D.create(mm(-W / 2.0), mm(-30.0 + 8.0), mm(17.0 + 5.0)))
    sk_usb.sketchCurves.sketchLines.addTwoPointRectangle(pu1, pu2)
    extrude_cut_symmetric(comp, sk_usb.profiles.item(0), 6.0, body)

    # 5c. BOTTOM WALL (-Y = -H/2): 12V DC Barrel Jack Hole (X = +45, Z = 12.5, Dia 10.2mm)
    plane_bot = make_offset_plane(comp, xz, (0, 1, 0), -H / 2.0)
    sk_dc = comp.sketches.add(plane_bot)
    pdc = sk_dc.modelToSketchSpace(adsk.core.Point3D.create(mm(45.0), mm(-H / 2.0), mm(12.5)))
    sk_dc.sketchCurves.sketchCircles.addByCenterRadius(pdc, mm(5.1))
    extrude_cut_symmetric(comp, sk_dc.profiles.item(0), 7.0, body)

    # 5d. TOP WALL (+Y = +H/2): Heat Ventilation Slots above LM2596 Buck Converter
    plane_top = make_offset_plane(comp, xz, (0, 1, 0), H / 2.0)
    sk_vent = comp.sketches.add(plane_top)
    for vx in (-62.0, -52.0, -42.0, -32.0):
        pv1 = sk_vent.modelToSketchSpace(adsk.core.Point3D.create(mm(vx - 2.0), mm(H / 2.0), mm(12.0)))
        pv2 = sk_vent.modelToSketchSpace(adsk.core.Point3D.create(mm(vx + 2.0), mm(H / 2.0), mm(26.0)))
        sk_vent.sketchCurves.sketchLines.addTwoPointRectangle(pv1, pv2)
    extrude_cut_symmetric(comp, collect_all_profiles(sk_vent), 6.0, body)

    # 5e. BACK WALL (Z = 0): 4x Door Mounting Screw Holes (Dia 4.5mm)
    sk_mount = comp.sketches.add(xy)
    for mx, my in ((-55.0, 73.0), (12.0, 73.0), (-55.0, -72.0), (55.0, -72.0)):
        sketch_circle(sk_mount, mx, my, 4.5)
    extrude_cut_symmetric(comp, collect_all_profiles(sk_mount), 6.0, body)
    log("  [OK] Side & back cutouts")

    return comp, body


def build_front_faceplate(root_comp, P):
    """Component 2: Removable Front Faceplate (Z = body_depth to body_depth + lid_thick)."""
    log("Building Front_Faceplate...")
    occ = root_comp.occurrences.addNewComponent(adsk.core.Matrix3D.create())
    comp = occ.component
    comp.name = "Front_Faceplate"

    W = P["W"]
    H = P["H"]
    wall = P["wall"]
    D = P["body_depth"]
    lid_t = P["lid_thick"]

    xy = comp.xYConstructionPlane
    plane_inner = make_offset_plane(comp, xy, (0, 0, 1), D)
    plane_outer = make_offset_plane(comp, xy, (0, 0, 1), D + lid_t)

    # 1. Main Front Plate Solid with matching 8mm rounded corners (Z = D -> D + lid_t)
    sk_lid = comp.sketches.add(plane_inner)
    sketch_rounded_rect(sk_lid, 0, 0, W, H, P["corner_r"])
    ext_lid = extrude_profiles(comp, sk_lid.profiles.item(0), lid_t, adsk.fusion.FeatureOperations.NewBodyFeatureOperation)
    body = ext_lid.bodies.item(0)
    body.name = "Faceplate_Body"
    log("  [OK] Faceplate base")

    # 2. Inner Alignment Rails (2.5mm into housing, clear of corner bosses)
    sk_lip = comp.sketches.add(plane_inner)
    inner_w = W - 2.0 * wall - 0.7
    inner_h = H - 2.0 * wall - 0.7
    lip_t = 1.8
    sketch_rect(sk_lip, 0, (inner_h - lip_t) / 2.0, inner_w - 26.0, lip_t)
    sketch_rect(sk_lip, 0, -(inner_h - lip_t) / 2.0, inner_w - 26.0, lip_t)
    sketch_rect(sk_lip, -(inner_w - lip_t) / 2.0, 0, lip_t, inner_h - 26.0)
    sketch_rect(sk_lip, (inner_w - lip_t) / 2.0, 0, lip_t, inner_h - 26.0)
    extrude_profiles(comp, collect_all_profiles(sk_lip), -2.5, adsk.fusion.FeatureOperations.JoinFeatureOperation)

    # 3. 16x2 I2C LCD Window Cutout (Center X = -10, Y = +52, Window = 72.4 x 25.4 mm)
    lcd_x, lcd_y = -10.0, 52.0
    sk_lcd = comp.sketches.add(plane_outer)
    sketch_rect(sk_lcd, lcd_x, lcd_y, 72.4, 25.4)
    extrude_cut_symmetric(comp, sk_lcd.profiles.item(0), 6.0, body)

    # LCD 4x M3 Inner Standoffs (75.0 x 31.0 mm spacing, 4.5 mm inward)
    for sx in (-37.5, 37.5):
        for sy in (-15.5, 15.5):
            add_standoff_boss(comp, plane_inner, lcd_x + sx, lcd_y + sy, 6.2, 2.6, -4.5)
    log("  [OK] LCD window & standoffs")

    # 4. 4x4 Membrane Keypad Outer Recess (Center X = -36, Y = -18, 70.5 x 78.0 mm, 1.0mm deep)
    kp_x, kp_y = -36.0, -18.0
    sk_kp = comp.sketches.add(plane_outer)
    sketch_rect(sk_kp, kp_x, kp_y, 70.5, 78.0)
    extrude_profiles(comp, sk_kp.profiles.item(0), -1.0, adsk.fusion.FeatureOperations.CutFeatureOperation, body)

    # Keypad Flat Ribbon Cable Exit Slot (bottom edge of keypad pad: Y = -57.5, 24.0 x 3.2 mm)
    sk_rib = comp.sketches.add(plane_outer)
    sketch_rect(sk_rib, kp_x, kp_y - 39.5, 24.0, 3.2)
    extrude_cut_symmetric(comp, sk_rib.profiles.item(0), 6.0, body)
    log("  [OK] Keypad recess & ribbon slot")

    # 5. RFID-RC522 Internal Pocket (Center X = +38, Y = -22, 40.8 x 60.8 mm)
    # Cut 1.5mm pocket from inner face UP into the 3.0mm lid -> leaves 1.5mm thin tap wall!
    rf_x, rf_y = 38.0, -22.0
    sk_rf_thin = comp.sketches.add(plane_inner)
    sketch_rect(sk_rf_thin, rf_x, rf_y, 40.8, 60.8)
    extrude_profiles(comp, sk_rf_thin.profiles.item(0), 1.5, adsk.fusion.FeatureOperations.CutFeatureOperation, body)

    # RC522 Retaining Walls extending 6.5mm inward (top open for 8-pin header wires)
    sk_rf_walls = comp.sketches.add(plane_inner)
    sketch_rect(sk_rf_walls, rf_x - 20.4 - 1.25, rf_y, 2.5, 63.0)
    sketch_rect(sk_rf_walls, rf_x + 20.4 + 1.25, rf_y, 2.5, 63.0)
    sketch_rect(sk_rf_walls, rf_x, rf_y - 30.4 - 1.25, 45.8, 2.5)
    extrude_profiles(comp, collect_all_profiles(sk_rf_walls), -6.5, adsk.fusion.FeatureOperations.JoinFeatureOperation)

    # Embossed Sleek RFID Tap Icon on Outer Front Face (0.6mm raised)
    sk_icon = comp.sketches.add(plane_outer)
    sketch_circle(sk_icon, rf_x, rf_y + 2.0, 4.0)
    for r_in, r_out in ((7.5, 9.5), (13.0, 15.0), (18.5, 20.5)):
        sketch_circle(sk_icon, rf_x, rf_y + 2.0, r_out * 2.0)
        sketch_circle(sk_icon, rf_x, rf_y + 2.0, r_in * 2.0)
    icon_profs = adsk.core.ObjectCollection.create()
    for i in range(sk_icon.profiles.count):
        p = sk_icon.profiles.item(i)
        bb = p.boundingBox
        dia_mm = (bb.maxPoint.x - bb.minPoint.x) * 10.0
        if (
            abs(dia_mm - 4.0) < 0.8
            or abs(dia_mm - 19.0) < 0.8
            or abs(dia_mm - 30.0) < 0.8
            or abs(dia_mm - 41.0) < 0.8
        ):
            icon_profs.add(p)
    if icon_profs.count > 0:
        extrude_profiles(comp, icon_profs, 0.6, adsk.fusion.FeatureOperations.JoinFeatureOperation)
    log("  [OK] RFID pocket & icon")

    # 6. Front Buzzer Acoustic Grill Slots (below RFID tap zone)
    sk_spk = comp.sketches.add(plane_outer)
    for sy in (-60.0, -64.0, -68.0):
        sketch_rect(sk_spk, rf_x, sy, 26.0, 1.8)
    extrude_cut_symmetric(comp, collect_all_profiles(sk_spk), 6.0, body)

    # 7. Four Corner M3 Clearance Holes + Flush Screw-Head Recess
    boss_x = (W / 2.0 - wall) - 5.5
    boss_y = (H / 2.0 - wall) - 5.5
    sk_holes = comp.sketches.add(plane_outer)
    for sx in (-1, 1):
        for sy in (-1, 1):
            sketch_circle(sk_holes, sx * boss_x, sy * boss_y, 3.4)
    extrude_cut_symmetric(comp, collect_all_profiles(sk_holes), 6.0, body)

    sk_cs = comp.sketches.add(plane_outer)
    for sx in (-1, 1):
        for sy in (-1, 1):
            sketch_circle(sk_cs, sx * boss_x, sy * boss_y, 6.2)
    extrude_profiles(comp, collect_all_profiles(sk_cs), -1.4, adsk.fusion.FeatureOperations.CutFeatureOperation, body)
    log("  [OK] Grill & corner holes")

    return comp, body


def run(context):
    ui = None
    try:
        # Clear previous debug log
        try:
            with open(LOG_PATH, "w", encoding="utf-8") as f:
                f.write("=== SmartDoorLockEnclosure Run Started ===\n")
        except Exception:
            pass

        app = adsk.core.Application.get()
        ui = app.userInterface

        design = adsk.fusion.Design.cast(app.activeProduct)
        if not design or design.rootComponent.bRepBodies.count > 0 or design.rootComponent.occurrences.count > 0:
            app.documents.add(adsk.core.DocumentTypes.FusionDesignDocumentType)
            design = adsk.fusion.Design.cast(app.activeProduct)

        design.designType = adsk.fusion.DesignTypes.ParametricDesignType
        root_comp = design.rootComponent

        P = {
            "W": 168.0,
            "H": 166.0,
            "body_depth": 58.0,
            "lid_thick": 3.0,
            "wall": 3.0,
            "corner_r": 8.0,
        }

        add_user_param(design, "Box_Width", P["W"], "Total enclosure width")
        add_user_param(design, "Box_Height", P["H"], "Total enclosure height")
        add_user_param(design, "Housing_Depth", P["body_depth"], "Main housing depth")
        add_user_param(design, "Lid_Thickness", P["lid_thick"], "Front faceplate thickness")
        add_user_param(design, "Wall_Thickness", P["wall"], "Outer shell wall thickness")
        add_user_param(design, "Corner_Radius", P["corner_r"], "Vertical corner radius")

        build_main_housing(root_comp, P)
        build_front_faceplate(root_comp, P)

        cam = app.activeViewport.camera
        cam.isFitView = True
        app.activeViewport.camera = cam
        app.activeViewport.refresh()

        log("=== SUCCESS ===")
        ui.messageBox(
            "Smart Door Lock Enclosure generated successfully!\n\n"
            "Outer Size: 168 x 166 x 61 mm\n"
            "Components:\n"
            "  1. Main_Housing (Solenoid bolt exit on Right, 2x Breadboards, LM2596, Relay, DC Jack, USB)\n"
            "  2. Front_Faceplate (16x2 LCD window, 4x4 Keypad recess + ribbon slot, 1.5mm RFID pocket + icon, Buzzer grill)\n\n"
            "Right-click each component -> 'Save As Mesh' to export STL/3MF for 3D printing.",
            "ZAN Tech Smart Door Lock CAD"
        )
    except Exception:
        err = traceback.format_exc()
        log("=== ERROR ===\n" + err)
        if ui:
            ui.messageBox("Script failed:\n" + err)
