idf_component_register(
    SRCS "tts_player.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_codec_dev freertos VOICE_SR
)
