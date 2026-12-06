# P1-zender: schema en print (KiCad 10)

Open `p1_zender.kicad_pro` in KiCad 10. De eigen symbolen (XIAO ESP32S3, E07-M1101D-SMA) en
footprints staan in `p1_zender.kicad_sym` en `p1_zender.pretty`; de bibliotheektabellen in deze map
verwijzen daar al naar.

- Print 59 × 31,5 mm, 2 lagen, alles through-hole, GND-vlak op beide lagen.
- Drie bevestigingsgaten M3 (3,2 mm), 3,5 mm uit de hoeken: linksonder, rechtsboven en rechtsonder
  (52 × 24,5 mm hart-op-hart). Linksboven past er geen: daar zit de RJ12-bus; de bovenrand
  is bezet door de USB-C van de XIAO en de header van de CC1101. Daarom is de print rechts
  breder gemaakt.
- DRC: 0 fouten, 0 onverbonden, schema en print gelijk (KiCad 10.0.8).
- Gerbers v1: `gerber/` en ingepakt in `p1_zender_gerbers_v1.zip` (koper, soldeermasker en opdruk
  van beide zijden, printrand, boorbestanden PTH en NPTH apart). Upload de zip bij de printfabrikant.

## Onderdelen

| Ref | Waarde | Opmerking |
|---|---|---|
| U1 | Seeed XIAO ESP32S3 | op pin-headers in een 2×7 bus-header |
| U2 | Ebyte E07-M1101D-SMA | CC1101 433 MHz, in een 2×4 bus-header; ligt boven R3 en de sporen |
| J1 | RJ12 6P6C printbus (AliExpress 1005012101397189), eigen footprint `RJ12_6P6C_P1` (nagemeten) | P1-poort, opening aan de linkerrand |
| Q1 | BS170 (TO-92) | niveauomzetter P1-data, zoals in de hoofd-README |
| R1 | 1 kΩ | pull-up P1-data naar 5 V |
| R2 | 10 kΩ | pull-up GPIO1 naar 3V3 |
| R3 | 330 Ω, staand | led |
| D2 | led 3 mm | status-led |
| SW1 | drukknop 6 × 6 mm | knop "0" (testmodus / onderhouds-AP / WiFi wissen) |
| H1–H3 | M3-gat 3,2 mm | geen koper |

## Voeding

Altijd via de USB-C van de XIAO. De 5V-pin van de XIAO voedt Data Request (P1-pin 2) en R1.
P1-pin 1 (+5 V van de meter) en pin 6 (power-GND) zijn niet aangesloten; pin 3 (data-GND) is de massa.

## Pinnen (XIAO ESP32S3)

| XIAO | GPIO | Functie |
|---|---|---|
| D0 | 1 | P1-data (RX), via BS170: "RX inverteren" **uit** |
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

Eigen footprint `RJ12_6P6C_P1`, naar de gemeten bus:

- behuizing 12,8 mm diep × 12 mm breed, opening aan de linkerrand van de print;
- signaalpinnen zoals de Amphenol 54601 (klopt met de achterkant van de bus): 2 rijen, 2,54 mm
  tussen de rijen, 1,27 mm verspringing, gat 0,76 mm;
- 2 plastic pennen van 2 mm: gaten van 2,1 mm (zonder koper, 0,1 mm speling), midden op de zijwanden (14 mm buitenmaat
  over de pennen, dus 12 mm hart-op-hart), 5,8 mm achter de voorkant.

## Montage

- **XIAO op pin-headers in een bus-header**, niet plat op de print solderen: de onderkant van de
  XIAO heeft pads (batterij, JTAG) en onder de XIAO lopen sporen.
- **CC1101-module in een 2×4 bus-header** (± 8,5 mm hoog), componentzijde boven, pin 1 (vierkante
  pad) rechtsboven, SMA aan de onderkant over de printrand.
- RJ12-pinnen: pin 2 Data Request, 3 Data GND, 5 Data (zoals in de hoofd-README). Gebruik een
  rechte (1-op-1) kabel.

## Firmware

De firmware is aangepast aan deze print: `main/radio_config.h` (SCK 8, MOSI 7, MISO 9, CSN 44),
menuconfig-standaarden led GPIO43 en knop GPIO6, P1-RX GPIO1, en `sdkconfig.defaults` op esp32s3
met 8 MB flash. Eenmalig `idf.py set-target esp32s3` en via USB flashen (zie de hoofd-README).
