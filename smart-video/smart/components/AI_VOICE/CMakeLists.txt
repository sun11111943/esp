idf_component_register(
    SRCS "src/ai_voice.c"
         "src/audio_codec.c"
         "src/voice_sr.c"
         "src/myi2c.c"
         "src/iflytek_spark.c"
         "src/iflytek_tts.c"
         "src/iflytek_asr.c"
    INCLUDE_DIRS "include"
    REQUIRES driver esp_codec_dev esp-idf-lib__i2cdev esp_websocket_client
             json freertos esp_netif esp_event mbedtls WIFI esp-sr
)
