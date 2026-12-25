idf_component_register(SRCS "app_main.c" "sdr_runner.c"
                            "lora24/lora24_tables.c" "lora24/lora24_phy.c"
                            "sdr_nr/nr_tables.c" "sdr_nr/nr_ssb.c"
                            "sdr_nr/nr_polar.c" "sdr_nr/nr_ldpc.c"
                            "sdr_nr/nr_pdcch_pdsch.c" "sdr_nr/nr_sib1.c"
                       INCLUDE_DIRS "." "lora24" "sdr_nr"
                       REQUIRES esp_sdr sdr_os esp_timer heap freertos nvs_flash app_update esp_partition)

set_source_files_properties(
    lora24/lora24_tables.c lora24/lora24_phy.c
    sdr_nr/nr_tables.c sdr_nr/nr_ssb.c sdr_nr/nr_polar.c
    sdr_nr/nr_ldpc.c sdr_nr/nr_pdcch_pdsch.c sdr_nr/nr_sib1.c
    PROPERTIES COMPILE_OPTIONS "-O2")

set_source_files_properties(lora24/lora24_phy.c
                            PROPERTIES COMPILE_DEFINITIONS "LORA24_RX_ONLY=1")
