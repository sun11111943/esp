# Multimodal Guide System Architecture Discussion Summary

## Current Project Basis

The current `smart-yuyin` firmware already has a usable ESP32-P4 base:

- Wake word, continuous voice dialog, local commands, WAV upload, and ESP TTS playback.
- Local sensor collection for temperature, humidity, heart rate, SpO2, MQ-2 gas, MPU6050 motion, LD2410B presence, and ATGM336H GPS.
- Local safety alerts for sudden acceleration and gas threshold.
- PC server integration for ASR, weather, AMap navigation, train ticket lookup, and voice replies.
- Frontend support for GPS, sensor data, and navigation route display.

Reference projects:

- `D:\ESP-Project\smart` contains an ESP32-P4 camera MJPEG stream path based on SC2336, `esp_video`, V4L2, and hardware JPEG.
- `D:\ESP-Project\deeplearing\bushu\yolo11_seg_project` contains a YOLO11n-seg ESP-DL project. The current 320x320 INT8 `.espdl` segmentation model is documented at about 3 seconds per frame on ESP32-P4.

## Main Constraint

A single ESP32-P4 can be the system core, but it should not be expected to run all of these at full load at the same time:

- Continuous voice wake, recording, upload, and TTS.
- MIPI camera capture.
- JPEG or H.264 encoding.
- Continuous video streaming.
- YOLO segmentation inference.
- Cloud upload and frontend monitoring.

The main conflicts are:

- CPU scheduling between voice AFE/TTS and vision inference.
- PSRAM/cache/DMA bandwidth shared by camera frames, model tensors, audio buffers, and network buffers.
- Board ESP32-C6 WiFi/ESP-Hosted network bandwidth shared by voice upload, cloud data, frontend requests, and video stream.

Low-rate sensor collection, fall detection, gas alarm, and GPS parsing are not the main load. They are small-data, low-frequency tasks and can stay on P4 unless safety redundancy is required.

## Camera Plan

Switching from SC2336 to OV5647 is feasible, but the SC2336 reference code cannot be copied as-is.

Required work:

- Enable `CONFIG_CAMERA_OV5647` instead of `CONFIG_CAMERA_SC2336`.
- Use the official `esp_cam_sensor` OV5647 MIPI CSI driver.
- Start with low-risk formats such as RAW8 800x640 or 800x800.
- Avoid 1080p in the first integration.
- Keep camera streaming low frame rate and single-client.
- Pause or reduce video/vision work while voice recording, voice upload, or TTS playback is active.

For single-P4 stability, avoid continuous camera upload to cloud. Prefer local recognition and upload only structured results.

## Vision Recognition

The current YOLO11n-seg project is useful as a reference, but its segmentation path is heavy for real-time guidance on P4.

Current observed/documented behavior:

- Model: YOLO11n-seg, INT8 `.espdl`, 320x320 input.
- Model file size: about 3.27 MB.
- Inference speed: about 3 seconds per frame.
- Heavy work includes inference, DFL/NMS postprocess, mask generation, mask overlay, frame copy, and optional JPEG/WebSocket output.

Optimization priorities:

- Add profiling around frame copy, preprocess, model run, postprocess, mask overlay, and JPEG encoding.
- Try 256x256 or 224x224 input.
- Reduce classes to only the necessary categories, such as blind road and obstacle.
- Prefer detection over segmentation for the first stable version.
- Use ROI cropping, especially the lower part of the image where blind roads usually appear.
- Do not generate mask overlay or JPEG output unless needed for display.

## Detection vs Segmentation

Semantic/instance segmentation gives accurate blind-road shape and boundary, but it is slow and memory-heavy on ESP32-P4.

Object detection gives bounding boxes, not exact masks, but it is faster and more suitable for this project.

Detection can still support voice guidance:

- Blind road box left: "blind road is on the left, adjust left".
- Blind road box centered: "go straight".
- Blind road box right: "blind road is on the right, adjust right".
- No blind road for multiple frames: "blind road not detected, stop and confirm".
- Obstacle overlaps blind-road region: "obstacle ahead, stop or bypass".

Recommended local P4 strategy:

- Use object detection for blind-road region and obstacle recognition.
- Use screen partition rules and multi-frame smoothing.
- Trigger speech only when state changes or after a cooldown.

Segmentation can remain a PC/cloud-side enhancement or a separate advanced demo.

## Voice System Impact

Voice is the real-time priority. Current voice tasks use priority 5 and are pinned to both cores:

- `voice_feed` on Core 0.
- `voice_detect` on Core 1.

Vision tasks should remain lower priority. More importantly, a system-level scheduler should pause or reduce vision while voice is active:

- Wake word handling.
- Free speech recording.
- Audio upload.
- TTS playback.

Possible voice-side optimizations:

- Shorten recorded WAV by improving speech end/VAD behavior.
- Queue alarm TTS events instead of unconditionally interrupting regular replies.
- Avoid camera JPEG/H.264 transmission while audio upload is active.
- Keep emergency alarms higher priority than weather/navigation/train replies.

## Cloud and 4G Strategy

Do not upload camera video continuously by default.

Recommended normal upload:

- GPS.
- Sensor values.
- Safety event flags.
- Blind-road state.
- Obstacle state.
- Voice/navigation state.

Recommended video monitoring demo:

- Make it on-demand, not always-on.
- Trigger by family web page request or emergency event.
- Use low resolution and low bitrate.
- Example target: 320x240 or 640x360, 5-10 FPS, 300-800 kbps, 30-60 seconds.
- Pause YOLO or reduce inference rate during video streaming.

For first competition demonstration, the simplest "4G" path can be:

- P4 connects to a phone 4G hotspot or 4G CPE through the board ESP32-C6 WiFi.
- P4 streams to a PC/cloud server.
- The family page plays the server-relayed stream.

If using a physical 4G module:

- UART AT commands are suitable for SMS, calls, and emergency small-data upload.
- Do not use UART AT sockets for video in the first version.
- USB network or CPE-style 4G is better for real video streaming but is more complex.

## Optional ESP32-S3 Coprocessor

Adding ESP32-S3 can improve safety redundancy, but it is not required just to handle sensor load.

S3 is suitable for:

- Sensor collection.
- Fall detection.
- Gas alarm.
- GPS reading.
- 4G module control for SMS/call.
- Local emergency buzzer/vibration alarm.

S3 is not a drop-in replacement for the current P4 voice system unless additional audio hardware is added. S3 can run ESP-SR in software, but it needs its own microphone, codec/amplifier, model partitions, and TTS/playback path.

Recommended split if S3 is added:

- Normal sensor data: S3 -> UART -> P4 -> cloud.
- Emergency events: S3 -> 4G module -> SMS/call/minimal cloud report.
- Camera and vision: P4.
- Current voice system: keep on P4 initially.

This gives a safety fallback if P4 is busy with camera or vision.

## Recommended Single-P4 Version

If camera data is not continuously uploaded, single P4 is more realistic.

Always on:

- Voice wake/dialog.
- Sensors.
- GPS.
- Fall and gas alarms.
- Small cloud data upload.

Low frequency:

- Camera frame capture for blind-road detection.
- Object detection for blind road and obstacles.

On demand:

- Image upload.
- H.264/video monitoring.
- Large-model scene explanation via PC/cloud.

Do not run continuous video stream and continuous YOLO at the same time as voice upload/TTS.

## Recommended Implementation Roadmap

1. Keep the current P4 voice, sensor, GPS, PC server, and frontend functions stable.
2. Integrate OV5647 camera at low resolution and verify capture first.
3. Add local vision profiling before optimizing.
4. Convert the blind-road task from segmentation to object detection for local P4 guidance.
5. Implement blind-road left/center/right guidance speech with multi-frame smoothing and cooldown.
6. Upload structured recognition results instead of continuous camera data.
7. Add on-demand H.264 or low-rate video monitoring demo, pausing YOLO while active.
8. Add 4G SMS/call emergency path with AT commands.
9. Add S3 only if safety redundancy is needed, starting with sensors, GPS, alarms, and 4G control.

## Competition Positioning

A safer description is:

The system uses ESP32-P4 as the edge core for voice interaction, sensor fusion, GPS, low-frequency visual recognition, and emergency alerts. Cloud or PC services handle ASR, large-model scene understanding, map navigation, weather, train ticket lookup, and family monitoring. Video monitoring is on-demand through low-bitrate H.264/4G networking, while emergency SMS/calls are handled by a 4G module.

This avoids claiming that a single P4 runs high-rate video, YOLO segmentation, voice, and cloud monitoring continuously at the same time.
