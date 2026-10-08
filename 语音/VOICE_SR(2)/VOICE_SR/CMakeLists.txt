idf_component_register(
    SRCS "audio_codec_init.c" "voice_sr.c"
    INCLUDE_DIRS "include"
    REQUIRES driver esp_codec_dev esp_http_client json freertos APP CLOUD_ASR RECORDER esp-sr TTS
)
