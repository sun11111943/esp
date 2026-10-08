idf_component_register(
    SRCS "voice_dialog.c"
    INCLUDE_DIRS "."
    EMBED_FILES "wakeup_wozainne.pcm"
    REQUIRES
        BSP
        hardware_driver
        LOCAL_SERVER
        WRISTBAND
        V100C
        espressif__cjson
        esp-sr
)

component_compile_options(-Wno-format)

idf_component_get_property(esp_sr_path esp-sr COMPONENT_DIR)
set(voice_data_image ${esp_sr_path}/esp-tts/esp_tts_chinese/esp_tts_voice_data_xiaoxin_small.dat)
add_custom_target(voice_data ALL DEPENDS ${voice_data_image})
add_dependencies(flash voice_data)

partition_table_get_partition_info(size "--partition-name voice_data" "size")
partition_table_get_partition_info(offset "--partition-name voice_data" "offset")

if("${size}" AND "${offset}")
    esptool_py_flash_to_partition(flash "voice_data" "${voice_data_image}")
else()
    message(WARNING "voice_data partition not found; TTS replies will not work.")
endif()
