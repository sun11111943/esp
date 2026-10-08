# Repository Guidelines

## Project Structure & Module Organization

This is an ESP-IDF firmware project for `esp32p4`. The entry point is `main/main.c`; component wiring is in `main/CMakeLists.txt` and root `CMakeLists.txt`. Custom firmware components live under `components/`, including `VOICE_DIALOG` for wake word, local/offline commands, recording, TTS, and local-server calls; `LOCAL_SERVER` for HTTP calls to the PC server; `WIFI` for LAN connectivity; sensor drivers under hardware-related components; and present-but-disabled cloud code. Managed dependencies are in `managed_components/`. Build output is generated in `build/` and should not be edited.

The companion PC server currently lives outside the repo at `D:\tmp\local_voice_server\simple_server.py`; `server.py` is a FastAPI equivalent kept in sync. Shared map/navigation helpers live in `D:\tmp\local_voice_server\amap_support.py`; train ticket helpers live in `D:\tmp\local_voice_server\train_support.py`. The web frontend repo is cloned at `D:\tmp\smart-guide-web` and pushes to `https://github.com/zhangshuhao-sys/smart-guide-web`.

## Current Runtime Behavior

Wake word is `你好小智` via `wn9s_nihaoxiaozhi`. After wake, the device supports continuous dialog: only 9 seconds of no valid speech returns to wake-word mode. Local commands are handled on device and are not uploaded:

- `查看温度`, `查看湿度`, `查看心率`, `查看血氧`
- `查看天气`, `查看泰安天气`, `查看济南天气`

For non-local speech, ESP32 records buffered audio, uploads WAV to `http://192.168.3.237:8000/upload_audio`, receives JSON `reply`, then speaks it with ESP TTS. When ATGM336H has a valid GPS fix, the firmware appends `lat` and `lon` query parameters to `/upload_audio`. Arbitrary city weather uses Tencent ASR on the PC server, extracts city text, calls QWeather GeoAPI and weather API, and returns a Chinese reply. Province aliases such as `新疆 -> 乌鲁木齐` are handled server-side.

Map and navigation intents are handled server-side with AMap Web Service:

- Current location: `当前位置`, `当前的位置`, `我在哪`, `我在哪里`, `现在在哪`, `现在在哪里`, `我的位置`
- Walking route planning: `导航到...`, `导航去...`, `带我去...`, `去...怎么走`, `去...`

ATGM336H GPS coordinates are WGS84; the PC server converts them to GCJ-02 before calling AMap reverse geocoding and walking route APIs. Walking route responses include AMap step polylines for the web frontend, but `/upload_audio` must return a slim response to ESP32 without `route.polyline`; otherwise the firmware JSON parser can fail and TTS will not play. Full active navigation state is exposed separately via `GET /navigation/current` and cleared via `GET/POST /navigation/clear`.

Train ticket intents are handled server-side by `train_support.py` using Jisu Data train ticket API:

- Example phrases: `帮我查询今天泰安到枣庄的车票`, `查一下明天济南到北京的高铁票`
- The API key is `JISU_TRAIN_APPKEY`, defaulting in the server file. Current code returns only one selected route for voice, not every train.
- If Jisu returns `没有信息`, the reply says no ticket information was found for that route/date. This can happen with unsupported city/station names or unavailable API data.

Safety alerts currently run on the device:

- Fall warning is a sudden-acceleration warning, not a full fall posture algorithm. It plays `跌倒警告` when `MPU6050_Data.shake_delta_g >= 1.20f`, with a 5 second cooldown.
- MQ-2 gas warning reads the raw ADC value and plays `当前有害气体浓度过高` when `raw_value > 1600`, with a 10 second cooldown.

## Cloud, Sensors, Frontend, and Network Notes

WiFi is enabled for LAN access. Huawei Cloud upload paths have been requested for sensor upload work, but verify actual startup/build state before assuming cloud telemetry is live. Sensor collection remains available for local readings, OLED display, local alerts, terminal logs, and web display. API keys for Tencent ASR, QWeather, AMap, and Jisu train API are stored only in the PC server, not in ESP32 firmware.

The web frontend currently reads sensor/GPS data from Huawei OBS `https://smart-guide-data.obs.cn-north-4.myhuaweicloud.com/latest.json`, and reads voice navigation route state from the local PC server at `LOCAL_SERVER_BASE`, defaulting to `http://192.168.3.237:8000`. The frontend stores an override in browser localStorage key `sg_local_server_base`.

Frontend navigation behavior:

- `fetchNavigation()` polls `/navigation/current` every 3 seconds.
- Navigation routes are drawn as a red AMap polyline, separate from the blue GPS trail.
- `清除轨迹` clears both the blue GPS trail and the active navigation route, then calls `/navigation/clear`.
- Satellite map switching uses `AMap.TileLayer.Satellite()` plus `AMap.TileLayer.RoadNet()`; do not use `fullMap.setMapType('satellite')`.

Recent frontend GitHub commits:

- `7a7d6ef Add navigation route display`
- `3c6c255 Fix navigation route clearing`
- `9ccbf82 Fix satellite map toggle`

## Build, Test, and Development Commands

Run from an initialized ESP-IDF shell:

- `idf.py set-target esp32p4`: configure target.
- `idf.py build`: compile firmware.
- `idf.py -p COM18 flash monitor`: flash and monitor current board.
- `python -m py_compile D:\tmp\local_voice_server\simple_server.py D:\tmp\local_voice_server\server.py D:\tmp\local_voice_server\amap_support.py D:\tmp\local_voice_server\train_support.py`: validate PC server syntax.
- `cd D:\tmp\local_voice_server && python simple_server.py`: run the local server.
- `cd D:\tmp\smart-guide-web && git status --short`: inspect frontend repo changes.
- `cd D:\tmp\smart-guide-web && git push origin main`: push frontend changes after commit.

## Coding Style & Naming Conventions

Use existing C style: 4-space indentation, `snake_case` functions and variables, uppercase macros, `static` for file-local helpers, and ESP-IDF logging/error types (`ESP_LOGx`, `esp_err_t`). Keep user-facing TTS strings short and ESP-TTS-compatible; avoid unsupported pinyin strings.

## Testing Guidelines

At minimum run `idf.py build` after firmware changes and `py_compile` after server changes. Hardware changes should be verified with serial logs for WiFi connection, `/ping`, wake detection, local command handling, upload JSON, and TTS playback. For local command privacy, confirm `查看温度/湿度/心率/血氧` do not trigger `/upload_audio`.

Typical manual tests:

- Local command: say `你好小智`, then `查看温度`; expect local TTS and no PC `/upload_audio` request.
- Cloud weather: say `你好小智`, then `查看杭州天气`; expect WAV upload, Tencent ASR text, QWeather reply, and ESP32 TTS.
- Current location: say `你好小智`, then `我在哪里`; expect WAV upload with GPS `lat/lon`, AMap reverse geocoding, and ESP32 TTS.
- Walking navigation: say `你好小智`, then `导航到万达广场`; expect WAV upload with GPS `lat/lon`, AMap walking route reply, ESP32 TTS, and a red route line in the web frontend realtime location page.
- Clear navigation: after a route is visible in the frontend, click `清除轨迹`; expect the blue GPS trail, red route line, and start/end route markers to disappear.
- Satellite map: click `切换卫星图`; expect satellite and road net layers to toggle.
- Train ticket: say `你好小智`, then `帮我查询今天泰安到枣庄的车票`; expect one voice reply if the Jisu API returns data, or a no-ticket-information reply if it returns `没有信息`.
- Fall warning: sharply move the MPU6050 enough to exceed `shake_delta_g >= 1.20f`; expect `跌倒警告`, no repeated warning within 5 seconds.
- Gas warning: raise MQ-2 raw ADC above `1600`; expect `当前有害气体浓度过高`, no repeated warning within 10 seconds.
- Continuous dialog: after one cloud weather reply, ask another city within 9 seconds without saying the wake word again.
- Idle timeout: wake the device and stay silent; after about 9 seconds, it should require `你好小智` again.

## Commit & Pull Request Guidelines

No Git history is available, so use concise imperative commit subjects, for example `Add continuous cloud dialog mode`. PRs should describe behavior changes, board and port tested, build result, relevant monitor logs, and any changes to WiFi, API endpoints, partition layout, `sdkconfig`, or external server behavior.

## Configuration Notes

Root `CMakeLists.txt` references `D:/ESP-Project/ESP-SR/esp-sr`; keep that path valid locally. Current firmware assumes local server IP `192.168.3.237` and WiFi credentials configured in code. Do not commit generated `build/` contents.

Key runtime constants in `components/VOICE_DIALOG/voice_dialog.c`:

- `VOICE_DIALOG_PLAY_VOLUME 100`
- `VOICE_DIALOG_MN_TIMEOUT_MS 9000`
- `VOICE_DIALOG_FREE_RECORD_MS 9000`
- `VOICE_DIALOG_SPEECH_END_MS 900`
- `VOICE_DIALOG_LOCAL_MATCH_GRACE_MS 2000`
- `VOICE_DIALOG_FALL_ALARM_DELTA_G 1.20f`
- `VOICE_DIALOG_FALL_ALARM_COOLDOWN_MS 5000`
- `VOICE_DIALOG_GAS_ALARM_THRESHOLD 1600`
- `VOICE_DIALOG_GAS_ALARM_COOLDOWN_MS 10000`

Known behavior: TTS playback pauses audio feeding into AFE so the assistant does not recognize its own speech. If occasional AFE empty-ringbuffer warnings appear around TTS playback, treat them as playback-side timing noise unless wake/command recognition fails afterward.

Known integration pitfalls:

- If route drawing works in the frontend but ESP32 does not speak, inspect the `/upload_audio` JSON length. ESP32 should receive a slim response without `route.polyline`; the full polyline belongs in `/navigation/current`.
- If ASR returns text with repeated wake words such as `帮我导航到这个，你好，小智，我在呢，导航到泰山`, destination extraction should use the last route prefix and clean noise words, producing `泰山`.
- After changing `simple_server.py`, restart the PC server; ESP32 will keep calling the old process until it is restarted.
- After pushing frontend changes, force-refresh the browser if GitHub Pages or the browser cache still serves old JavaScript.

Security note: Tencent ASR, QWeather, AMap, and Jisu keys are currently hardcoded in the PC server files under `D:\tmp\local_voice_server`. Move them to local config or environment variables before sharing the server code publicly.
