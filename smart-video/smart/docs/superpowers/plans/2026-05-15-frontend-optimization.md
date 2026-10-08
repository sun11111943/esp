# ESP32 前端优化实施计划

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 将ESP32 Web前端改造为Tab标签页布局，新增传感器数据展示和增强导航功能

**Architecture:** 单HTML页面嵌入C头文件，底部3个Tab切换。后端新增 `/api/sensors` 接口，通过SensorBus收集所有传感器数据。

**Tech Stack:** ESP-IDF HTTP Server, 高德地图JS API v2.0, HTML/CSS/JavaScript (嵌入C字符串)

---

## 文件结构

| 文件 | 职责 |
|------|------|
| `components/AMAP/src/amap_service.c` | HTTP服务器 + GPS/传感器数据接口 |
| `components/AMAP/src/web_page.h` | 前端HTML/CSS/JS（嵌入C宏） |
| `components/AMAP/include/amap_service.h` | 公共API头文件（不修改） |
| `components/BSP/SENSOR_BUS/sensor_bus.h` | 传感器消息定义（不修改，仅参考） |

---

### Task 1: 后端 - 新增传感器数据存储和收集任务

**Files:**
- Modify: `components/AMAP/src/amap_service.c:1-236`

- [ ] **Step 1: 添加传感器数据存储变量**

在 `amap_service.c` 的静态变量区域（第23行 `s_default_lng` 之后）添加：

```c
/* Sensor data storage */
static float s_temperature = 0.0f;
static float s_humidity = 0.0f;
static int s_smoke_raw = 0;
static int32_t s_heart_rate = 0;
static int32_t s_spO2 = 0;
static bool s_finger_detected = false;
static bool s_shake_detected = false;
static uint8_t s_motion_status = 0;
static bool s_presence_detected = false;
```

- [ ] **Step 2: 添加传感器数据收集任务函数**

在 `amap_gps_task` 函数之后（第146行之后）添加：

```c
static void amap_sensor_task(void *arg)
{
    (void)arg;
    sensor_message_t msg;

    ESP_LOGI(TAG, "Sensor subscriber task started");

    while (s_running) {
        if (SensorBus_Receive(&msg, pdMS_TO_TICKS(1000)) == pdTRUE) {
            switch (msg.type) {
                case SENSOR_MESSAGE_DHT11:
                    s_temperature = msg.data.dht11.temperature_c;
                    s_humidity = msg.data.dht11.humidity_percent;
                    break;
                case SENSOR_MESSAGE_MQ2:
                    s_smoke_raw = msg.data.mq2.raw_smoke;
                    break;
                case SENSOR_MESSAGE_MAX30102:
                    s_heart_rate = msg.data.max30102.heart_rate;
                    s_spO2 = msg.data.max30102.spO2;
                    s_finger_detected = msg.data.max30102.finger_detected;
                    break;
                case SENSOR_MESSAGE_MPU6050:
                    s_shake_detected = msg.data.mpu6050.shake_detected;
                    s_motion_status = msg.data.mpu6050.motion_status;
                    break;
                case SENSOR_MESSAGE_LD2410B:
                    s_presence_detected = msg.data.ld2410b.presence_detected;
                    break;
                case SENSOR_MESSAGE_ATGM336H:
                    /* GPS handled by amap_gps_task */
                    break;
            }
        }
    }

    vTaskDelete(NULL);
}
```

- [ ] **Step 3: 添加 `/api/sensors` HTTP处理函数**

在 `api_gps_handler` 函数之后（第96行之后）添加：

```c
static esp_err_t api_sensors_handler(httpd_req_t *req)
{
    char buf[512];
    int len = snprintf(buf, sizeof(buf),
        "{\"dht11\":{\"temperature\":%.1f,\"humidity\":%.1f},"
        "\"mq2\":{\"raw_smoke\":%d},"
        "\"max30102\":{\"heart_rate\":%ld,\"spO2\":%ld,\"finger\":%s},"
        "\"mpu6050\":{\"shake\":%s,\"motion\":%u},"
        "\"ld2410b\":{\"presence\":%s},"
        "\"gps\":{\"lat\":%.6f,\"lng\":%.6f,\"valid\":%s}}",
        (double)s_temperature, (double)s_humidity,
        s_smoke_raw,
        (long)s_heart_rate, (long)s_spO2,
        s_finger_detected ? "true" : "false",
        s_shake_detected ? "true" : "false",
        (unsigned)s_motion_status,
        s_presence_detected ? "true" : "false",
        s_gcj_lat, s_gcj_lng,
        s_gps_valid ? "true" : "false");

    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    return httpd_resp_send(req, buf, len);
}
```

- [ ] **Step 4: 在 `amap_service_start` 中注册新接口和启动传感器任务**

修改 `amap_service_start` 函数，在 `xTaskCreate(amap_gps_task, ...)` 之后添加：

```c
xTaskCreate(amap_sensor_task, "amap_sensor", 4096, NULL, 4, NULL);
```

修改 `http_cfg.max_uri_handlers` 从 4 改为 8，并在 `httpd_register_uri_handler(s_server, &uri_api)` 之后添加：

```c
httpd_uri_t uri_sensors = {
    .uri = "/api/sensors",
    .method = HTTP_GET,
    .handler = api_sensors_handler,
    .user_ctx = NULL,
};
httpd_register_uri_handler(s_server, &uri_sensors);
```

- [ ] **Step 5: 编译验证**

Run: `idf.py build`
Expected: 编译成功，无错误

- [ ] **Step 6: 提交**

```bash
git add components/AMAP/src/amap_service.c
git commit -m "feat: add /api/sensors endpoint and sensor data collection task"
```

---

### Task 2: 前端 - 重写web_page.h为Tab布局

**Files:**
- Modify: `components/AMAP/src/web_page.h:1-141`

- [ ] **Step 1: 重写web_page.h**

将 `web_page.h` 的完整内容替换为以下代码。这是一个大文件，包含：
- CSS样式：底部Tab栏、传感器卡片、导航面板
- HTML结构：3个Tab内容区域
- JavaScript：Tab切换、传感器轮询、地图、导航增强

```c
#ifndef __WEB_PAGE_H__
#define __WEB_PAGE_H__

#define WEB_PAGE_TEMPLATE \
"<!DOCTYPE html>\n" \
"<html lang=\"zh-CN\">\n" \
"<head>\n" \
"<meta charset=\"UTF-8\">\n" \
"<meta name=\"viewport\" content=\"width=device-width, initial-scale=1.0, user-scalable=no\">\n" \
"<title>ESP32 Smart Monitor</title>\n" \
"<style>\n" \
"*{margin:0;padding:0;box-sizing:border-box}\n" \
"body{font-family:-apple-system,Helvetica,sans-serif;background:#f0f2f5;color:#333;height:100vh;display:flex;flex-direction:column;overflow:hidden}\n" \
"#header{padding:12px 16px;background:linear-gradient(135deg,#1890ff,#096dd9);color:#fff;display:flex;align-items:center;justify-content:space-between;flex-shrink:0}\n" \
"#header h1{font-size:1.1em;font-weight:600}\n" \
"#status{font-size:0.8em;background:rgba(255,255,255,0.2);padding:4px 10px;border-radius:12px}\n" \
"#content{flex:1;overflow:hidden;position:relative}\n" \
".tab-page{position:absolute;top:0;left:0;width:100%%;height:100%%;overflow-y:auto;display:none}\n" \
".tab-page.active{display:block}\n" \
"#tabbar{display:flex;background:#fff;border-top:1px solid #e8e8e8;flex-shrink:0;padding-bottom:env(safe-area-inset-bottom)}\n" \
".tab-item{flex:1;display:flex;flex-direction:column;align-items:center;padding:8px 0;color:#999;font-size:0.7em;cursor:pointer;transition:color 0.2s}\n" \
".tab-item.active{color:#1890ff}\n" \
".tab-item svg{width:22px;height:22px;margin-bottom:2px}\n" \
"#map-container{width:100%%;height:100%%}\n" \
".sensor-list{padding:12px}\n" \
".sensor-card{background:#fff;border-radius:12px;padding:16px;margin-bottom:10px;box-shadow:0 1px 4px rgba(0,0,0,0.06)}\n" \
".sensor-card-title{font-size:0.85em;color:#999;margin-bottom:8px;display:flex;align-items:center;gap:6px}\n" \
".sensor-card-title .icon{font-size:1.2em}\n" \
".sensor-card-value{font-size:1.4em;font-weight:600;color:#333}\n" \
".sensor-card-sub{font-size:0.85em;color:#666;margin-top:4px}\n" \
".sensor-card .status-good{color:#52c41a}\n" \
".sensor-card .status-warn{color:#faad14}\n" \
".sensor-card .status-danger{color:#ff4d4f}\n" \
"#nav-search{padding:12px;background:#fff;display:flex;gap:8px;box-shadow:0 1px 4px rgba(0,0,0,0.06)}\n" \
"#nav-search input{flex:1;padding:10px 14px;border:1px solid #ddd;border-radius:8px;font-size:0.9em;outline:none}\n" \
"#nav-search input:focus{border-color:#1890ff}\n" \
"#nav-search button{padding:10px 16px;background:#1890ff;color:#fff;border:none;border-radius:8px;font-size:0.9em;cursor:pointer}\n" \
"#nav-map{width:100%%;height:45vh}\n" \
"#nav-info{padding:12px 16px;background:#fff;border-top:1px solid #eee}\n" \
"#nav-dest{font-weight:600;margin-bottom:4px}\n" \
"#nav-dist{color:#1890ff;font-size:1.1em;margin-bottom:8px}\n" \
"#nav-steps{max-height:25vh;overflow-y:auto}\n" \
".nav-step{padding:8px 0;border-bottom:1px solid #f0f0f0;font-size:0.85em;display:flex;gap:8px}\n" \
".nav-step .num{background:#1890ff;color:#fff;width:20px;height:20px;border-radius:50%%;display:flex;align-items:center;justify-content:center;font-size:0.7em;flex-shrink:0}\n" \
".nav-step.current{background:#e6f7ff;border-radius:8px;padding:8px;margin:-8px 0;border:none}\n" \
"</style>\n" \
"</head>\n" \
"<body>\n" \
"<div id=\"header\">\n" \
"  <h1>ESP32 Smart Monitor</h1>\n" \
"  <div id=\"status\">Connecting...</div>\n" \
"</div>\n" \
"<div id=\"content\">\n" \
"  <div id=\"page-map\" class=\"tab-page active\">\n" \
"    <div id=\"map-container\"></div>\n" \
"  </div>\n" \
"  <div id=\"page-sensors\" class=\"tab-page\">\n" \
"    <div class=\"sensor-list\">\n" \
"      <div class=\"sensor-card\" id=\"card-dht11\">\n" \
"        <div class=\"sensor-card-title\"><span class=\"icon\">&#127777;</span> 温湿度传感器</div>\n" \
"        <div class=\"sensor-card-value\"><span id=\"s-temp\">--</span>&deg;C</div>\n" \
"        <div class=\"sensor-card-sub\">湿度: <span id=\"s-humi\">--</span>%%</div>\n" \
"      </div>\n" \
"      <div class=\"sensor-card\" id=\"card-mq2\">\n" \
"        <div class=\"sensor-card-title\"><span class=\"icon\">&#128168;</span> 烟雾传感器</div>\n" \
"        <div class=\"sensor-card-value\"><span id=\"s-smoke\">--</span></div>\n" \
"        <div class=\"sensor-card-sub\" id=\"s-smoke-status\">--</div>\n" \
"      </div>\n" \
"      <div class=\"sensor-card\" id=\"card-max\">\n" \
"        <div class=\"sensor-card-title\"><span class=\"icon\">&#10084;</span> 心率血氧</div>\n" \
"        <div class=\"sensor-card-value\"><span id=\"s-hr">--</span> bpm</div>\n" \
"        <div class=\"sensor-card-sub\">血氧: <span id=\"s-spo2">--</span>%% | <span id=\"s-finger\">--</span></div>\n" \
"      </div>\n" \
"      <div class=\"sensor-card\" id=\"card-mpu\">\n" \
"        <div class=\"sensor-card-title\"><span class=\"icon\">&#128260;</span> 运动传感器</div>\n" \
"        <div class=\"sensor-card-value\" id=\"s-motion\">--</div>\n" \
"        <div class=\"sensor-card-sub\">震动: <span id=\"s-shake\">--</span></div>\n" \
"      </div>\n" \
"      <div class=\"sensor-card\" id=\"card-ld\">\n" \
"        <div class=\"sensor-card-title\"><span class=\"icon\">&#128100;</span> 人体感应</div>\n" \
"        <div class=\"sensor-card-value\" id=\"s-presence\">--</div>\n" \
"      </div>\n" \
"      <div class=\"sensor-card\" id=\"card-gps\">\n" \
"        <div class=\"sensor-card-title\"><span class=\"icon\">&#128205;</span> GPS定位</div>\n" \
"        <div class=\"sensor-card-value\"><span id=\"s-lat\">--</span>, <span id=\"s-lng\">--</span></div>\n" \
"        <div class=\"sensor-card-sub\" id=\"s-gps-status\">--</div>\n" \
"      </div>\n" \
"    </div>\n" \
"  </div>\n" \
"  <div id=\"page-nav\" class=\"tab-page\">\n" \
"    <div id=\"nav-search\">\n" \
"      <input id=\"dest\" type=\"text\" placeholder=\"搜索目的地...\" />\n" \
"      <button onclick=\"startNav()\">导航</button>\n" \
"    </div>\n" \
"    <div id=\"nav-map\"></div>\n" \
"    <div id=\"nav-info\">\n" \
"      <div id=\"nav-dest\">未设置目的地</div>\n" \
"      <div id=\"nav-dist\"></div>\n" \
"      <div id=\"nav-steps\"></div>\n" \
"    </div>\n" \
"  </div>\n" \
"</div>\n" \
"<div id=\"tabbar\">\n" \
"  <div class=\"tab-item active\" onclick=\"switchTab('map')\">\n" \
"    <svg viewBox=\"0 0 24 24\" fill=\"currentColor\"><path d=\"M12 2C8.13 2 5 5.13 5 9c0 5.25 7 13 7 13s7-7.75 7-13c0-3.87-3.13-7-7-7zm0 9.5c-1.38 0-2.5-1.12-2.5-2.5s1.12-2.5 2.5-2.5 2.5 1.12 2.5 2.5-1.12 2.5-2.5 2.5z\"/></svg>\n" \
"    <span>地图</span>\n" \
"  </div>\n" \
"  <div class=\"tab-item\" onclick=\"switchTab('sensors')\">\n" \
"    <svg viewBox=\"0 0 24 24\" fill=\"currentColor\"><path d=\"M19 3H5c-1.1 0-2 .9-2 2v14c0 1.1.9 2 2 2h14c1.1 0 2-.9 2-2V5c0-1.1-.9-2-2-2zm-7 14c-3.31 0-6-2.69-6-6s2.69-6 6-6 6 2.69 6 6-2.69 6-6 6zm3-6c0 1.66-1.34 3-3 3s-3-1.34-3-3 1.34-3 3-3 3 1.34 3 3z\"/></svg>\n" \
"    <span>传感器</span>\n" \
"  </div>\n" \
"  <div class=\"tab-item\" onclick=\"switchTab('nav')\">\n" \
"    <svg viewBox=\"0 0 24 24\" fill=\"currentColor\"><path d=\"M21.71 11.29l-9-9c-.39-.39-1.02-.39-1.41 0l-9 9c-.39.39-.39 1.02 0 1.41l9 9c.39.39 1.02.39 1.41 0l9-9c.39-.38.39-1.01 0-1.41zM14 14.5V12h-4v3H8v-4c0-.55.45-1 1-1h5V7.5l3.5 3.5-3.5 3.5z\"/></svg>\n" \
"    <span>导航</span>\n" \
"  </div>\n" \
"</div>\n" \
"<script>\n" \
"var JS_KEY='%s';\n" \
"var s=document.createElement('script');\n" \
"s.src='https://webapi.amap.com/maps?v=2.0&key='+JS_KEY+'&plugin=AMap.Driving,AMap.PlaceSearch,AMap.AutoComplete,AMap.Geocoder';\n" \
"s.onload=function(){initAll()};\n" \
"document.head.appendChild(s);\n" \
"\n" \
"var mapMain,mapNav,markerMain,markerNav,driving,placeSearch,autoComp,geocoder;\n" \
"var devicePos=null,gpsValid=false,destPos=null,destName='',navResult=null;\n" \
"var sensorTimer=null,navTimer=null;\n" \
"\n" \
"function switchTab(name){\n" \
"  var pages=document.querySelectorAll('.tab-page');\n" \
"  var tabs=document.querySelectorAll('.tab-item');\n" \
"  pages.forEach(function(p){p.classList.remove('active')});\n" \
"  tabs.forEach(function(t){t.classList.remove('active')});\n" \
"  document.getElementById('page-'+name).classList.add('active');\n" \
"  tabs[['map','sensors','nav'].indexOf(name)].classList.add('active');\n" \
"  if(name==='map'&&mapMain)mapMain.resize();\n" \
"  if(name==='nav'&&mapNav)mapNav.resize();\n" \
"  if(name==='sensors'){startSensorPoll();stopNavPoll()}\n" \
"  else if(name==='nav'){startNavPoll();stopSensorPoll()}\n" \
"  else{stopSensorPoll();stopNavPoll()}\n" \
"}\n" \
"\n" \
"function startSensorPoll(){if(!sensorTimer){updateSensors();sensorTimer=setInterval(updateSensors,3000)}}\n" \
"function stopSensorPoll(){if(sensorTimer){clearInterval(sensorTimer);sensorTimer=null}}\n" \
"function startNavPoll(){if(!navTimer){updateNavPos();navTimer=setInterval(updateNavPos,3000)}}\n" \
"function stopNavPoll(){if(navTimer){clearInterval(navTimer);navTimer=null}}\n" \
"\n" \
"function initAll(){\n" \
"  mapMain=new AMap.Map('map-container',{zoom:15,center:[116.4074,39.9042],resizeEnable:true});\n" \
"  markerMain=new AMap.Marker({position:[116.4074,39.9042],title:'Device',animation:'AMAP_ANIMATION_DROP'});\n" \
"  markerMain.setMap(mapMain);\n" \
"  mapNav=new AMap.Map('nav-map',{zoom:15,center:[116.4074,39.9042],resizeEnable:true});\n" \
"  markerNav=new AMap.Marker({position:[116.4074,39.9042],title:'Device'});\n" \
"  markerNav.setMap(mapNav);\n" \
"  driving=new AMap.Driving({map:mapNav,panel:'nav-steps'});\n" \
"  placeSearch=new AMap.PlaceSearch();\n" \
"  autoComp=new AMap.AutoComplete({input:'dest'});\n" \
"  autoComp.on('select',function(e){if(e.poi&&e.poi.location)doNav(e.poi.location,e.poi.name)});\n" \
"  geocoder=new AMap.Geocoder();\n" \
"  mapNav.on('click',function(e){doNav(e.lnglat,'点击位置')});\n" \
"  setInterval(updateMainPos,3000);\n" \
"  updateMainPos();\n" \
"}\n" \
"\n" \
"function updateMainPos(){\n" \
"  fetch('/api/gps').then(function(r){return r.json()}).then(function(d){\n" \
"    var pos=new AMap.LngLat(d.lng,d.lat);\n" \
"    var isGps=d.source==='gps';\n" \
"    gpsValid=isGps;devicePos=pos;\n" \
"    markerMain.setPosition(pos);\n" \
"    markerMain.setContent('<div style=\"background:'+(isGps?'#ff4d4f':'#faad14')+';width:16px;height:16px;border-radius:50%%;border:3px solid #fff;box-shadow:0 0 6px rgba(0,0,0,0.3)\"></div>');\n" \
"    var st=document.getElementById('status');\n" \
"    st.textContent=isGps?'GPS '+new Date().toLocaleTimeString():'Indoor';\n" \
"    st.style.color=isGps?'#52c41a':'#faad14';\n" \
"  }).catch(function(){document.getElementById('status').textContent='Offline';document.getElementById('status').style.color='#ff4d4f'});\n" \
"}\n" \
"\n" \
"function updateSensors(){\n" \
"  fetch('/api/sensors').then(function(r){return r.json()}).then(function(d){\n" \
"    document.getElementById('s-temp').textContent=d.dht11.temperature.toFixed(1);\n" \
"    document.getElementById('s-humi').textContent=d.dht11.humidity.toFixed(1);\n" \
"    document.getElementById('s-smoke').textContent=d.mq2.raw_smoke;\n" \
"    var smokeSt=document.getElementById('s-smoke-status');\n" \
"    if(d.mq2.raw_smoke<300){smokeSt.textContent='正常';smokeSt.className='sensor-card-sub status-good'}\n" \
"    else if(d.mq2.raw_smoke<600){smokeSt.textContent='偏高';smokeSt.className='sensor-card-sub status-warn'}\n" \
"    else{smokeSt.textContent='危险';smokeSt.className='sensor-card-sub status-danger'}\n" \
"    if(d.max30102.finger){\n" \
"      document.getElementById('s-hr').textContent=d.max30102.heart_rate;\n" \
"      document.getElementById('s-spo2').textContent=d.max30102.spO2;\n" \
"      document.getElementById('s-finger').textContent='已检测';\n" \
"      document.getElementById('s-finger').className='status-good';\n" \
"    }else{\n" \
"      document.getElementById('s-hr').textContent='--';\n" \
"      document.getElementById('s-spo2').textContent='--';\n" \
"      document.getElementById('s-finger').textContent='未检测到手指';\n" \
"      document.getElementById('s-finger').className='status-warn';\n" \
"    }\n" \
"    var motionText='未知';\n" \
"    if(d.mpu6050.motion_status===0)motionText='静止';\n" \
"    else if(d.mpu6050.motion_status===1)motionText='轻微运动';\n" \
"    else motionText='剧烈运动';\n" \
"    document.getElementById('s-motion').textContent=motionText;\n" \
"    document.getElementById('s-shake').textContent=d.mpu6050.shake?'检测到震动':'无';\n" \
"    document.getElementById('s-shake').className=d.mpu6050.shake?'status-warn':'';\n" \
"    document.getElementById('s-presence').textContent=d.ld2410b.presence?'有人':'无人';\n" \
"    document.getElementById('s-presence').className=d.ld2410b.presence?'status-good':'status-warn';\n" \
"    document.getElementById('s-lat').textContent=d.gps.lat.toFixed(6);\n" \
"    document.getElementById('s-lng').textContent=d.gps.lng.toFixed(6);\n" \
"    document.getElementById('s-gps-status').textContent=d.gps.valid?'GPS有效':'GPS无效(室内定位)';\n" \
"    document.getElementById('s-gps-status').className='sensor-card-sub '+(d.gps.valid?'status-good':'status-warn');\n" \
"  }).catch(function(){});\n" \
"}\n" \
"\n" \
"function updateNavPos(){\n" \
"  fetch('/api/gps').then(function(r){return r.json()}).then(function(d){\n" \
"    var pos=new AMap.LngLat(d.lng,d.lat);\n" \
"    devicePos=pos;\n" \
"    markerNav.setPosition(pos);\n" \
"    if(destPos){\n" \
"      var dist=devicePos.distance(destPos);\n" \
"      var dir=getDirection(devicePos,destPos);\n" \
"      document.getElementById('nav-dist').textContent='距离: '+formatDist(dist)+' 方向: '+dir;\n" \
"    }\n" \
"  }).catch(function(){});\n" \
"}\n" \
"\n" \
"function getDirection(from,to){\n" \
"  var dx=to.lng-from.lng;var dy=to.lat-from.lat;\n" \
"  var angle=Math.atan2(dx,dy)*180/Math.PI;\n" \
"  if(angle<0)angle+=360;\n" \
"  if(angle<22.5||angle>=337.5)return '↑ 北';\n" \
"  if(angle<67.5)return '↗ 东北';\n" \
"  if(angle<112.5)return '→ 东';\n" \
"  if(angle<157.5)return '↘ 东南';\n" \
"  if(angle<202.5)return '↓ 南';\n" \
"  if(angle<247.5)return '↙ 西南';\n" \
"  if(angle<292.5)return '← 西';\n" \
"  return '↖ 西北';\n" \
"}\n" \
"\n" \
"function formatDist(m){return m>1000?(m/1000).toFixed(1)+'km':Math.round(m)+'m'}\n" \
"\n" \
"function startNav(){\n" \
"  var q=document.getElementById('dest').value;\n" \
"  if(!q)return;\n" \
"  placeSearch.search(q,function(status,result){\n" \
"    if(status==='complete'&&result.poiList&&result.poiList.pois.length>0){\n" \
"      var poi=result.poiList.pois[0];\n" \
"      doNav(poi.location,poi.name);\n" \
"    }\n" \
"  });\n" \
"}\n" \
"\n" \
"function doNav(endPos,name){\n" \
"  if(!devicePos)return;\n" \
"  destPos=endPos;destName=name||'目的地';\n" \
"  document.getElementById('nav-dest').textContent='目的地: '+destName;\n" \
"  driving.search(devicePos,endPos,function(status,result){\n" \
"    if(status==='complete'){\n" \
"      navResult=result;\n" \
"      var route=result.routes[0];\n" \
"      document.getElementById('nav-dist').textContent='距离: '+formatDist(route.distance)+' 预计: '+Math.round(route.time/60)+'分钟';\n" \
"      mapNav.setFitView();\n" \
"    }\n" \
"  });\n" \
"}\n" \
"\n"</script>\n" \
"</body>\n" \
"</html>"

#endif
```

- [ ] **Step 2: 编译验证**

Run: `idf.py build`
Expected: 编译成功，无错误

- [ ] **Step 3: 提交**

```bash
git add components/AMAP/src/web_page.h
git commit -m "feat: rewrite web page with tab layout, sensor cards, and enhanced navigation"
```

---

### Task 3: 集成测试

**Files:**
- No file changes

- [ ] **Step 1: 烧录到ESP32并测试**

Run: `idf.py -p PORT flash monitor`
Expected: 设备启动，WiFi连接成功，HTTP服务器启动

- [ ] **Step 2: 测试主页面**

在浏览器访问 `http://ESP32_IP/`：
- 页面显示3个底部Tab
- 默认显示地图Tab
- GPS标记显示在地图上

- [ ] **Step 3: 测试传感器页面**

点击"传感器"Tab：
- 6个传感器卡片显示
- 数据每3秒自动更新
- 温度、湿度、心率等数值正确显示

- [ ] **Step 4: 测试导航页面**

点击"导航"Tab：
- 搜索框输入地点名称，点击"导航"
- 地图显示驾车路线
- 显示距离、预计时间
- 分步导航指引列表显示
- 地图点击任意位置可直接导航

- [ ] **Step 5: 最终提交**

```bash
git add -A
git commit -m "feat: complete frontend optimization with tabs, sensors, and navigation"
```
