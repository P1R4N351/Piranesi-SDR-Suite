idf_component_register(SRCS "app_main.c"
                       INCLUDE_DIRS "." "../../main"
                       REQUIRES esp_wifi esp_netif esp_event nvs_flash app_update esp_partition esp_timer freertos)
