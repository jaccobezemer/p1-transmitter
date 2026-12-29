// Copyright Jacco Bezemer 2026. SPDX-License-Identifier: CERN-OHL-W-2.0 (zie hardware/LICENSE)
// Bron: https://github.com/jaccobezemer/p1-transmitter

// Behuizing voor de P1 Transmitter (print v1, 57,5 x 31,5 mm). Maten in mm.
// Onderbak + deksel (klikt vast) + los knopje. Printbaar zonder support.
//
// x en y zoals de print van boven gezien (oorsprong linksonder), z = 0 is de onderkant van de bak.
// Kies met "part" wat je ziet; export zie README.md.

part = "samen"; // [samen, open, achterkant, onderbak, deksel, knop, controle_bak, controle_deksel, controle_sluiting]

/* [Gemeten vanaf de ONDERKANT van de print] */
rj_top    = 16.0;    // bovenkant RJ12-bus (hoogste punt)
usb_onder = 5.0;     // onderkant USB-C-bus
usb_boven = 8.5;     // bovenkant USB-C-bus (hoogste punt van de XIAO)
sma_hart  = 6.0;     // hart van de SMA-connector
knop_top  = 5.8;     // bovenkant van het drukstiftje van SW1

/* [Behuizing] */
wand      = 2.6;
vloer     = 2.0;
dak       = 2.0;
speling   = 0.5;     // tussen print en wand
poot      = 3.5;     // ruimte onder de print voor soldeerpunten en de koppen van de ophangschroeven
lucht     = 0.6;     // tussen RJ12-bus en deksel
schroef   = 2.2;     // voorboorgat voor zelftappende M2,6
pas       = 0.15;    // passing tussen bak en deksel, per kant

/* [Openingen] */
usb_b     = 13;      // breed genoeg voor de kunststof stekkerbehuizing
usb_h     = 7.5;
sma_d     = 10.5;    // de moer van de antenne past erdoor
led_d     = 3.0;
knop_d    = 4.0;
kop_d     = 8;       // ophanggat: schroefkop
hals_d    = 4.2;     // ophanggat: schroefdraad

/* [Hidden] */
$fn = 48;
pcb = [57.5, 31.5];
pcb_t = 1.6;
// hoogtes vanaf de bovenkant van de print
rj_h  = rj_top - pcb_t;
knop_h = knop_top - pcb_t;
sma_z = sma_hart - pcb_t;            // hier zit ook de naad
usb_z = (usb_onder + usb_boven)/2 - pcb_t;
cc_z  = sma_z - 0.8;                 // onderkant CC1101-module (tekening Ebyte)
xiao_z = usb_onder - pcb_t - 1.2;    // onderkant XIAO-bordje, ongeveer
binnen_h = rj_h + lucht;
pz   = vloer + poot + pcb_t;         // bovenkant print
naad = pz + sma_z;
top  = pz + binnen_h + dak;          // bovenkant deksel
lip  = 3.0;  lip_t = 1.2;            // lip van de bak valt in het deksel
gaten = [[3, 3], [54.5, 3], [54.5, 28.5], [3, 28.5]];
rj_y  = 15.75;  rj_b = 12;  rj_l = 12.8;
usb_x = 25.3;
sma_x = 44.0;
sw    = [22.2, 5.85];
led   = [31.0, 4.5];
flens = 1.5;
hang  = [[25.3, 20.75], [50.3, 20.75]];   // kopgat; hier zitten geen soldeerpennen boven
buis_z = pz + knop_h + 0.2 + flens + 1.0;   // onderkant van de knopbuis (1 mm slag)

module vlak(uit) {                   // printomtrek + speling + uit
    a = speling + uit;
    translate([-a, -a]) offset(1.5 + uit) offset(-1.5 - uit) square([pcb[0] + 2*a, pcb[1] + 2*a]);
}

// klikrandjes op de lip; niet bij de openingen
module klik(r) {
    o = speling + lip_t - 0.15;
    for (p = [[8, -o, 12, 0], [28, -o, 8, 0], [8, pcb[1] + o, 12, 0], [46, pcb[1] + o, 12, 0],
              [pcb[0] + o, 14, 12, 90]])
        translate([p[0], p[1], naad + 1.6]) rotate([0, 0, p[3]]) rotate([0, 90, 0])
            cylinder(r = r, h = p[2], center = true, $fn = 24);
}

module openingen() {
    // RJ12 links, buitenkant afgeschuind zodat je bij het klipje kunt
    translate([-10, rj_y - rj_b/2 - 0.4, pz - 0.3]) cube([10.2, rj_b + 0.8, rj_h + 0.8]);
    hull() {
        translate([-speling - wand - 0.01, rj_y - rj_b/2 - 1.9, pz - 1.8]) cube([0.01, rj_b + 3.8, rj_h + 2.8]);
        translate([-speling - wand + 1.5, rj_y - rj_b/2 - 0.4, pz - 0.3]) cube([0.01, rj_b + 0.8, rj_h + 0.8]);
    }
    // USB-C boven
    translate([usb_x, pcb[1] + 6, pz + usb_z]) rotate([90, 0, 0]) linear_extrude(6)
        offset(2) square([usb_b - 4, usb_h - 4], center = true);
    // SMA onder
    translate([sma_x, 0.3, pz + sma_z]) rotate([90, 0, 0]) cylinder(d = sma_d, h = 10);
}

module onderbak() {
    difference() {
        union() {
            difference() {
                union() {
                    linear_extrude(naad) vlak(wand);
                    linear_extrude(naad + lip) vlak(lip_t);
                    klik(0.55);
                }
                translate([0, 0, vloer]) linear_extrude(100) vlak(0);
            }
            for (g = gaten) translate([g[0], g[1], 1]) cylinder(d = 5.2, h = vloer + poot - 1);
        }
        for (g = gaten) translate([g[0], g[1], 0.8]) cylinder(d = schroef, h = 20);
        openingen();
        // ophanggaten, voor montage met de antenne omhoog (y = 0 boven)
        for (h = hang) translate([h[0], h[1], -1]) linear_extrude(vloer + 2) {
            circle(d = kop_d);
            hull() for (s = [0, -6.5]) translate([0, s]) circle(d = hals_d);
        }
    }
}

module deksel() {
    difference() {
        union() {
            difference() {
                translate([0, 0, naad]) linear_extrude(top - naad) vlak(wand);
                translate([0, 0, naad - 1]) linear_extrude(pz + binnen_h - naad + 1) vlak(0);
                translate([0, 0, naad - 1]) linear_extrude(lip + 1.2) vlak(lip_t + pas);
                klik(0.65);
            }
            // buis voor de knop en lichtschacht voor de led
            translate([sw[0], sw[1], buis_z]) cylinder(d = knop_d + 2.5, h = top - buis_z - 0.5);
            translate([led[0], led[1], pz + 2.5]) cylinder(d = led_d + 2.6, h = top - pz - 3);
        }
        translate([sw[0], sw[1], 0]) cylinder(d = knop_d + 0.5, h = 100);
        translate([led[0], led[1], 0]) cylinder(d = led_d, h = 100);
        openingen();
        // opschrift, leesbaar met de antenne omhoog
        for (r = [["P1", 9, 15], ["Transmitter", 6, 25]])
            translate([pcb[0]/2, r[2], top - 0.4]) rotate([0, 0, 180]) linear_extrude(1)
                text(r[0], size = r[1], halign = "center", valign = "center", font = "Liberation Sans:style=Bold");
        // inkeping om het deksel open te wippen
        translate([pcb[0] + speling + wand - 0.8, 23.5, naad - 0.01]) cube([3, 6, 1.2]);
    }
}

// Los knopje: van binnenuit in het deksel steken, het flensje houdt hem binnen.
knop_l = top + 1 - (pz + knop_h + 0.2);
module knop() {
    cylinder(d = knop_d + 2, h = flens);
    cylinder(d = knop_d, h = knop_l - 0.5);
    translate([0, 0, knop_l - 0.5]) cylinder(d1 = knop_d, d2 = knop_d - 1, h = 0.5);
}
module knop_op_plaats() translate([sw[0], sw[1], pz + knop_h + 0.2]) knop();

// Print met onderdelen (vereenvoudigd), voor beeld en botsingscontrole
module print_() {
    color("green") difference() {
        translate([0, 0, pz - pcb_t]) cube([pcb[0], pcb[1], pcb_t]);
        for (g = gaten) translate([g[0], g[1], 0]) cylinder(d = 2.9, h = 50);
    }
    color("silver") for (g = gaten) translate([g[0], g[1], pz]) cylinder(d = 4, h = 2);      // schroefkoppen
    color("dimgray") translate([0.23, rj_y - rj_b/2, pz]) cube([rj_l, rj_b, rj_h]);           // RJ12
    color("dimgray") translate([16.4, 10, pz]) cube([17.8, 21, xiao_z]);                      // pinstrips XIAO
    color("darkgreen") translate([16.4, 10, pz + xiao_z]) cube([17.8, 21, 1.2]);              // XIAO
    color("silver") translate([usb_x - 4.5, 24.5, pz + usb_onder - pcb_t]) cube([9, 7.85, usb_boven - usb_onder]); // USB-C
    color("dimgray") translate([39.1, 25.9, pz]) cube([10.2, 5.1, cc_z]);                     // pinstrip CC1101
    color("royalblue") translate([36.5, 1, pz + cc_z]) cube([15, 30, 4]);                     // CC1101
    color("gold") translate([sma_x, 1, pz + sma_z]) rotate([90, 0, 0]) cylinder(d = 6.35, h = 9.6);
    color("gold") translate([sma_x - 3.1, 0.5, pz + sma_z - 3.1]) cube([6.2, 0.5, 6.2]);
    color("black") translate([19.2, 2.85, pz]) cube([6, 6, 3.5]);                             // SW1
    color("red") translate([sw[0], sw[1], pz]) cylinder(d = 3.5, h = knop_h);
    color("white") translate([led[0] - 1, led[1] - 0.6, pz]) cube([2, 1.2, 0.8]);
}

if (part == "onderbak") onderbak();
else if (part == "deksel") translate([0, pcb[1], top]) rotate([180, 0, 0]) deksel();
else if (part == "knop") knop();
else if (part == "achterkant") { color("gainsboro") { onderbak(); deksel(); } print_(); }
else if (part == "open") {
    color("gainsboro") onderbak(); print_();
    translate([0, 0, 25]) { color("gainsboro") deksel(); color("orange") knop_op_plaats(); }
}
else if (part == "controle_bak") intersection() { onderbak(); translate([0, 0, 0.01]) print_(); }
else if (part == "controle_deksel") intersection() { union() { deksel(); knop_op_plaats(); } print_(); }
else if (part == "controle_sluiting") intersection() { onderbak(); translate([0, 0, 0.01]) deksel(); }
else { color("gainsboro") onderbak(); print_(); color("white", 0.5) deksel(); color("orange") knop_op_plaats(); }
