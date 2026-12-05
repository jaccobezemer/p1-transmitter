# P1-zender (ESP-IDF)

Leest de telegrammen van de P1-poort van de slimme meter. Elk geldig telegram gaat als klein
pakket via de **CC1101-radio** naar de P1-meterbrug (primair), en daarnaast als reserve
**ongewijzigd** als één UDP-pakket naar alle ontvangers die hij via **mDNS** vindt: de
P1-meterbrug bij de omvormer en later bijvoorbeeld de zonneboiler-controller. Je hoeft geen
IP-adressen in te stellen.

```
slimme meter --P1 (RJ12)--> P1-zender (S2 mini) --CC1101 434 MHz (aan/uit)----------> p1-meterbrug
                                                --WiFi: UDP via mDNS óf ESP-NOW------> p1-meterbrug
                                                                                 (UDP: ook zonneboiler e.d.)
```

## Verbindingen kiezen (webpagina)

Op de webpagina (Instellingen) kies je; de standaard komt uit menuconfig (menu "P1-zender"):

- **"CC1101-radio (434 MHz) gebruiken"**: aan of uit. Pinnen en frequentie staan in `main/radio_config.h`.
- **"WiFi-methode naar de ontvangers"**: precies één van
  - **UDP**: het volledige DSMR-telegram, onversleuteld, naar de ontvangers die via mDNS gevonden
    worden. Andere ontvangers (bv. een zonneboiler-controller) kunnen dit ook gebruiken.
  - **ESP-NOW**: hetzelfde versleutelde pakket van 57 bytes als de radio (AES-128-CCM, zelfde
    sleutel), als broadcast. Er is geen router-verkeer, geen IP-adres en geen mDNS nodig.

Kies in de P1-zender en de P1-meterbrug **dezelfde** WiFi-methode.

Gaan radio en ESP-NOW allebei aan, dan verstuurt de zender elk pakket één keer versleuteld over
beide routes. De meterbrug gebruikt het exemplaar dat het eerst binnenkomt en ziet het tweede als
dubbel (zelfde teller), niet als fout. "Gemist" telt alleen pakketten die op **geen enkele** route
binnenkwamen.

ESP-NOW-aandachtspunten:
- ESP-NOW zendt op het WiFi-kanaal van het accesspoint waarmee het apparaat verbonden is. Zender en
  meterbrug moeten dus met **hetzelfde accesspoint** (of in elk geval hetzelfde kanaal) verbonden
  zijn. Bij een mesh met verschillende kanalen per accesspoint werkt het niet betrouwbaar.
- **Zonder WiFi** ("ESP-NOW zonder WiFi-verbinding (vast kanaal)"): het apparaat verbindt met geen
  enkel accesspoint en ESP-NOW gebruikt het ingestelde kanaal (1-13). Zet dit **aan beide kanten**
  aan, met **hetzelfde kanaal**. Een mengvorm (één kant op WiFi, de andere op een vast kanaal) werkt
  alleen zolang de router op dat kanaal blijft, en veel routers wisselen automatisch van kanaal.
  Kies bij voorkeur een kanaal dat je router niet gebruikt.
  - Zonder WiFi zijn mDNS, de setup-portal en `p1-zender.local` niet beschikbaar.
  - **Onderhouds-AP** (standaard altijd aan): de zender opent een eigen open netwerk met de
    hostnaam als naam (standaard "p1-zender") op het ESP-NOW-kanaal. Verbind daarmee: webpagina op
    http://192.168.4.1, logs met `python tools/netlog.py 192.168.4.1`. Staat "altijd aan" uit, dan
    zet **knop "0" 2 tot 5 s vasthouden en loslaten** het AP 30 minuten aan. De logs worden in RAM
    bijgehouden: zet je het AP later aan, dan zie je ook de geschiedenis van de huidige run.
- In setup-modus (SoftAP) staat ESP-NOW uit; de radio werkt dan wel.
- Een broadcast heeft geen bevestiging en wordt niet herhaald. Er komt elke seconde een nieuw pakket
  en de data verloopt pas na 5 s, dus een enkel gemist pakket maakt niet uit.

Een wijziging op de webpagina geldt na de automatische herstart; er hoeft niets opnieuw gebouwd te
worden.

## Webpagina: status, instellingen en firmware-update (OTA)

Zodra de zender met WiFi verbonden is, staat er een webpagina op **http://p1-zender.local** (of het
IP-adres, zie de log). Drie tabbladen:

- **Status**: dezelfde gegevens als in de status-log, elke 2 s ververst.
- **Instellingen**: alle keuzes die geen pin zijn (route, radio, datasnelheid, kanaal, ...). "Opslaan
  en herstarten" bewaart ze in NVS en herstart; ongeldige waarden worden geweigerd en er wordt dan
  niets opgeslagen. Velden die bij de huidige keuze niet gelden, zijn verborgen.
- **Systeem**: firmware bijwerken, ander WiFi-netwerk instellen, herstarten, en "Instellingen naar
  standaard".

**menuconfig levert alleen nog de standaardwaarden.** Wat op de webpagina is opgeslagen gaat voor;
een gewijzigde standaard in menuconfig heeft daarna geen effect meer op dat veld. "Instellingen naar
standaard" wist alle opgeslagen instellingen (de WiFi-gegevens blijven), zodat menuconfig weer geldt.
Pinnen staan alleen in menuconfig en `main/radio_config.h`.

**Firmware bijwerken:** bouw zoals altijd, kies op de webpagina onder Systeem het bestand
`build/p1_udp_zender.bin` en upload het. Het apparaat controleert eerst of het een firmware voor deze chip
en dit project is (een .bin van het andere project wordt geweigerd), schrijft hem in de andere
app-partitie en herstart. De nieuwe firmware draait daarna **60 s op proef**: loopt hij in die tijd
vast of herstart hij, dan start de bootloader weer de vorige versie. Na 60 s wordt hij definitief
(in de log: "definitief"). De pagina wacht tot het apparaat terug is en laadt zichzelf opnieuw.

**Zonder WiFi-verbinding** (ESP-NOW op een vast kanaal) is de webpagina bereikbaar via het
**onderhouds-AP**: een open netwerk met de hostnaam als naam, op het ESP-NOW-kanaal, adres
**http://192.168.4.1**; een telefoon opent de pagina vanzelf als "inlogpagina", net als bij het
setup-netwerk. ESP-NOW blijft daarbij gewoon werken. Het AP staat altijd aan of alleen
op verzoek (instelling "Onderhouds-AP altijd aan"); op verzoek: knop "0" 2 tot 5 s vasthouden en loslaten. Het gaat na 30 minuten
vanzelf uit. Herstart je vanaf de webpagina (ook na een update), dan komt het AP na de herstart
eenmalig terug, zodat de pagina het apparaat terugvindt.

De pagina heeft geen wachtwoord: iedereen in je netwerk (of op het onderhouds-AP) kan instellingen
wijzigen en firmware uploaden. In setup-modus (`P1-Setup`) is alleen het WiFi-formulier beschikbaar.

### Eenmalig via USB

De eerste keer na deze versie moet je **via USB** flashen (`idf.py flash`): de bootloader is
gewijzigd (terugvallen naar de vorige firmware). Daarna kan alles via de webpagina.
Dit is een volledige herbouw; de bestaande `sdkconfig` is al bijgewerkt.

## Status

- Getest op de pc: het samenstellen van telegrammen uit de bytestroom (afval ervoor,
  afgebroken telegram, twee telegrammen direct na elkaar, te lang telegram, DSMR 2/3 zonder
  CRC) en de CRC-controle. Zie `test/test_framer.c`.
- `main.c` is gecontroleerd tegen de headers van ESP-IDF v5.3.2, in beide varianten
  (DSMR 5 en DSMR 2/3), maar **nog niet gebouwd of op hardware gedraaid**.

## Hardware

- Wemos/LOLIN **S2 mini** (ESP32-S2FN4R2, 4 MB flash, USB-C). De pinnen op de print zijn
  GPIO-nummers.
- P1-data op **GPIO1**, led op GPIO15 (op de print), knop "0" op GPIO0 (op de print).
- Niet gebruiken: GPIO0 (knop), GPIO15 (led), GPIO19/20 (USB), GPIO45/46 (strapping).

## CC1101-radio (primair)

Na elk geldig telegram (elke seconde) stuurt de zender een pakket met de P1-waarden via de CC1101
(44 bytes, versleuteld 57 bytes over de lucht). Het hele telegram past niet in de radio; de
P1-meterbrug gebruikt alleen deze waarden. De radio werkt zonder WiFi, dus ook in setup-modus. Daarnaast gaat het volledige
telegram nog via UDP naar de ontvangers die via mDNS gevonden worden (reserve en andere ontvangers).

Module: E07-M1101D-SMA (CC1101, 433 MHz), bedrading van het oude KaKu-bordje:

| CC1101 (E07) | S2 mini | `radio_config.h` |
|--------------|---------|------------------|
| 1 GND        | GND     |                  |
| 2 VCC        | 3V3     |                  |
| 3 GDO0       | GPIO13  | niet gebruikt (zender pollt) |
| 4 CSN        | GPIO33  | `RADIO_CSN_GPIO`  |
| 5 SCK        | GPIO34  | `RADIO_SCK_GPIO`  |
| 6 MOSI       | GPIO36  | `RADIO_MOSI_GPIO` |
| 7 MISO       | GPIO35  | `RADIO_MISO_GPIO` |
| 8 GDO2       | GPIO12  | niet gebruikt     |

Instellingen (in `main/radio_config.h`, **in beide projecten gelijk houden**):

| | |
|---|---|
| Frequentie | 434,420 MHz (SRD-band 433,05-434,79 MHz: max. 10 mW, max. 10 % zendtijd; gebruikt ~1 %) |
| Modulatie | 2-GFSK, 38,4 / 19,2 / 9,6 kbps (menuconfig) met passende deviatie en bandbreedte (101 / 81 / 68 kHz) |
| Ontvangst | 6 preamble-bytes, sync 30/32 alleen na een herkende preamble (PQT 3); ontvanger blijft in RX, ook na een CRC-fout; elke 4 min herkalibratie |
| Pakket | 57 bytes, AES-128-CCM (zie hieronder); CRC, adres (0x5A) en sync-woord (0xC57A) in de CC1101 |
| Zendvermogen | ~10 dBm (maximum van de E07-M1101D-SMA) |

Pinnen en RF-instellingen staan bewust in een header en niet in menuconfig: een wijziging hercompileert
dan alleen `main` en niet het hele project. Radio aan/uit en de datasnelheid staan op de webpagina
(**in beide projecten gelijk**). Lagere snelheid = gevoeliger ontvanger, maar langere zendtijd:
bij 1 pakket per seconde ~1,5 % (38,4k), ~3 % (19,2k) of ~6 % (9,6k); de limiet in deze band is 10 %.
Lager dan 9,6 kbps kan daardoor niet bij 1 pakket per seconde.

### Versleuteling (AES-128-CCM)

Elk radiopakket is versleuteld én geauthenticeerd met AES-128-CCM (hardware-AES van de ESP via
mbedTLS, `main/radio_crypt.c`). Over de lucht gaan 57 bytes: type, opstartteller en pakketteller
van de zender (leesbaar maar beschermd), 40 bytes versleutelde P1-waarden en een MIC van 8 bytes.
- **Sleutel**: `main/radio_key.h`, in beide projecten gelijk. Aangemaakt met
  `python tools/make_radio_key.py` (in de p1-zender); dat schrijft beide bestanden en toont de
  sleutel niet. Nieuwe sleutel: `--force`, daarna **beide** apparaten opnieuw bouwen en flashen.
  Houd het bestand privé.
- **Nonce**: opstartteller (in NVS, +1 bij elke start) + pakketteller, dus nooit herhaald.
- **Replay**: de meterbrug accepteert alleen een hogere (opstartteller, pakketteller) dan de laatst
  geaccepteerde en bewaart de opstartteller in NVS. Na een herstart van de meterbrug zelf kan een
  opgenomen pakket uit de huidige zenderrun nog één keer geaccepteerd worden.
- Verliest de zender zijn NVS (volledig wissen), dan begint de opstartteller opnieuw; de meterbrug
  accepteert dat na 30 geldige pakketten op rij.
- Afgekeurde pakketten (verkeerde sleutel, gemanipuleerd, oude onversleutelde firmware) tellen als
  "fout" en staan in de log. ESP-NOW gebruikt precies hetzelfde versleutelde pakket. UDP via WiFi is
  niet versleuteld (alleen binnen het eigen netwerk).

## WiFi instellen (SoftAP)

WiFi-gegevens staan niet in de firmware of in `sdkconfig`, maar in NVS (zelfde aanpak als de
P1-meterbrug en SessyPilot).

1. Zonder opgeslagen gegevens start de zender een open WiFi-netwerk **`P1-Setup`**.
2. Verbind daarmee; het formulier opent vanzelf (anders: http://192.168.4.1).
3. Vul SSID en wachtwoord in. De zender herstart en verbindt.

Ander netwerk: **houd knop "0" 5 s ingedrukt** (na het opstarten); de gegevens worden gewist en
de zender start opnieuw in setup-modus. Let op: knop "0" ingedrukt houden *tijdens* het
aanzetten of een reset zet de S2 in downloadmodus; dat is iets anders.

## Status-led (GPIO15)

| Led | Betekenis |
|---|---|
| snel knipperen (5x/s) | setup-modus: verbind met `P1-Setup` |
| langzaam knipperen (1x/s) | geen WiFi-verbinding |
| kort flitsje elke 2 s | WiFi ok, nog geen ontvanger gevonden via mDNS |
| aan, kort uit bij elk telegram | telegrammen worden verstuurd (radio, of WiFi met ontvanger) |
| uit zolang knop "0" > 2 s ingedrukt is | nu loslaten: onderhouds-AP aan/uit |
| 5 snelle flitsen | onderhouds-AP is aangezet |
| 1 lange flits (1 s) | onderhouds-AP is uitgezet |

## Werking

- UART op 115200 8N1 (DSMR 4/5), of 9600 7E1 voor oude DSMR 2/3-meters (webpagina).
- Het P1-datasignaal is open-collector, 5 V. Een BS170 tussen meter en GPIO1 zet het om naar
  3,3 V (zie Aansluiting P1). De polariteit regelt de UART zelf (`uart_set_line_inverse`,
  instelling "RX inverteren"); met de BS170 moet die **uit**.
- Alleen telegrammen met een geldige CRC worden doorgestuurd. Fouten worden geteld.
- Achter de `!CRC` wordt `\r\n` toegevoegd. De P1-meterbrug accepteert dit formaat.
- Elke 10 s een status-regel in de netwerklog: netto vermogen, aantal telegrammen, CRC-fouten
  en verstuurde pakketten.

## Aansluiting P1 (RJ12, DSMR 5)

RJ12-pinnummering: stekker met het klipje naar beneden en de contacten naar je toe, pin 1 links.
Controleer met een multimeter: bij DSMR 5 staat er 5 V tussen pin 1 en pin 6.

| P1-pin | Functie            | Aansluiten op                                          |
|--------|--------------------|--------------------------------------------------------|
| 1      | +5 V (max. 250 mA) | VBUS-pin S2 mini (zie voeding), P1-pin 2 en pull-up R1 |
| 2      | Data Request       | aan +5 V: de meter zendt dan elke seconde              |
| 3      | Data GND           | GND (S2 mini) en source BS170                          |
| 4      | n.c.               |                                                        |
| 5      | Data (open collector)              | gate BS170 + R1 naar +5 V              |
| 6      | Power GND          | alleen bij voeding uit pin 1 (niet als datamassa)      |

### Niveauomzetter met BS170

```
 +5 V (P1-pin 1 / VBUS)                 3V3 (S2 mini)
      |                                      |
     [R1] 1 kΩ                              [R2] 10 kΩ
      |                                      |
P1-pin 5 ----+---- G   BS170   D ------------+------ GPIO1
                        S
                        |
                       GND (P1-pin 3, S2 mini GND)
```

- De BS170 maakt van het 5 V-signaal van de meter een 0/3,3 V-signaal voor GPIO1.
  **"RX inverteren" moet uit** (webpagina, Instellingen › P1-poort; ook de standaardwaarde).
  Getest met een P1-splitter, R1 1 kΩ en R2 10 kΩ.
- Gebruik **Data GND (pin 3)** als massa voor de BS170 en de S2 mini, niet Power GND (pin 6).
- Pinvolgorde BS170 (TO-92, platte kant naar je toe, pootjes omlaag): **D – G – S**. Controleer
  dit in de datasheet van jouw exemplaar.
- R1 trekt de open-collector-uitgang van de meter op; de meter levert zelf geen spanning op deze
  lijn. Gebruik 1 kΩ (waarde uit de DSMR-norm): R1 moet bij elk bit de kabel, een eventuele
  splitter en de gate van de BS170 opladen.
- Data Request (pin 2) moet minimaal 4 V zijn. Sluit hem dus aan op 5 V, niet op een GPIO.
- Zonder transistor kan het ook: P1-pin 5 direct op GPIO1 met een pull-up van 1-2,2 kΩ naar
  **3V3** (nooit 5 V op een GPIO).
- **Voeding:** de P1-poort van een DSMR 5-meter levert maximaal 250 mA. Een ESP32-S2 trekt bij het
  zenden over wifi korte pieken die daarboven kunnen komen. Doe daarom een van beide:
  - voeden via USB-C met een aparte adapter (de P1-pin 1 dan alleen voor Data Request gebruiken), of
  - voeden uit P1-pin 1 met een elco van 470-1000 µF op 5 V, en "WiFi-energiebesparing" aanzetten
    op de webpagina (dat kost tot ~100 ms extra vertraging).
- DSMR 4-meters hebben geen +5 V op pin 1. Voed de ESP dan via USB en verbind Data Request en R1
  met de VBUS-pin van de S2 mini. Alleen P1-pin 2, 3 en 5 zijn dan bedraad.

## Bouwen (ESP-IDF v5.3 of nieuwer)

```
idf.py set-target esp32s2
idf.py menuconfig        # optioneel: "P1-zender": GPIO's en de standaardwaarden
idf.py build flash
python tools/netlog.py   # logs
```

De S2 mini heeft alleen native USB. De firmware heeft **geen console** (`CONFIG_ESP_CONSOLE_NONE`):
de ROM-USB-CDC-console liet de chip vastlopen (watchdog, panic) als er geen pc meelas. Logs lees
je via het netwerk, crashes via de coredump (zie hieronder). Gevolg: de S2 heeft tijdens normaal
draaien geen COM-poort en `idf.py monitor` werkt niet.
- **Flashen**: houd knop "0" ingedrukt, druk kort op "RST" en laat "0" los. De S2 staat dan in
  downloadmodus (COM4). Na het flashen op "RST" drukken. Daarna kan een nieuwe versie ook via de
  webpagina (zie "Webpagina"), zonder USB en zonder knoppen.

## Logs via het netwerk (TCP-poort 23)

Elke logregel gaat ook naar een ringbuffer van 8 KB in RAM; een kleine TCP-server op poort 23
stuurt die naar één client. Bij verbinden krijg je eerst de bewaarde geschiedenis (inclusief de
opstartregels en de herstart-reden), daarna live output. Een nieuwe client vervangt de vorige.

```
python tools/netlog.py                  # p1-zender.local
python tools/netlog.py 192.168.3.192
```

Of `telnet p1-zender.local 23`. In setup-modus werkt het ook, via `192.168.4.1`.

De ringbuffer staat in RAM dat bij opstarten niet gewist wordt: na een crash, watchdog of
software-herstart zie je eerst de regels van vóór de herstart, dan een `HERSTART`-markering.

### Crashes

Een crash wordt als coredump in flash bewaard (partitie `coredump`). Na de herstart zet de firmware
een samenvatting in de log: reden, taak, PC en backtrace. `tools/netlog.py` vertaalt die adressen met
`addr2line` naar functie en regelnummer (ELF standaard `build/*.elf`; moet de build zijn die
gecrasht is, anders `--elf pad`). De volledige dump uitlezen kan via USB in downloadmodus:

```
idf.py -p COM4 coredump-info
```

## Ontvangers vinden (mDNS)

- Elke ontvanger kondigt de service **`_p1udp._udp`** aan, met als poort de UDP-poort waarop hij
  luistert. De P1-meterbrug doet dat al.
- De zender zoekt elke 10 s naar deze service zolang er niets gevonden is, en daarna elke minuut.
  Hij stuurt naar alle gevonden ontvangers (max. 4). Een gevonden ontvanger blijft staan, ook als
  hij een tijd niet op mDNS antwoordt: het laatste adres blijft in gebruik. Meldt hij zich met
  dezelfde naam op een nieuw IP-adres, dan wordt het adres bijgewerkt. Log: "Ontvanger gevonden",
  "nieuw adres", "antwoordt niet op mDNS" / "antwoordt weer".
- De zender is zelf bereikbaar als `p1-zender.local`.
- **mDNS werkt alleen binnen één netwerksegment.** Staan de zender en de meterbrug in
  verschillende VLAN's, zet ze dan in hetzelfde IoT-VLAN of zet een mDNS-reflector aan op je
  router of firewall. Lukt dat niet, dan kun je via `P1Z_STATIC_DESTINATIONS` alsnog vaste
  IP-adressen opgeven.
- Controleren vanaf de pc: `dns-sd -B _p1udp._udp` (Windows met Bonjour, of macOS) of
  `avahi-browse -r _p1udp._udp` (Linux).
- De mDNS-component (`espressif/mdns`) wordt bij de eerste `idf.py build` automatisch
  gedownload via `main/idf_component.yml`.

## Testmodus: nep-P1-data (zonder meter)

Om de hele keten te testen zonder slimme meter: **druk kort op knop "0"** (korter dan 2 s), of
klik op de webpagina (tabblad Status, blok P1-meter) op **"Testmodus starten"**. De zender maakt dan elke seconde een echt DSMR 5-telegram met geldige CRC en stuurt het door
precies hetzelfde pad als meterdata (parser, CC1101-radio en UDP).

- Het netto vermogen loopt in 2 minuten heen en weer tussen ongeveer **-2100 W** (teruglevering)
  en **+900 W** (afname), met waarden per fase, spanningen en oplopende kWh-standen.
- Nog een korte druk, of "Testmodus stoppen" op de webpagina, zet hem uit. Na een herstart staat hij altijd uit (niet opgeslagen).
- Komt er echte P1-data van de meter binnen, dan gaat de testmodus vanzelf en definitief uit.
- In de log staat elke 10 s `TESTMODUS: nep-P1-data`.
- **Let op:** zit de P1-meterbrug aan de omvormer, dan regelt de omvormer op deze nepwaarden.
  Test de keten dus zonder omvormer, of reken erop dat hij in die tijd afknijpt en weer opregelt.
- Knop "0" 5 s vasthouden blijft: WiFi-gegevens wissen.
- Knop "0" 2 tot 5 s vasthouden en loslaten: onderhouds-AP aan/uit (alleen zonder WiFi-verbinding).

## Testen

- Op de pc: `gcc -Imain test/test_framer.c main/p1_framer.c main/dsmr.c -lm && ./a.out`
- Radiopakket: `gcc -Imain test/test_radio.c main/p1_radio.c main/dsmr.c -lm && ./a.out`
- Nep-telegrammen: `gcc -Imain test/test_fake.c main/fake_p1.c main/p1_framer.c main/dsmr.c -lm && ./a.out`
- Op de meter: de console moet `telegrammen ok` elke seconde met 1 zien oplopen, met
  `CRC-fout 0`. Op de P1-meterbrug moet `telegrammen ok` even snel oplopen.

## Bestanden

- `main/p1_framer.c/.h`: bytes -> complete telegrammen (`/` ... `!XXXX`)
- `main/dsmr.c/.h`: CRC-16/ARC en parser (dezelfde code als in de p1-meterbrug)
- `main/main.c`: UART, wifi, verzending via UDP of ESP-NOW en radio, status, led en knop
- `main/cc1101.c/.h`, `main/p1_radio.c/.h`: CC1101-driver en radiopakket (zelfde bestanden als in de
  p1-meterbrug; samen wijzigen)
- `main/radio_config.h`: radiopinnen en -instellingen
- `main/radio_crypt.c/.h`: AES-128-CCM van het radiopakket (zelfde bestanden in beide projecten)
- `main/radio_key.h`: gedeelde sleutel (gegenereerd, privé houden)
- `tools/make_radio_key.py`: maakt de sleutel voor beide projecten
- `main/fake_p1.c/.h`: nep-DSMR-telegrammen voor de testmodus
- `main/log_net.c/.h`: logs via TCP-poort 23 (ringbuffer met geschiedenis)
- `tools/netlog.py`: logs lezen op de pc, met automatisch opnieuw verbinden en crash-adressen vertalen
- `partitions.csv`: nvs, 2x app (OTA via de webpagina), otadata, coredump
- `main/settings.c/.h`: tabel met alle instellingen (standaard uit menuconfig, opgeslagen in NVS)
- `main/cfg_store.c/.h`, `main/webui.c/.h/.html`, `main/maint_ap.c/.h`: instellingen-opslag,
  webpagina met OTA en onderhouds-AP (zelfde bestanden in beide projecten; samen wijzigen)
- `main/wifi_setup.c/.h`: WiFi-gegevens in NVS, setup-portaal (SoftAP, DNS-hijack, webformulier)
