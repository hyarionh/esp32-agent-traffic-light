// =============================================================================
//  ESP32 Agent Traffic Light - enclosure ("Fresh Projects")
//  Parametric, support-free, FDM friendly. Units: mm. OpenSCAD 2021.01+.
// =============================================================================
//
//  SHAPE: "L" in plan view (seen from above)
//
//        back   +---------+
//               | BAY     |   <- rectangular bulge, LEFT end (USB side):
//               | (ESP32, |      ESP32 board + capacitor/resistor, 27 mm tall
//               |  cap)   |
//        front  +---------+----------------------------+
//               | LED tube: diffuser + strip, 22 mm    |  <- thin arm, full length
//               +--------------------------------------+
//                          LED window faces FRONT (Y = 0)
//
//  The bulge sits at the left end behind the tube, so the footprint extends
//  BACKWARDS from the front arm: it cannot tip forward. All the weight
//  (board, cap, thicker walls) is at the rear-left, the front arm is light.
//
//  HEIGHT LEVELS / LID (decision): flat base for both; the tube arm is lower
//  (H_tube = 22) than the bay (H_bay = 27, = 2 floor + 25 internal). The lid is
//  ONE L-shaped part with ONE flat top plane (top plane = 27 + 3 = 30 mm).
//  Over the bay it is a 3 mm plate; over the tube arm it is a HOLLOW 8 mm deep
//  section (2 mm top plate, 2 mm skirt walls, open underside) that bridges the
//  5 mm step, so both sections bear on their walls. Printed upside down (flat
//  top on the bed) the cavity opens upward: no overhang, no supports. The two
//  arm screws run through 7.4 mm OD tubes inside the cavity down to the
//  body bosses.
//  (Letting the bay grow downward was rejected: the arm would float above
//  the desk and need supports; two separate lids were rejected: more parts.)
//
//  PARTS (3 printed parts)
//    body     - L-shaped block, open on top.            Grey / black filament.
//    lid      - L-shaped flat top cover, 4 x M3 self-tapping into plastic.
//               "Fresh Projects" engraved on top.        Grey / black filament.
//    diffuser - thin strip that drops into the front groove from the top.
//               WHITE filament (translucent window).
//
//  COORDINATES (assembly): X = length (left->right as seen from the front),
//  Y = depth (Y=0 is the FRONT face, light window), Z = up. Body origin is the
//  front-left-bottom corner.
//
//  FEATURES ALONG THE LED STRIP (what the "posts" are)
//    "keeper teeth": small 2.4 x 3 mm stubs standing on the strip seat between
//    the diffuser and the LED strip. They are NOT reinforcement. They do two
//    jobs: (1) stop the diffuser from falling/leaning back onto the LEDs and
//    (2) keep a fixed air gap (led_gap) between LED face and diffuser so the
//    light spreads. They sit midway BETWEEN LEDs, one per `tooth_every` LEDs
//    (default 2 -> 6 teeth for 10 LEDs), so they never shade an LED.
//    The lid has no hold-down ribs: strip and board are simply held by their
//    channel/rails/stops, the diffuser by front wall + teeth + end overlaps
//    (with the lid off the diffuser can be lifted out, otherwise it stays put;
//    the lid plug and lid ceiling sit above it).
//
//  PRINT ORIENTATION (no supports anywhere)
//    body     : open side UP, flat bottom on the bed.
//    lid      : printed UPSIDE DOWN (engraved top face on the bed, walls point
//               up). The engraved text then ends up as a clean recess.
//    diffuser : lying flat on its large face (1.2 mm = 4-6 layers thick).
//    Short bridges only: USB cutout has a 45 deg chamfered roof (4 mm flat
//    span), feet recesses are 8 mm, the wire slot and the light window are
//    open to the top (no bridging at all).
//
//  PRINT SETTINGS (Flashforge Creator Pro, PLA, 0.4 mm nozzle)
//    body/lid : 0.2 mm layers, 3 perimeters, 20-30 % infill, 3+ top layers.
//    diffuser : WHITE PLA, 0.1-0.2 mm layers, 100 % infill, 1.2 mm thick.
//               Thinner = brighter but shows LED hot spots; thicker (1.6) =
//               more even but dimmer. If hot spots show, raise `led_gap`.
//    Resin (Halot Mage): set fit_clr = 0.1.
//    Plate size of part="all_print": see echo output (fits 227 x 148 bed;
//    for the resin printer export the parts separately).
//
//  ASSEMBLY ORDER
//    1. Self-tap the 4 boss pilot holes once with the M3 screws (optional).
//    2. Stand the LED strip on its 10 mm edge in the channel (LEDs facing the
//       FRONT), pigtail end at the LEFT end; feed the 3 wires (5V, GND, data)
//       through the wire slot in the partition into the electronics bay.
//    3. Solder wires + 1000 uF cap (observe polarity) + 330 ohm in the data
//       line; the cap sits in the cradle beside the board.
//    4. Lay the ESP32 board on the two end rails (header pins hang down in the
//       open space beneath), USB connector at the LEFT end, poking into the
//       USB cutout. Corner posts stop it sliding.
//    5. Drop the white diffuser into the front groove from the top.
//    6. Put the lid on and fix it with 4 countersunk M3 screws:
//       2 x M3 x 12 in the bay bosses, 2 x M3 x 16 in the two arm bosses
//       (front-left and right end), because the arm part of the lid is
//       hollow and its screws pass through 8 mm of lid before the boss.
//    LED WINDOW: the LED face looks out of the FRONT (Y=0) wall only; the
//    window is a slot open to the top that the lid's front plug closes.
//
//  EXPORT:  openscad -D 'part="body"' -o body.stl agent_light_enclosure.scad
//           part = "assembly" | "body" | "lid" | "diffuser" | "all_print"
//  Default is "all_print" (all three parts side by side on one plate).
// =============================================================================

//part = "all_print";      // "assembly","body","lid","diffuser","all_print"
part = "all_print";
show_ghosts = true;      // assembly only: ghost ESP32, strip, capacitor
lid_lift    = 12;        // assembly only: lid raised by this much (0 = closed)

// ------------------------------- general -------------------------------------
wall        = 2.0;       // min wall thickness
fit_clr     = 0.2;       // fit clearance per side (resin: 0.1)
floor_t     = 2.0;       // bottom plate thickness
corner_r    = 3.5;       // vertical outer corner radius (= boss_c)
$fn         = 40;

// ------------------------------- LED strip -----------------------------------
led_count   = 10;
led_pitch   = 16;        // mm between LEDs
strip_slack = 5;         // extra strip length in total
strip_w     = 10;        // strip width, stands on this edge (vertical)
strip_t     = 3.5;       // strip thickness (silicone coated)
strip_lift  = 3;         // strip bottom above floor top (centres the window)
led_gap     = 3;         // free space LED face -> diffuser back (diffusion)
tooth_every = 2;         // one keeper tooth per this many LEDs
tooth_w     = 2.4;       // tooth width along X (>= 2)
tooth_h     = 10;        // tooth height above the strip seat
tube_top_margin = 4;     // tube wall top above diffuser top

// ------------------------------- diffuser ------------------------------------
diff_t      = 1.2;       // thickness (1.2 - 1.6)
diff_lip    = 2;         // overlap of diffuser behind the front wall (each side)
window_margin = 2;       // window longer than LED span by this (total)
window_h    = strip_w + 2;     // visible window height

// ------------------------------- ESP32 board ---------------------------------
board_l     = 60;        // along X
board_w     = 30;        // along Y
pcb_t       = 1.6;
pin_h       = 10;        // header pin projection below PCB (clearance)
bay_h       = 25;        // internal height above floor (pins+board+wires)
board_clr   = 0.4;       // slack around board
usb_gap     = 1.0;       // board edge to inside of USB end wall
wire_gap    = 4;         // clear lane between partition and board (wires)
rail_w      = 3;         // board support rail width at both short ends
post_len    = 6;         // corner stop length
post_t      = 1.5;       // corner stop thickness
// USB cutout (in LEFT end wall), generous
usb_w       = 12;
usb_h       = 8;
usb_cz      = 1.5;       // connector centre above PCB top surface
usb_chamfer = 4;         // 45 deg roof so the bridge is only usb_w-2*chamfer
// capacitor / resistor
cap_d       = 10;
cap_h       = 20;
cap_gap     = 5;         // cradle distance right of the board stop
cradle_h    = 10;
// wire pass-through (open to top)
wire_slot_w = 10;

// ------------------------------- lid & screws --------------------------------
lid_t       = 3;
pilot_d     = 2.5;       // pilot hole in boss (self-tapping)
pilot_depth = 14;
boss_wall   = 2;         // boss wall around pilot  -> OD = pilot_d + 2*boss_wall
boss_c      = 3.5;       // boss centre from outer faces
lid_hole_d  = 3.4;
cs_d        = 6.0;       // countersink top diameter (M3 countersunk head)
lid_wall    = 2;         // lid skirt wall + top plate thickness over the LED arm
lid_boss_od = 7.4;       // lid screw tube OD inside the arm cavity (>= 7)
// engraving
txt         = "Fresh Projects";
txt_font    = "Liberation Sans:style=Bold";  // falls back to default font
txt_size    = 10;
txt_depth   = 0.7;
// feet
feet_recess = true;
foot_d      = 8;         // stick-on rubber foot (bridge <= 8 mm)
foot_depth  = 0.8;
foot_off    = 10;

// ------------------------------- derived -------------------------------------
strip_len   = led_count*led_pitch + strip_slack;          // 165
led_span    = led_count*led_pitch;                        // 160
window_len  = led_span + window_margin;                   // 162
diff_len    = window_len + 2*diff_lip;                    // 166
diff_h      = window_h + 2*diff_lip;                      // 16
pocket_t    = diff_t + 2*fit_clr;
pocket_len  = diff_len + 2*fit_clr;
boss_od     = pilot_d + 2*boss_wall;                      // 6.5
boss_reach  = boss_c + boss_od/2;                         // 6.75
L           = pocket_len + 2*(boss_reach + 0.5);          // body length
strip_z0    = floor_t + strip_lift;
zw0         = strip_z0 - (window_h - strip_w)/2;          // window bottom
zw1         = zw0 + window_h;                             // window top
zd          = zw0 - diff_lip;                             // diffuser seat
diff_top    = zd + diff_h;
Ht          = diff_top + tube_top_margin;                 // tube arm height
Hb          = floor_t + bay_h;                            // bay height
y_pocket1   = wall + pocket_t;
y_teeth1    = y_pocket1 + led_gap;
y_strip0    = y_teeth1 + fit_clr;
y_chan1     = y_strip0 + strip_t + fit_clr;               // channel back
y_bay0      = y_chan1 + wall;                             // partition = wall
tube_d      = y_bay0;                                     // depth of the arm
xb0         = wall + usb_gap;                             // board left edge
xb1         = xb0 + board_l;
yf          = y_bay0 + wire_gap + board_clr;              // board front edge
yb          = yf + board_w;                               // board back edge
D           = yb + board_clr + post_t + 0.3 + boss_reach; // total depth
cx          = xb1 + board_clr + 2 + cap_gap;              // cradle start
cx_end      = cx + 6 + cap_d + 0.6;
Lb          = cx_end + 0.5 + wall;                        // bulge length
zb_bot      = floor_t + pin_h;                            // board underside
zb_top      = zb_bot + pcb_t;
xp0         = (L - pocket_len)/2;
xw0         = (L - window_len)/2;
sx0         = (L - strip_len)/2;                          // strip start
slot_x      = sx0 + 1;
function xk(k) = sx0 + strip_slack/2 + k*led_pitch;       // boundary between LEDs
plate_w     = L;
plate_d     = 2*D + diff_h + 18;

echo(str("BODY   L x D x H = ", L, " x ", D, " x ", Hb, " (bay, bulge Lb=", Lb,
         ", depth ", D, ");  tube arm ", L, " x ", tube_d, " x ", Ht));
echo(str("LID    L x D x t = ", L, " x ", D, " x ", lid_t, " plate (", Hb+lid_t-Ht,
         " slab over tube arm); top plane z = ", Hb+lid_t));
echo(str("DIFFUSER L x H x t = ", diff_len, " x ", diff_h, " x ", diff_t));
echo(str("ASSEMBLED height = ", Hb + lid_t, "  window z = ", zw0, "..", zw1));
echo(str("all_print plate  = ", plate_w, " x ", plate_d));
echo(str("strip y = ", y_strip0, "..", y_strip0+strip_t, "  board y = ", yf, "..", yb));
if (zd < floor_t) echo("WARNING: diffuser seat below floor");

// ------------------------------- helpers -------------------------------------
module box(x0, y0, z0, x1, y1, z1) {      // cube from two corners
    translate([x0,y0,z0]) cube([x1-x0, y1-y0, z1-z0]);
}
// L-shaped outline (convex corners rounded, concave junction sharp)
module outline2d() {
    offset(r=corner_r) offset(delta=-corner_r) union() {
        square([L, tube_d]);
        translate([0, y_chan1]) square([Lb, D-y_chan1]);
    }
}
// screws: front-left, right end of arm, bay back-left, bay back-right
function screw_pts() = [[boss_c, boss_c, Ht], [L-boss_c, tube_d/2, Ht],
                        [boss_c, D-boss_c, Hb], [Lb-boss_c, D-boss_c, Hb]];

// ------------------------------- BODY ----------------------------------------
module usb_cut() {
    zc = zb_top + usb_cz;                           // connector centre
    z0 = zc - usb_h/2;
    yc = yf + board_w/2;
    translate([-1, yc, 0]) rotate([90,0,90]) linear_extrude(wall+2)
        polygon([[-usb_w/2, z0], [usb_w/2, z0],
                 [usb_w/2, z0+usb_h-usb_chamfer],
                 [usb_w/2-usb_chamfer, z0+usb_h],
                 [-usb_w/2+usb_chamfer, z0+usb_h],
                 [-usb_w/2, z0+usb_h-usb_chamfer]]);
}

module body_outer() {
    linear_extrude(Ht) outline2d();
    intersection() {
        linear_extrude(Hb) outline2d();
        translate([-1, y_chan1, 0]) cube([Lb+1, D, Hb]);
    }
}

module body() {
    difference() {
        union() {
            difference() {
                body_outer();
                // diffuser pocket (open top), seat at zd
                box(xp0, wall, zd, xp0+pocket_len, y_pocket1, Hb+1);
                // LED channel (open top), strip seat at strip_z0
                box(wall, y_pocket1-0.01, strip_z0, L-wall, y_chan1, Hb+1);
                // electronics bay
                box(wall, y_bay0, floor_t, Lb-wall, D-wall, Hb+1);
                // front light window notch (open top)
                box(xw0, -1, zw0, xw0+window_len, wall+0.01, Hb+1);
            }
            // keeper teeth: between LEDs, hold diffuser, keep LED gap
            for (k=[0:tooth_every:led_count])
                box(xk(k)-tooth_w/2, y_pocket1, strip_z0-0.01,
                    xk(k)+tooth_w/2, y_teeth1, strip_z0+tooth_h);
            // corner bosses
            for (p = screw_pts()) translate([p[0],p[1],0])
                cylinder(d=boss_od, h=p[2], $fn=48);
            // board rails at both short ends (board rests on these)
            box(wall, yf-board_clr, floor_t-0.01, xb0+rail_w, yb+board_clr, zb_bot);
            box(xb1-rail_w, yf-board_clr, floor_t-0.01, xb1+board_clr+2, yb+board_clr, zb_bot);
            // right stop (behind board end)
            box(xb1+board_clr, yf-board_clr, floor_t-0.01, xb1+board_clr+2, yb+board_clr, zb_top+2);
            // corner stops (against board front/back edges)
            for (xs=[xb0, xb1-post_len]) {
                box(xs, yf-board_clr-post_t, floor_t-0.01, xs+post_len, yf-board_clr, zb_top+2);
                box(xs, yb+board_clr, floor_t-0.01, xs+post_len, yb+board_clr+post_t, zb_top+2);
            }
            // capacitor cradle (two blocks, cap stands upright between them)
            box(cx, yf, floor_t-0.01, cx+3, yf+8, floor_t+cradle_h);
            box(cx+3+cap_d+0.6, yf, floor_t-0.01, cx_end, yf+8, floor_t+cradle_h);
        }
        // pilot holes
        for (p = screw_pts()) translate([p[0],p[1],p[2]-pilot_depth])
            cylinder(d=pilot_d, h=pilot_depth+1, $fn=24);
        // USB cutout
        usb_cut();
        // wire pass-through, open to the top (no bridge)
        box(slot_x, y_chan1-0.01, strip_z0, slot_x+wire_slot_w, y_bay0+0.01, Hb+1);
        // feet recesses
        if (feet_recess)
            for (p=[[foot_off, D-foot_off], [Lb-foot_off, D-foot_off],
                    [foot_off, tube_d/2], [L-foot_off, tube_d/2]])
                translate([p[0],p[1],-0.01]) cylinder(d=foot_d, h=foot_depth+0.01);
    }
}

// ------------------------------- LID -----------------------------------------
module lid_screw_hole() {            // through hole + countersink at the top
    zt = Hb + lid_t;
    translate([0,0,Ht-1]) cylinder(d=lid_hole_d, h=zt-Ht+2, $fn=32);
    translate([0,0,zt-(cs_d-lid_hole_d)/2])
        cylinder(d1=lid_hole_d, d2=cs_d, h=(cs_d-lid_hole_d)/2+0.001, $fn=32);
}

// 2D footprint of the lid section over the LED arm (clears the taller bay wall)
module arm2d() {
    intersection() {
        outline2d();
        union() {
            square([L, y_chan1-fit_clr]);
            translate([Lb+fit_clr, 0]) square([L, tube_d]);
        }
    }
}

// Lid in ASSEMBLY orientation (absolute z). Top plane = Hb+lid_t for the whole
// lid. Bay: flat plate lid_t thick. LED arm: HOLLOW section from Ht up to the
// top plane: top plate lid_wall, perimeter skirt lid_wall, open underside.
module lid_asm() {
    ztop = Hb + lid_t;
    difference() {
        union() {
            difference() {
                union() {
                    translate([0,0,Hb]) linear_extrude(lid_t) outline2d();
                    translate([0,0,Ht]) linear_extrude(ztop-Ht) arm2d();
                }
                // hollow underside of the arm section
                translate([0,0,Ht-0.01]) linear_extrude(ztop-lid_wall-Ht+0.01)
                    offset(delta=-lid_wall) arm2d();
            }
            // screw tubes of the two arm screws (inside the cavity)
            intersection() {
                translate([0,0,Ht]) linear_extrude(ztop-Ht) outline2d();
                for (p = screw_pts()) if (p[2] == Ht)
                    translate([p[0],p[1],Ht]) cylinder(d=lid_boss_od, h=ztop-Ht, $fn=48);
            }
            // front plug closes the top of the light window (retains diffuser)
            translate([xw0+fit_clr, 0, zw1])
                cube([window_len-2*fit_clr, wall, Ht-zw1+0.01]);
        }
        for (p = screw_pts()) translate([p[0],p[1],0]) lid_screw_hole();
        // engraved text on the bay plate (reads correctly from above)
        translate([Lb/2, (y_chan1+D)/2, ztop-txt_depth]) linear_extrude(txt_depth+0.5)
            resize([Lb-30, 0], auto=true)
                text(txt, size=txt_size, font=txt_font, halign="center", valign="center");
    }
}

// Lid in PRINT orientation: top face down on the bed, walls up
module lid() {
    translate([0, D, Hb+lid_t]) rotate([180,0,0]) lid_asm();
}

// ------------------------------- DIFFUSER ------------------------------------
// local frame: x length, y thickness, z height (assembly orientation)
module diffuser_asm() { cube([diff_len, diff_t, diff_h]); }
module diffuser() {            // print orientation: flat on large face
    translate([0, diff_h, 0]) rotate([90,0,0]) diffuser_asm();
}
module diffuser_placed() {
    translate([(L-diff_len)/2, wall+fit_clr, zd]) diffuser_asm();
}

// ------------------------------- GHOSTS --------------------------------------
module ghost_board() {
    color("green", 0.5) translate([xb0, yf, zb_bot]) cube([board_l, board_w, pcb_t]);
    color("gray", 0.6) translate([xb0+8, yf+3, zb_top]) cube([board_l-14, board_w-6, 3]);
    color("silver", 0.8) translate([xb0-1, yf+board_w/2-4, zb_top]) cube([6, 8, 3]);
    color("black", 0.6) for (yy=[yf+1, yb-3.5]) translate([xb0+4, yy, zb_bot-pin_h])
        cube([board_l-8, 2.5, pin_h]);
}
module ghost_strip() {
    color("white", 0.7) translate([sx0, y_strip0, strip_z0]) cube([strip_len, strip_t, strip_w]);
    color("yellow", 0.9) for (i=[0:led_count-1])
        translate([xk(i)+led_pitch/2-2.5, y_strip0-0.3, strip_z0 + strip_w/2 - 2.5])
            cube([5, 0.4, 5]);
}
module ghost_cap() {
    color("royalblue", 0.7) translate([cx+3+(cap_d+0.6)/2, yf+4, floor_t]) cylinder(d=cap_d, h=cap_h);
}

// ------------------------------- OUTPUT --------------------------------------
module assembly() {
    color("dimgray") body();
    color("white") diffuser_placed();
    color("darkgray") translate([0,0,lid_lift]) lid_asm();
    if (show_ghosts) { ghost_board(); ghost_strip(); ghost_cap(); }
}

module all_print() {
    body();
    translate([0, D+6, 0]) lid();
    translate([(L-diff_len)/2, 2*D+12, 0]) diffuser();
}

if      (part == "body")     body();
else if (part == "lid")      lid();
else if (part == "diffuser") diffuser();
else if (part == "assembly") assembly();
else                         all_print();
