# P1 Transmitter: schema en print (KiCad 10)

Open `p1_transmitter.kicad_pro` in KiCad 10. De eigen symbolen (XIAO ESP32S3, E07-M1101D-SMA) en
footprints staan in `p1_transmitter.kicad_sym` en `p1_transmitter.pretty`; de bibliotheektabellen in deze map
verwijzen daar al naar.

- Print 57,5 × 31,5 mm, 2 lagen, GND-vlak op beide lagen. R1–R3 en D2 zijn 0805, Q1 is SOT-23, alles aan de bovenkant;
  de rest is through-hole.
- Vier bevestigingsgaten voor M2,6 (gat 2,9 mm, kop 4,0 mm), 3 mm uit de hoeken: 51,5 × 25,5 mm
  hart-op-hart. Rond elk gat blijft het koper 2,3 mm van het midden, zodat de schroefkop niets raakt.
- De RJ12-bus zit in het midden van de linkerrand; R1 staat erboven, Q1 eronder en R2 tussen het
  gat linksonder en de bus, vóór Q1.
- DRC: 0 fouten, 0 onverbonden, schema en print gelijk (KiCad 10.0.8).
- Gerbers v1: `gerber/` en ingepakt in `p1_zender_gerbers_v1.zip` (koper, soldeermasker en opdruk
  van beide zijden, printrand, boorbestanden PTH en NPTH apart). Geen pastalaag: de vijf SMD-onderdelen
  soldeer je met de hand, een stencil is niet nodig.
  Upload de zip bij de printfabrikant.

## Onderdelen

| Ref | Waarde | Opmerking |
|---|---|---|
| U1 | Seeed XIAO ESP32S3 | op pin-headers in een 2×7 bus-header |
| U2 | Ebyte E07-M1101D-SMA | CC1101 433 MHz, in een 2×4 bus-header; ligt boven R3 en de sporen |
| J1 | RJ12 6P6C printbus (AliExpress 1005012101397189), eigen footprint `RJ12_6P6C_P1` (nagemeten) | P1-poort, opening aan de linkerrand |
| Q1 | BSS138 (SOT-23) | niveauomzetter P1-data; zelfde schakeling als met de BS170 in de hoofd-README |
| R1 | 1 kΩ, 0805 | pull-up P1-data naar 5 V |
| R2 | 10 kΩ, 0805 | pull-up GPIO1 naar 3V3 |
| R3 | 330 Ω, 0805 | led |
| D2 | led 0805 | status-led |
| SW1 | drukknop 6 × 6 mm | knop (onderhouds-AP / WiFi wissen) |
| H1–H4 | gat 2,9 mm voor M2,6 | geen koper |

## Voeding

Altijd via de USB-C van de XIAO. De 5V-pin van de XIAO voedt Data Request (P1-pin 2) en R1.
P1-pin 1 (+5 V van de meter) en pin 6 (power-GND) zijn niet aangesloten; pin 3 (data-GND) is de massa.

## Pinnen (XIAO ESP32S3)

| XIAO | GPIO | Functie |
|---|---|---|
| D0 | 1 | P1-data (RX), via BSS138: "RX inverteren" **uit** |
| D1–D4 | 2–5 | vrij |
| D5 | 6 | knop (naar GND, interne pull-up) |
| D6 | 43 | status-led (actief hoog) |
| D7 | 44 | CC1101 CSN |
| D8 | 7 | CC1101 MOSI |
| D9 | 8 | CC1101 SCK |
| D10 | 9 | CC1101 MISO |

- SPI loopt via de GPIO-matrix, dus de volgorde wijkt af van de XIAO-opdruk (daar D8 = SCK); zo
  lopen de sporen recht naar de module.
- GDO0 en GDO2 van de CC1101 zijn niet aangesloten: de zender pollt (`RADIO_GDO0_GPIO -1`).
- GPIO43 is UART0-TX: de led knippert even tijdens het opstarten.

## RJ12-bus

Eigen footprint `RJ12_6P6C_P1`. De pads en pengaten komen uit de RJ12-footprint van het
EasyEDA-project Smart-DSMR-Splitter, de behuizing is nagemeten:

- signaalpinnen: steek 1,113 mm, rijen 2,226 mm uit elkaar, gat 0,76 mm; pin 1, 3 en 5 in de
  achterste rij, pin 2, 4 en 6 in de voorste rij;
- 2 plastic pennen van 2 mm: gaten van 2,1 mm (zonder koper, 0,1 mm speling), 11,9 mm
  hart-op-hart, 4,77 mm vóór de achterste pinrij;
- behuizing 12,8 mm diep × 12 mm breed, opening aan de linkerrand van de print.

## Montage

- **XIAO op pin-headers in een bus-header**, niet plat op de print solderen: de onderkant van de
  XIAO heeft pads (batterij, JTAG) en onder de XIAO lopen sporen.
- **CC1101-module in een 2×4 bus-header** (± 8,5 mm hoog), componentzijde boven, pin 1 (vierkante
  pad) rechtsboven, SMA aan de onderkant over de printrand.
- RJ12-pinnen: pin 2 Data Request, 3 Data GND, 5 Data (zoals in de hoofd-README). Gebruik een
  rechte (1-op-1) kabel.

## Behuizing

Een printbare behuizing (OpenSCAD en STL) staat in [`behuizing/`](behuizing/README.md).

## Firmware

De firmware is aangepast aan deze print: `main/radio_config.h` (SCK 8, MOSI 7, MISO 9, CSN 44),
menuconfig-standaarden led GPIO43 en knop GPIO6, P1-RX GPIO1, en `sdkconfig.defaults` op esp32s3
met 8 MB flash. Eenmalig `idf.py set-target esp32s3` en via USB flashen (zie de hoofd-README).

## Licentie

Copyright Jacco Bezemer 2026.

This source describes Open Hardware and is licensed under the CERN-OHL-W v2. You may redistribute and
modify this source and make products using it under the terms of the CERN-OHL-W v2
(https://ohwr.org/cern_ohl_w_v2.txt, see [LICENSE](LICENSE)). This source is distributed WITHOUT ANY
EXPRESS OR IMPLIED WARRANTY, INCLUDING OF MERCHANTABILITY, SATISFACTORY QUALITY AND FITNESS FOR A
PARTICULAR PURPOSE. Please see the CERN-OHL-W v2 for applicable conditions.

Source location: https://github.com/jaccobezemer/p1-transmitter
