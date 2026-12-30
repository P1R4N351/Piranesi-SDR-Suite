idf_component_register(SRCS "app_main.c" "sdr_runner.c" "sdr_sd.c"
                            "lora24/lora24_tables.c" "lora24/lora24_phy.c"
                            "sdr_nr/nr_tables.c" "sdr_nr/nr_ssb.c"
                            "sdr_nr/nr_polar.c" "sdr_nr/nr_ldpc.c"
                            "sdr_nr/nr_pdcch_pdsch.c" "sdr_nr/nr_sib1.c"
                            "droneid/droneid_tables.c" "droneid/droneid_phy.c"
                            "shockburst/sb_tables.c" "shockburst/sb_phy.c"
                            "ccsds/ccsds_tables.c" "ccsds/ccsds_phy.c"
                            "dsn/dsn_rs.c" "dsn/dsn_phy.c"
                            "noradar/noradar_lte.c" "noradar/noradar_pbr.c"
                            "no802154/no802154_phy.c"
                            "noble/noble_phy.c"
                            "nopresence/nopresence.c"
                            "nodect/nodect.c"
                            "nobtclassic/nobtclassic.c"
                            "nogsm/nogsm.c"
                            "nonbiot/nonbiot.c"
                            "nowifi6/nowifi6.c"
                            "noumts/noumts.c"
                            "nootdoa/nootdoa.c"
                       INCLUDE_DIRS "." "lora24" "sdr_nr"
                                    "droneid" "shockburst" "ccsds" "dsn" "noradar" "no802154" "noble" "nopresence" "nodect" "nobtclassic" "nogsm" "nonbiot" "nowifi6" "noumts" "nootdoa"
                       REQUIRES esp_sdr norange sdr_os esp_timer heap freertos nvs_flash app_update esp_partition
                                esp_driver_gpio esp_driver_spi esp_driver_i2c esp_driver_sdspi sdmmc fatfs esp_app_format)
idf_build_get_property(firmware_version PROJECT_VER)
target_compile_definitions(${COMPONENT_LIB} PRIVATE SDR_FIRMWARE_VERSION="${firmware_version}")

set_source_files_properties(
    lora24/lora24_tables.c lora24/lora24_phy.c
    sdr_nr/nr_tables.c sdr_nr/nr_ssb.c sdr_nr/nr_polar.c
    sdr_nr/nr_ldpc.c sdr_nr/nr_pdcch_pdsch.c sdr_nr/nr_sib1.c
    droneid/droneid_tables.c droneid/droneid_phy.c
    shockburst/sb_tables.c shockburst/sb_phy.c
    ccsds/ccsds_tables.c ccsds/ccsds_phy.c
    dsn/dsn_rs.c dsn/dsn_phy.c
    PROPERTIES COMPILE_OPTIONS "-O2")

set_source_files_properties(lora24/lora24_phy.c
                            PROPERTIES COMPILE_DEFINITIONS "LORA24_RX_ONLY=1")
set_source_files_properties(droneid/droneid_phy.c
                            PROPERTIES COMPILE_DEFINITIONS "DRONEID_RX_ONLY=1")
set_source_files_properties(shockburst/sb_phy.c
                            PROPERTIES COMPILE_DEFINITIONS "SB_RX_ONLY=1")
set_source_files_properties(ccsds/ccsds_phy.c
                            PROPERTIES COMPILE_DEFINITIONS "CCSDS_RX_ONLY=1")
set_source_files_properties(dsn/dsn_rs.c dsn/dsn_phy.c
                            PROPERTIES COMPILE_DEFINITIONS "DSN_RX_ONLY=1")
set_source_files_properties(noradar/noradar_lte.c noradar/noradar_pbr.c
                            PROPERTIES COMPILE_OPTIONS "-O2;-Wall;-Wextra;-Werror")
set_source_files_properties(noradar/noradar_lte.c noradar/noradar_pbr.c
                            PROPERTIES COMPILE_DEFINITIONS "NORADAR_RX_ONLY=1")
set_source_files_properties(no802154/no802154_phy.c
                            PROPERTIES COMPILE_OPTIONS "-O2;-Wall;-Wextra;-Werror")
set_source_files_properties(no802154/no802154_phy.c
                            PROPERTIES COMPILE_DEFINITIONS "NO802154_RX_ONLY=1")
set_source_files_properties(noble/noble_phy.c
                            PROPERTIES COMPILE_OPTIONS "-O2;-Wall;-Wextra;-Werror")
set_source_files_properties(noble/noble_phy.c
                            PROPERTIES COMPILE_DEFINITIONS "NOBLE_RX_ONLY=1")
set_source_files_properties(nopresence/nopresence.c
                            PROPERTIES COMPILE_OPTIONS "-O2;-Wall;-Wextra;-Werror")
set_source_files_properties(nopresence/nopresence.c
                            PROPERTIES COMPILE_DEFINITIONS "NOPRESENCE_RX_ONLY=1")
set_source_files_properties(nodect/nodect.c
                            PROPERTIES COMPILE_OPTIONS "-O2;-Wall;-Wextra;-Werror")
set_source_files_properties(nodect/nodect.c
                            PROPERTIES COMPILE_DEFINITIONS "NODECT_RX_ONLY=1")
set_source_files_properties(nobtclassic/nobtclassic.c
                            PROPERTIES COMPILE_OPTIONS "-O2;-Wall;-Wextra;-Werror")
set_source_files_properties(nobtclassic/nobtclassic.c
                            PROPERTIES COMPILE_DEFINITIONS "NOBTCL_RX_ONLY=1")
set_source_files_properties(nogsm/nogsm.c
                            PROPERTIES COMPILE_OPTIONS "-O2;-Wall;-Wextra;-Werror")
set_source_files_properties(nogsm/nogsm.c
                            PROPERTIES COMPILE_DEFINITIONS "NOGSM_RX_ONLY=1")
set_source_files_properties(nonbiot/nonbiot.c
                            PROPERTIES COMPILE_OPTIONS "-O2;-Wall;-Wextra;-Werror")
set_source_files_properties(nonbiot/nonbiot.c
                            PROPERTIES COMPILE_DEFINITIONS "NONBIOT_RX_ONLY=1")
set_source_files_properties(nowifi6/nowifi6.c
                            PROPERTIES COMPILE_OPTIONS "-O2;-Wall;-Wextra;-Werror")
set_source_files_properties(nowifi6/nowifi6.c
                            PROPERTIES COMPILE_DEFINITIONS "NOWIFI6_RX_ONLY=1")
set_source_files_properties(noumts/noumts.c
                            PROPERTIES COMPILE_OPTIONS "-O2;-Wall;-Wextra;-Werror")
set_source_files_properties(noumts/noumts.c
                            PROPERTIES COMPILE_DEFINITIONS "NOUMTS_RX_ONLY=1")
set_source_files_properties(nootdoa/nootdoa.c
                            PROPERTIES COMPILE_OPTIONS "-O2;-Wall;-Wextra;-Werror")
set_source_files_properties(nootdoa/nootdoa.c
                            PROPERTIES COMPILE_DEFINITIONS "NOOTDOA_RX_ONLY=1")
