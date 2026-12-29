// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "settings.h"

#include "sdkconfig.h"

p1z_settings_t g_set;

// ------------------------------------------------------------------ defaults (menuconfig)
#ifdef CONFIG_P1Z_WIFI_LOW_POWER
#define DEF_LOW_POWER 1
#else
#define DEF_LOW_POWER 0
#endif
#ifdef CONFIG_P1Z_LINK_ESPNOW
#define DEF_LINK 1
#else
#define DEF_LINK 0
#endif
#ifdef CONFIG_P1Z_ESPNOW_NO_WIFI
#define DEF_STANDALONE 1
#else
#define DEF_STANDALONE 0
#endif
#ifdef CONFIG_P1Z_MAINT_AP
#define DEF_MAINT_AP 1
#else
#define DEF_MAINT_AP 0
#endif
#ifdef CONFIG_P1Z_RADIO_CC1101
#define DEF_RADIO 1
#else
#define DEF_RADIO 0
#endif
#if defined(CONFIG_P1Z_RADIO_DRATE_9K6)
#define DEF_DRATE 2
#elif defined(CONFIG_P1Z_RADIO_DRATE_19K2)
#define DEF_DRATE 1
#else
#define DEF_DRATE 0
#endif
#ifdef CONFIG_P1Z_INVERT_RX
#define DEF_INVERT_RX 1
#else
#define DEF_INVERT_RX 0
#endif
#ifdef CONFIG_P1Z_DSMR_LEGACY
#define DEF_LEGACY 1
#else
#define DEF_LEGACY 0
#endif

static const char *const OPT_LINK[] = {"WiFi-netwerk (UDP)", "ESP-NOW (versleuteld)", NULL};
static const char *const OPT_DRATE[] = {"38,4 kbps (bandbreedte 101 kHz)", "19,2 kbps (~2 dB gevoeliger)",
                                        "9,6 kbps (~4 dB gevoeliger)", NULL};

#define G_NET  "Netwerk"
#define G_LINK "Verbinding naar de ontvangers"
#define G_P1   "P1-poort"

static const cfg_field_t FIELDS[] = {
    {.key = "host", .type = CFG_STR, .ptr = g_set.hostname, .def_s = CONFIG_P1Z_HOSTNAME, .max = 31,
     .flags = CFG_F_HOSTNAME, .group = G_NET, .label = "Hostnaam",
     .help = "Bereikbaar als <hostnaam>.local; ook de naam van het onderhouds-AP."},
    {.key = "lowpwr", .type = CFG_BOOL, .ptr = &g_set.low_power, .def = DEF_LOW_POWER, .group = G_NET,
     .label = "WiFi-energiebesparing (voeding uit de P1-poort)",
     .help = "Lager gemiddeld stroomverbruik, maar tot ~100 ms extra vertraging."},
    {.key = "radio", .type = CFG_BOOL, .ptr = &g_set.radio, .def = DEF_RADIO, .group = G_LINK,
     .label = "Radio (CC1101, 434 MHz)", .help = "Verstuurt elk telegram ook via de radio."},
    {.key = "drate", .type = CFG_SEL, .ptr = &g_set.drate, .def = DEF_DRATE, .opts = OPT_DRATE, .group = G_LINK,
     .flags = CFG_F_SUB, .label = "Datasnelheid (gelijk aan de Inverter Controller)", .show = "radio=1",
     .help = "Lager = meer bereik, langere zendtijd per pakket (limiet 10 % in de 433 MHz-band)."},
    {.key = "link", .type = CFG_SEL, .ptr = &g_set.link, .def = DEF_LINK, .opts = OPT_LINK, .group = G_LINK,
     .flags = CFG_F_RADIO, .label = "WiFi-route (gelijk aan de Inverter Controller): verstuurt elk telegram ook via deze route"},
    {.key = "sa", .type = CFG_BOOL, .ptr = &g_set.standalone, .def = DEF_STANDALONE, .group = G_LINK,
     .flags = CFG_F_SUB, .label = "Zonder WiFi-verbinding (vast kanaal)", .show = "link=1",
     .help = "Niet met het accesspoint verbinden. Zender en Inverter Controller op hetzelfde vaste kanaal. "
             "De webpagina en logs zijn dan alleen bereikbaar via het onderhouds-AP."},
    {.key = "chan", .type = CFG_INT, .ptr = &g_set.channel, .def = CONFIG_P1Z_ESPNOW_CHANNEL, .min = 1, .max = 13,
     .group = G_LINK, .flags = CFG_F_SUB, .label = "ESP-NOW-kanaal (gelijk aan de Inverter Controller)",
     .show = "link=1&sa=1"},
    {.key = "ap", .type = CFG_BOOL, .ptr = &g_set.maint_ap, .def = DEF_MAINT_AP, .group = G_LINK,
     .flags = CFG_F_SUB, .label = "Onderhouds-AP altijd aan", .show = "link=1&sa=1",
     .help = "Open netwerk <hostnaam>, webpagina en logs op 192.168.4.1. Uit: knop 2 tot 5 s "
             "vasthouden zet het 30 minuten aan."},
    {.key = "mdns", .type = CFG_STR, .ptr = g_set.mdns_service, .def_s = CONFIG_P1Z_MDNS_SERVICE, .max = 23,
     .flags = CFG_F_NONEMPTY | CFG_F_SUB, .group = G_LINK, .label = "mDNS-servicetype van de ontvangers",
     .show = "link=0"},
    {.key = "dest", .type = CFG_STR, .ptr = g_set.static_dest, .def_s = CONFIG_P1Z_STATIC_DESTINATIONS, .max = 127,
     .group = G_LINK, .flags = CFG_F_SUB, .label = "Vaste bestemmingen naast mDNS (IPv4, komma-gescheiden, :poort)",
     .show = "link=0", .help = "Alleen nodig als mDNS niet werkt. Bijvoorbeeld 192.168.1.50 of 192.168.1.50:5005."},
    {.key = "udp_port", .type = CFG_INT, .ptr = &g_set.udp_port, .def = CONFIG_P1Z_UDP_PORT, .min = 1, .max = 65535,
     .group = G_LINK, .flags = CFG_F_SUB, .label = "UDP-poort voor vaste bestemmingen", .show = "link=0"},
    {.key = "invrx", .type = CFG_BOOL, .ptr = &g_set.invert_rx, .def = DEF_INVERT_RX, .group = G_P1,
     .label = "RX-signaal in de UART omdraaien",
     .help = "Het P1-signaal is geïnverteerd. Met de BS170-niveauomzetter: uit (de BS170 draait het al "
             "om). P1-data direct op de GPIO met een pull-up naar 3V3, zonder transistor: aan. "
             "Verkeerde stand: geen telegrammen."},
    {.key = "legacy", .type = CFG_BOOL, .ptr = &g_set.dsmr_legacy, .def = DEF_LEGACY, .group = G_P1,
     .label = "Oude meter: DSMR 2/3 (9600 7E1, geen CRC)"},
};

const cfg_table_t g_set_table = {.ns = "cfg", .f = FIELDS, .n = sizeof(FIELDS) / sizeof(FIELDS[0])};

void settings_load(void)
{
    cfg_load(&g_set_table);
}
