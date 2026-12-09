// Waveshare ESP32-S3-Touch-LCD-4.3 surface mount enclosure for a flush box Ø60 (Simet S60D / S60DF).
// Landscape. Two parts: front shell (glass pocket + window) and back plate (box screw slots, wire pocket, PCB posts).
// Mounting: 1) screw back plate to the box (arc slots allow levelling ±slot_deg),
//           2) plug wires into the PH2.0 headers, 3) put the module face down into the shell,
//           4) push the shell over the plate and fix it with the side screws.
//           Plate posts press on the module's M2.5 standoffs, pins locate them.
// Module dimensions come from Waveshare's STEP (ESP32-S3-Touch-LCD-4in3_3D_Drawing.zip).
// STEP frame: x along the long edge, y along the short edge, z = 0 at the LCD back, glass front at +z.
// Enclosure frame: glass centre at x=y=0, z=0 at the shell front, viewed from the BACK.
//   x right (USB-C wall), y up (back plate side screw wall), -y = BOOT/RESET + TF wall.
// Part to render: "shell", "back", "both" (exploded) or "section".
part = "both";

// ---- module, STEP frame (mm) ----
glass_x    = [-53.00, 53.10];   // cover glass outline
glass_y    = [-36.39, 31.53];
glass_top  = 4.80;              // glass front face z
va_w       = 95.54;             // viewing area (black print opening), centred at STEP x=y=0
va_h       = 54.36;
pcb_back   = -3.70;             // component side of the PCB
standoff_x = [-48.95, 49.05];   // SMT standoffs M2.5 x 4 (internal thread)
standoff_y = [-32.47, 27.53];
standoff_z = -7.70;             // standoff end face
standoff_d = 5.5;
usb_y      = [[-6.20, 3.39], [13.77, 23.35]];   // two USB-C on +x edge
usb_z      = [-7.00, -2.84];
btn_x      = [-6.50, 4.72];     // BOOT, RESET, side-actuated on +y edge
btn_z      = -5.50;
sd_x       = [-36.81, -20.70];  // TF socket, card enters from +y edge
sd_z       = [-4.90, -3.70];
ph_x       = [-52.42, -42.85];  // PH2.0 headers (vertical) + battery PH2.0, -x edge
ph_y       = [-21.65, 19.13];
ph_z       = -12.10;            // top of vertical PH2.0 headers

// ---- enclosure (mm) ----
clr        = 0.3;      // fit clearance around glass
front_t    = 2;        // bezel in front of glass
win_clr    = 0.2;      // window grows this much per side over the viewing area
win_chamfer = 1;       // outer window chamfer
wall       = 6;        // side wall (takes the side screws)
back_t     = 6;        // back plate thickness
gap        = 4.5;      // standoff end to back plate front (post height, box screw heads, PH2.0 wire bend)
corner_r   = 4;
screw_d    = 2.6;      // M3 self-tapping pilot in plate edge
screw_cl   = 3.4;      // M3 clearance in shell wall
head_d     = 5.6;      // M3 head counterbore in shell wall (< back_t, else it grazes the back edge)
head_depth = 2.5;
side_screws = [[[1, 0], 12], [[0, 1], -20], [[0, -1], 20]];   // [wall direction, offset along the wall]
post_d     = 5;
post_press = 0.2;      // posts reach this far past the nominal standoff face (clamping)
pin_d      = 1.9;      // locating pin into the M2.5 standoff thread
pin_h      = 1.5;
usb_open   = [12.5, 7];    // USB-C service openings (plug overmould), w x h
btn_hole_d = 2;            // needle holes for BOOT/RESET
sd_slot    = true;         // TF card slot in -y wall (push-push needs a thin tool)

// ---- flush box ----
box_pitch  = 60;       // screw circle of the Ø60 box
slot_w     = 4.6;      // M4 / M3.5 box screws
slot_deg   = 8;        // arc slot half-angle: rotation / levelling range
cable_d    = 36;       // central cable passage
wire_pocket = [-41, 21, -23];      // plate cut over PH2.0 plugs: x max, y max, y min (open to -x edge)
wire_channel = [11, 21];           // y band of channel from the pocket to the cable passage

// ---- derived ----
gcx     = (glass_x[0] + glass_x[1]) / 2;
gcy     = (glass_y[0] + glass_y[1]) / 2;
glass_w = glass_x[1] - glass_x[0];
glass_h = glass_y[1] - glass_y[0];
// STEP point -> enclosure point (180° about x: y and z flip)
function ex(x) = x - gcx;
function ey(y) = -(y - gcy);
function ez(z) = front_t + glass_top - z;

cav_w   = glass_w + 2*clr;
cav_h   = glass_h + 2*clr;
outer_w = cav_w + 2*wall;
outer_h = cav_h + 2*wall;
plate_z = ez(standoff_z) + gap;      // back plate front face
shell_h = plate_z + back_t;
plate_w = cav_w - 0.4;
plate_h = cav_h - 0.4;
screw_z = shell_h - back_t/2;
post_h  = gap + post_press;

$fa = 1; $fs = 0.4;
eps = 0.01;

assert(ez(ph_z) < shell_h, "PH2.0 headers stick out of the back");
assert(box_pitch/2 + slot_w/2 < plate_h/2, "box slots outside the plate");
echo(outer = [outer_w, outer_h, shell_h], plate_front_z = plate_z, ph_top_z = ez(ph_z));

module rsq(w, h, r) {
    offset(r = r) offset(delta = -r) square([w, h], center = true);
}

// box (min,max) in enclosure frame from STEP ranges
module ebox(xr, yr, zr) {
    x0 = min(ex(xr[0]), ex(xr[1])); x1 = max(ex(xr[0]), ex(xr[1]));
    y0 = min(ey(yr[0]), ey(yr[1])); y1 = max(ey(yr[0]), ey(yr[1]));
    z0 = min(ez(zr[0]), ez(zr[1])); z1 = max(ez(zr[0]), ez(zr[1]));
    translate([x0, y0, z0]) cube([x1 - x0, y1 - y0, z1 - z0]);
}

module side_screw_axis(s, z) {
    d = s[0];
    // x-walls: offset along y, y-walls: offset along x; local +z points out through the wall
    translate(d[0] != 0 ? [0, s[1], z] : [s[1], 0, z]) rotate([0, 0, atan2(d[1], d[0])]) rotate([0, 90, 0])
        children();
}

module shell() {
    difference() {
        linear_extrude(shell_h) rsq(outer_w, outer_h, corner_r);
        // module + back plate cavity
        translate([0, 0, front_t]) linear_extrude(shell_h) rsq(cav_w, cav_h, 1);
        // display window with outer chamfer
        translate([ex(0), ey(0), 0]) {
            translate([0, 0, -eps]) linear_extrude(front_t + 2*eps)
                square([va_w + 2*win_clr, va_h + 2*win_clr], center = true);
            translate([0, 0, -eps]) linear_extrude(win_chamfer + eps,
                    scale = [(va_w + 2*win_clr) / (va_w + 2*win_clr + 2*win_chamfer),
                             (va_h + 2*win_clr) / (va_h + 2*win_clr + 2*win_chamfer)])
                square([va_w + 2*win_clr + 2*win_chamfer, va_h + 2*win_clr + 2*win_chamfer], center = true);
        }
        // side screws into the back plate edge
        for (s = side_screws) side_screw_axis(s, screw_z) {
            dist = s[0][0] != 0 ? cav_w/2 : cav_h/2;
            od   = s[0][0] != 0 ? outer_w/2 : outer_h/2;
            translate([0, 0, dist - 1]) cylinder(d = screw_cl, h = wall + 2);
            translate([0, 0, od - head_depth]) cylinder(d = head_d, h = head_depth + 1);
        }
        // USB-C service openings, +x wall
        for (u = usb_y)
            translate([cav_w/2 + wall/2, ey((u[0] + u[1])/2), ez((usb_z[0] + usb_z[1])/2)])
                cube([wall + 2, usb_open[0], usb_open[1]], center = true);
        // BOOT / RESET needle holes, -y wall, countersunk outside
        for (x = btn_x)
            translate([ex(x), -outer_h/2, ez(btn_z)]) rotate([-90, 0, 0]) {
                translate([0, 0, -eps]) cylinder(d = btn_hole_d, h = wall + 2*eps);
                translate([0, 0, -eps]) cylinder(d1 = btn_hole_d + 2, d2 = btn_hole_d, h = 1 + eps);
            }
        // TF card slot, -y wall
        if (sd_slot)
            translate([ex((sd_x[0] + sd_x[1])/2), -cav_h/2 - wall/2, ez((sd_z[0] + sd_z[1])/2)])
                cube([sd_x[1] - sd_x[0] - 3, wall + 2, 2.4], center = true);
    }
}

module back_plate() {
    difference() {
        union() {
            linear_extrude(back_t) rsq(plate_w, plate_h, 1);
            // posts pressing on the module standoffs, with locating pins
            for (x = standoff_x, y = standoff_y)
                translate([ex(x), ey(y), back_t]) {
                    cylinder(d = post_d, h = post_h);
                    cylinder(d = pin_d, h = post_h + pin_h);
                }
        }
        // central cable passage
        translate([0, 0, -eps]) cylinder(d = cable_d, h = back_t + 2*eps);
        // PH2.0 plug pocket, open to the -x edge, and channel to the cable passage
        translate([-plate_w/2 - 1, wire_pocket[2], -eps])
            cube([wire_pocket[0] + plate_w/2 + 1, wire_pocket[1] - wire_pocket[2], back_t + 2*eps]);
        translate([wire_pocket[0] - eps, wire_channel[0], -eps])
            cube([-wire_pocket[0], wire_channel[1] - wire_channel[0], back_t + 2*eps]);
        // arc slots for the box screws at 0/90/180/270°, any box orientation, ±slot_deg levelling
        for (a = [0, 90, 180, 270])
            translate([0, 0, -eps]) linear_extrude(back_t + 2*eps)
                for (t = [-slot_deg : 1 : slot_deg - 1]) hull() for (u = [t, t + 1])
                    rotate(a + u) translate([box_pitch/2, 0]) circle(d = slot_w);
        // pilot holes in the plate edge for the side screws
        for (s = side_screws) {
            dist = s[0][0] != 0 ? plate_w/2 : plate_h/2;
            side_screw_axis(s, back_t/2)
                translate([0, 0, dist - 7]) cylinder(d = screw_d, h = 8);
        }
    }
}

module back_plate_placed() {
    // flip so posts point into the shell cavity
    translate([0, 0, shell_h]) mirror([0, 0, 1]) back_plate();
}

if (part == "shell") shell();
else if (part == "back") back_plate();
else if (part == "section") difference() {
    union() { shell(); color("orange") back_plate_placed(); }
    translate([-100, 0, -1]) cube([200, 100, 100]);   // keep y<0 (buttons, TF, USB-C side)
}
else {
    shell();
    translate([0, 0, shell_h + 15]) mirror([0, 0, 1]) color("orange") back_plate();
}
