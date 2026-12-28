# Behuizing P1 Transmitter (OpenSCAD)

![Behuizing geopend](voorbeeld.png)

Voor print v1 (57,5 × 31,5 mm). Buitenmaat 63,7 × 37,7 × 24,1 mm, zonder antenne.
Nog niet geprint of gepast.

| Bestand | Wat |
|---|---|
| `p1_transmitter_behuizing.scad` | het ontwerp; alle maten staan bovenin |
| `onderbak.stl`, `deksel.stl`, `knop.stl` | printklaar, liggen al goed |
| `voorbeeld.png` | afbeelding |

## Gemeten hoogtes

Gemeten op de gebouwde print, vanaf de **onderkant van de print**. Ze staan bovenin het
`.scad`-bestand; bouw je de modules hoger op (bijvoorbeeld in busstrips), pas ze dan aan.

| Variabele | Maat | Wat |
|---|---|---|
| `rj_top` | 16,0 mm | bovenkant RJ12-bus, het hoogste punt |
| `usb_onder` / `usb_boven` | 5,0 / 8,5 mm | onder- en bovenkant USB-C-bus van de XIAO |
| `sma_hart` | 6,0 mm | hart van de SMA-connector (hier loopt de naad) |
| `knop_top` | 5,8 mm | bovenkant van het drukstiftje van de knop |

## Hoogte van de pootjes

De pootjes onder de print zijn op 28-12-2026 verlaagd van 5,5 naar **3,5 mm**; de behuizing werd
daardoor 24,1 in plaats van 26,1 mm hoog. Blijkt dat te krap (soldeerpunten raken de bodem of de
ophangschroeven raken de print), zet dan in het `.scad`-bestand `poot` terug op 5.5 en exporteer
alleen `onderbak.stl` opnieuw; deksel en knopje blijven gelijk. Met 5,5 mm mag de kop van de
ophangschroeven weer 3 mm dik zijn en kunnen de printschroeven tot 8 mm lang zijn.

## Printen

- Geen support nodig. Laaghoogte 0,2 mm, 3 wandlijnen, 15–20 % vulling.
- PETG heeft de voorkeur: de klikrand is taaier en het kan beter tegen warmte. PLA kan ook.
- Sluit het deksel te strak of te los, verander dan `pas` (nu 0,15 mm per kant).

## Ophangen

Twee schroeven met een kop van hoogstens 7,5 mm, horizontaal 25 mm uit elkaar, met de antenne naar
boven. Laat de onderkant van de kop 2,5 mm uit de muur steken; de kop zelf mag hoogstens 2 mm dik
zijn, anders komt hij te dicht bij de print. Schroef eerst de print in de bak en hang hem daarna op.

## In elkaar zetten

1. Plak de WiFi-antenne van de XIAO aan de binnenkant van het deksel.
2. Laat de print van bovenaf in de bak zakken en schroef hem vast met 4 zelftappende schroeven
   M2,6 × 6 mm. Niet langer: het gat is 6,3 mm diep, gerekend vanaf de bovenkant van de print.
3. Steek het knopje van binnenuit in het deksel, met het flensje naar de print.
4. Druk het deksel vast. Openen: schroevendraaier in de inkeping aan de rechterkant.

## Exporteren

Open het `.scad`-bestand, kies bij `part` voor `onderbak`, `deksel` of `knop`, druk op F6 en
exporteer als STL (F7). De keuzes `controle_…` horen een leeg model te geven: dan raakt niets elkaar.
