idf_component_register(SRCS "main.c" "dsmr.c" "p1_framer.c" "wifi_setup.c" "cc1101.c" "p1_radio.c" "fake_p1.c" "log_net.c" "radio_crypt.c"
                            "settings.c" "cfg_store.c" "webui.c" "maint_ap.c"
                       INCLUDE_DIRS "."
                       EMBED_TXTFILES "webui.html"
                       PRIV_REQUIRES driver esp_driver_gpio esp_driver_spi esp_wifi esp_netif esp_event
                                     esp_timer esp_http_server nvs_flash lwip espcoredump mbedtls
                                     json app_update esp_app_format)
