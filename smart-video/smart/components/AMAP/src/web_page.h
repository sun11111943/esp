#ifndef __WEB_PAGE_H__
#define WEB_PAGE_H__

#define WEB_PAGE_TEMPLATE \
"<!DOCTYPE html>\n" \
"<html lang=\"zh-CN\">\n" \
"<head>\n" \
"<meta charset=\"UTF-8\">\n" \
"<meta name=\"viewport\" content=\"width=device-width, initial-scale=1.0, user-scalable=no\">\n" \
"<title>ESP32-P4 Smart Hub</title>\n" \
"<style>\n" \
"@import url('https://fonts.googleapis.com/css2?family=Inter:wght@400;500;600;700&display=swap');\n" \
"* { margin:0; padding:0; box-sizing:border-box; -webkit-tap-highlight-color:transparent; }\n" \
":root {\n" \
"  --bg: #f0f4ff; --card: rgba(255,255,255,0.85); --card-solid: #fff;\n" \
"  --primary: #4f6ef7; --primary-light: #7b93fa; --primary-dark: #3a56d4;\n" \
"  --accent: #6c5ce7; --success: #00c48c; --warning: #ffb946; --danger: #ff6b6b;\n" \
"  --text: #1a1a2e; --text2: #6b7280; --text3: #9ca3af;\n" \
"  --shadow: 0 4px 24px rgba(79,110,247,0.08); --shadow-lg: 0 8px 32px rgba(79,110,247,0.12);\n" \
"  --radius: 16px; --radius-sm: 12px;\n" \
"}\n" \
"body { font-family:'Inter',-apple-system,'Segoe UI',sans-serif; background:var(--bg); overflow:hidden; height:100vh; color:var(--text); }\n" \
".tab-content { display:none; height:calc(100vh - 64px); overflow-y:auto; -webkit-overflow-scrolling:touch; }\n" \
".tab-content.active { display:flex; flex-direction:column; }\n" \
"/* Tab Bar */\n" \
"#tab-bar { position:fixed; bottom:0; left:0; right:0; height:64px; background:rgba(255,255,255,0.92); backdrop-filter:blur(20px); -webkit-backdrop-filter:blur(20px); display:flex; align-items:center; box-shadow:0 -4px 30px rgba(0,0,0,0.06); z-index:100; padding-bottom:env(safe-area-inset-bottom,0); }\n" \
".tab-btn { flex:1; display:flex; flex-direction:column; align-items:center; justify-content:center; border:none; background:none; color:var(--text3); font-size:10px; font-weight:600; cursor:pointer; transition:all 0.3s cubic-bezier(0.4,0,0.2,1); position:relative; padding:8px 0; letter-spacing:0.3px; }\n" \
".tab-btn.active { color:var(--primary); }\n" \
".tab-btn svg { width:24px; height:24px; margin-bottom:3px; fill:currentColor; transition:transform 0.3s cubic-bezier(0.4,0,0.2,1); }\n" \
".tab-btn.active svg { transform:scale(1.1); }\n" \
".tab-btn::after { content:''; position:absolute; top:0; left:50%%; transform:translateX(-50%%) scaleX(0); width:32px; height:3px; background:linear-gradient(135deg,var(--primary),var(--accent)); border-radius:0 0 4px 4px; transition:transform 0.3s cubic-bezier(0.4,0,0.2,1); }\n" \
".tab-btn.active::after { transform:translateX(-50%%) scaleX(1); }\n" \
"/* Map Tab */\n" \
"#nav-search { padding:10px 14px; background:rgba(255,255,255,0.9); backdrop-filter:blur(16px); -webkit-backdrop-filter:blur(16px); display:flex; gap:8px; z-index:10; }\n" \
"#nav-search input { flex:1; padding:10px 14px; border:1.5px solid rgba(79,110,247,0.15); border-radius:var(--radius-sm); font-size:0.88em; outline:none; background:rgba(255,255,255,0.8); transition:all 0.3s; color:var(--text); }\n" \
"#nav-search input:focus { border-color:var(--primary); box-shadow:0 0 0 3px rgba(79,110,247,0.12); }\n" \
"#nav-search input::placeholder { color:var(--text3); }\n" \
"#nav-search .nav-btn { padding:10px 14px; border:none; border-radius:var(--radius-sm); font-size:0.82em; font-weight:600; cursor:pointer; white-space:nowrap; transition:all 0.2s; letter-spacing:0.3px; }\n" \
"#nav-search .btn-search { background:linear-gradient(135deg,var(--primary),var(--accent)); color:#fff; box-shadow:0 2px 8px rgba(79,110,247,0.3); }\n" \
"#nav-search .btn-search:active { transform:scale(0.96); }\n" \
"#nav-search .btn-locate { background:linear-gradient(135deg,var(--success),#00e6a0); color:#fff; box-shadow:0 2px 8px rgba(0,196,140,0.3); }\n" \
"#nav-search .btn-locate:active { transform:scale(0.96); }\n" \
"#nav-search .btn-clear { background:rgba(0,0,0,0.04); color:var(--text2); border:1.5px solid rgba(0,0,0,0.06); }\n" \
"#map-container { flex:1; min-height:0; }\n" \
"#map-status-bar { padding:8px 16px; background:var(--card); backdrop-filter:blur(12px); border-top:1px solid rgba(0,0,0,0.04); display:flex; align-items:center; justify-content:space-between; font-size:0.78em; }\n" \
"#map-status-bar .coords { color:var(--text2); }\n" \
"#map-status-bar .coords span { font-weight:700; color:var(--primary); font-variant-numeric:tabular-nums; }\n" \
"#map-status { font-weight:600; font-size:0.82em; }\n" \
"#nav-info { display:grid; grid-template-columns:repeat(4,1fr); gap:1px; padding:0; background:rgba(0,0,0,0.04); }\n" \
".info-item { text-align:center; padding:10px 6px; background:var(--card-solid); }\n" \
".info-label { font-size:0.65em; color:var(--text3); font-weight:600; text-transform:uppercase; letter-spacing:0.5px; margin-bottom:3px; }\n" \
".info-value { font-size:0.95em; font-weight:700; color:var(--text); font-variant-numeric:tabular-nums; }\n" \
"#nav-steps { max-height:160px; overflow-y:auto; background:var(--card-solid); border-top:1px solid rgba(0,0,0,0.04); padding:8px 14px; font-size:0.82em; color:var(--text2); }\n" \
"/* Fall Alert */\n" \
"#fall-alert { display:none; position:fixed; top:0; left:0; right:0; z-index:200; padding:14px 44px 14px 18px; background:linear-gradient(135deg,#ff4757,#ff6b6b); color:#fff; text-align:center; font-size:1em; font-weight:700; box-shadow:0 4px 20px rgba(255,71,87,0.4); animation:alertPulse 1.5s ease-in-out infinite; letter-spacing:0.5px; }\n" \
"@keyframes alertPulse { 0%%,100%% { opacity:1; transform:translateY(0); } 50%% { opacity:0.92; transform:translateY(-1px); } }\n" \
"#fall-alert .alert-close { position:absolute; right:12px; top:50%%; transform:translateY(-50%%); background:rgba(255,255,255,0.2); border:none; color:#fff; width:28px; height:28px; border-radius:50px; font-size:1.2em; cursor:pointer; display:flex; align-items:center; justify-content:center; }\n" \
"/* Sensor Tab */\n" \
"#sensor-header { padding:16px 18px 12px; background:linear-gradient(135deg,var(--primary),var(--accent)); color:#fff; }\n" \
"#sensor-header h1 { font-size:1.15em; font-weight:700; letter-spacing:0.3px; }\n" \
"#sensor-header .sensor-subtitle { font-size:0.75em; opacity:0.8; margin-top:2px; font-weight:500; }\n" \
"#sensor-grid { display:grid; grid-template-columns:repeat(2,1fr); gap:12px; padding:14px; flex:1; overflow-y:auto; }\n" \
".sensor-card { background:var(--card-solid); border-radius:var(--radius); padding:16px; position:relative; overflow:hidden; box-shadow:var(--shadow); transition:transform 0.2s, box-shadow 0.2s; }\n" \
".sensor-card:active { transform:scale(0.97); }\n" \
".sensor-card::before { content:''; position:absolute; top:0; left:0; right:0; height:3px; background:linear-gradient(90deg,var(--success),var(--success)); border-radius:var(--radius) var(--radius) 0 0; transition:background 0.3s; }\n" \
".sensor-card .card-icon { width:36px; height:36px; border-radius:10px; display:flex; align-items:center; justify-content:center; margin-bottom:10px; font-size:18px; }\n" \
".sensor-card .card-title { font-size:0.72em; color:var(--text3); font-weight:600; text-transform:uppercase; letter-spacing:0.8px; margin-bottom:6px; }\n" \
".sensor-card .card-value { font-size:1.35em; font-weight:700; color:var(--text); font-variant-numeric:tabular-nums; line-height:1.1; }\n" \
".sensor-card .card-sub { font-size:0.7em; color:var(--text3); margin-top:5px; font-weight:500; }\n" \
".sensor-card .card-bar { position:absolute; bottom:0; left:0; right:0; height:3px; background:rgba(0,0,0,0.04); }\n" \
".sensor-card .card-bar-fill { height:100%%; background:linear-gradient(90deg,var(--success),var(--success)); border-radius:0 3px 0 0; transition:width 0.6s cubic-bezier(0.4,0,0.2,1), background 0.3s; width:0; }\n" \
"/* Card icon backgrounds */\n" \
"#card-temp .card-icon { background:rgba(255,107,107,0.1); color:#ff6b6b; }\n" \
"#card-humidity .card-icon { background:rgba(79,110,247,0.1); color:#4f6ef7; }\n" \
"#card-smoke .card-icon { background:rgba(255,185,70,0.1); color:#ffb946; }\n" \
"#card-heart .card-icon { background:rgba(255,71,87,0.1); color:#ff4757; }\n" \
"#card-motion .card-icon { background:rgba(108,92,231,0.1); color:#6c5ce7; }\n" \
"#card-presence .card-icon { background:rgba(0,196,140,0.1); color:#00c48c; }\n" \
"#card-accel .card-icon { background:rgba(79,110,247,0.1); color:#4f6ef7; }\n" \
"#card-gyro .card-icon { background:rgba(0,196,140,0.1); color:#00c48c; }\n" \
"/* Responsive */\n" \
"@media (min-width:480px) { #sensor-grid { grid-template-columns:repeat(2,1fr); gap:14px; padding:16px; } }\n" \
"@media (max-width:350px) { #sensor-grid { gap:10px; padding:10px; } .sensor-card { padding:12px; } }\n" \
"/* Scrollbar */\n" \
"::-webkit-scrollbar { width:4px; }\n" \
"::-webkit-scrollbar-track { background:transparent; }\n" \
"::-webkit-scrollbar-thumb { background:rgba(0,0,0,0.12); border-radius:4px; }\n" \
"/* Camera Tab */\n" \
"#camera-header { padding:12px 18px; background:linear-gradient(135deg,var(--primary),var(--accent)); color:#fff; display:flex; align-items:center; justify-content:space-between; }\n" \
"#camera-header h1 { font-size:1.05em; font-weight:700; letter-spacing:0.3px; }\n" \
"#camera-header .cam-status { display:flex; align-items:center; gap:6px; font-size:0.75em; font-weight:500; }\n" \
"#camera-header .cam-dot { width:8px; height:8px; border-radius:50%%; background:#ff4757; transition:background 0.3s; }\n" \
"#camera-header .cam-dot.connected { background:#00c48c; box-shadow:0 0 6px rgba(0,196,140,0.5); }\n" \
"#camera-view { flex:1; display:flex; align-items:center; justify-content:center; background:#000; min-height:0; position:relative; }\n" \
"#camera-view img { max-width:100%%; max-height:100%%; object-fit:contain; }\n" \
"#camera-view .cam-loading { position:absolute; color:var(--text3); font-size:0.9em; text-align:center; }\n" \
"#camera-view .cam-loading .spinner { width:32px; height:32px; border:3px solid rgba(255,255,255,0.1); border-top-color:var(--primary); border-radius:50%%; animation:spin 1s linear infinite; margin:0 auto 10px; }\n" \
"@keyframes spin { to { transform:rotate(360deg); } }\n" \
"#camera-controls { display:flex; gap:1px; background:rgba(0,0,0,0.04); }\n" \
".cam-btn { flex:1; display:flex; flex-direction:column; align-items:center; justify-content:center; gap:4px; padding:14px 8px; border:none; background:var(--card-solid); color:var(--text2); font-size:0.72em; font-weight:600; cursor:pointer; transition:all 0.2s; }\n" \
".cam-btn:active { background:rgba(79,110,247,0.08); color:var(--primary); }\n" \
".cam-btn svg { width:20px; height:20px; fill:currentColor; }\n" \
"</style>\n" \
"</head>\n" \
"<body>\n" \
"<div id=\"fall-alert\">\n" \
"  <span>&#9888; 检测到剧烈晃动 - 可能摔倒</span>\n" \
"  <button class=\"alert-close\" onclick=\"dismissAlert()\">&times;</button>\n" \
"</div>\n" \
"<div id=\"tab-map\" class=\"tab-content active\">\n" \
"  <div id=\"nav-search\">\n" \
"    <input id=\"nav-search-input\" type=\"text\" placeholder=\"搜索目的地...\" />\n" \
"    <button class=\"nav-btn btn-search\" onclick=\"startNav()\">搜索</button>\n" \
"    <button class=\"nav-btn btn-locate\" onclick=\"centerDevice()\">定位</button>\n" \
"    <button class=\"nav-btn btn-clear\" onclick=\"clearNav()\">清除</button>\n" \
"  </div>\n" \
"  <div id=\"map-container\"></div>\n" \
"  <div id=\"map-status-bar\">\n" \
"    <div class=\"coords\">Lat <span id=\"map-lat\">--</span> &nbsp;Lng <span id=\"map-lng\">--</span></div>\n" \
"    <div id=\"map-status\" style=\"color:var(--text3)\">Connecting...</div>\n" \
"  </div>\n" \
"  <div id=\"nav-info\">\n" \
"    <div class=\"info-item\">\n" \
"      <div class=\"info-label\">距离</div>\n" \
"      <div class=\"info-value\" id=\"nav-distance\">--</div>\n" \
"    </div>\n" \
"    <div class=\"info-item\">\n" \
"      <div class=\"info-label\">方向</div>\n" \
"      <div class=\"info-value\" id=\"nav-direction\">--</div>\n" \
"    </div>\n" \
"    <div class=\"info-item\">\n" \
"      <div class=\"info-label\">加速度</div>\n" \
"      <div class=\"info-value\" id=\"nav-accel\">--</div>\n" \
"    </div>\n" \
"    <div class=\"info-item\">\n" \
"      <div class=\"info-label\">状态</div>\n" \
"      <div class=\"info-value\" id=\"nav-motion\">--</div>\n" \
"    </div>\n" \
"  </div>\n" \
"  <div id=\"nav-steps\"></div>\n" \
"</div>\n" \
"<div id=\"tab-sensors\" class=\"tab-content\">\n" \
"  <div id=\"sensor-header\">\n" \
"    <h1>传感器数据</h1>\n" \
"    <div class=\"sensor-subtitle\">实时环境与运动监测</div>\n" \
"  </div>\n" \
"  <div id=\"sensor-grid\">\n" \
"    <div class=\"sensor-card\" id=\"card-temp\">\n" \
"      <div class=\"card-icon\">\xF0\x9F\x8C\xA1</div>\n" \
"      <div class=\"card-title\">温度</div>\n" \
"      <div class=\"card-value\" id=\"sensor-temp\">--</div>\n" \
"      <div class=\"card-bar\"><div class=\"card-bar-fill\" id=\"bar-temp\"></div></div>\n" \
"    </div>\n" \
"    <div class=\"sensor-card\" id=\"card-humidity\">\n" \
"      <div class=\"card-icon\">\xF0\x9F\x92\xA7</div>\n" \
"      <div class=\"card-title\">湿度</div>\n" \
"      <div class=\"card-value\" id=\"sensor-humidity\">--</div>\n" \
"      <div class=\"card-bar\"><div class=\"card-bar-fill\" id=\"bar-humidity\"></div></div>\n" \
"    </div>\n" \
"    <div class=\"sensor-card\" id=\"card-smoke\">\n" \
"      <div class=\"card-icon\">\xF0\x9F\x94\xA5</div>\n" \
"      <div class=\"card-title\">烟雾</div>\n" \
"      <div class=\"card-value\" id=\"sensor-smoke\">--</div>\n" \
"      <div class=\"card-bar\"><div class=\"card-bar-fill\" id=\"bar-smoke\"></div></div>\n" \
"    </div>\n" \
"    <div class=\"sensor-card\" id=\"card-heart\">\n" \
"      <div class=\"card-icon\">\xE2\x9D\xA4\xEF\xB8\x8F</div>\n" \
"      <div class=\"card-title\">心率</div>\n" \
"      <div class=\"card-value\" id=\"sensor-heart\">--</div>\n" \
"      <div class=\"card-sub\" id=\"sensor-spo2-sub\">血氧: --</div>\n" \
"      <div class=\"card-bar\"><div class=\"card-bar-fill\" id=\"bar-heart\"></div></div>\n" \
"    </div>\n" \
"    <div class=\"sensor-card\" id=\"card-motion\">\n" \
"      <div class=\"card-icon\">\xF0\x9F\x8F\x83</div>\n" \
"      <div class=\"card-title\">运动状态</div>\n" \
"      <div class=\"card-value\" id=\"sensor-motion\">--</div>\n" \
"      <div class=\"card-bar\"><div class=\"card-bar-fill\" id=\"bar-motion\"></div></div>\n" \
"    </div>\n" \
"    <div class=\"sensor-card\" id=\"card-presence\">\n" \
"      <div class=\"card-icon\">\xF0\x9F\x91\xA4</div>\n" \
"      <div class=\"card-title\">人体感应</div>\n" \
"      <div class=\"card-value\" id=\"sensor-presence\">--</div>\n" \
"      <div class=\"card-bar\"><div class=\"card-bar-fill\" id=\"bar-presence\"></div></div>\n" \
"    </div>\n" \
"    <div class=\"sensor-card\" id=\"card-accel\">\n" \
"      <div class=\"card-icon\">\xE2\x9A\xA1</div>\n" \
"      <div class=\"card-title\">加速度</div>\n" \
"      <div class=\"card-value\" id=\"sensor-accel\">--</div>\n" \
"      <div class=\"card-sub\" id=\"sensor-accel-xyz\">X:-- Y:-- Z:--</div>\n" \
"      <div class=\"card-bar\"><div class=\"card-bar-fill\" id=\"bar-accel\"></div></div>\n" \
"    </div>\n" \
"    <div class=\"sensor-card\" id=\"card-gyro\">\n" \
"      <div class=\"card-icon\">\xF0\x9F\x92\xAB</div>\n" \
"      <div class=\"card-title\">陀螺仪</div>\n" \
"      <div class=\"card-value\" id=\"sensor-gyro\">--</div>\n" \
"      <div class=\"card-sub\" id=\"sensor-gyro-xyz\">X:-- Y:-- Z:--</div>\n" \
"      <div class=\"card-bar\"><div class=\"card-bar-fill\" id=\"bar-gyro\"></div></div>\n" \
"    </div>\n" \
"  </div>\n" \
"</div>\n" \
"<div id=\"tab-camera\" class=\"tab-content\">\n" \
"  <div id=\"camera-header\">\n" \
"    <h1>实时监控</h1>\n" \
"    <div class=\"cam-status\"><div class=\"cam-dot\" id=\"cam-dot\"></div><span id=\"cam-status-text\">未连接</span></div>\n" \
"  </div>\n" \
"  <div id=\"camera-view\">\n" \
"    <div class=\"cam-loading\" id=\"cam-loading\">\n" \
"      <div class=\"spinner\"></div>\n" \
"      <div>正在连接摄像头...</div>\n" \
"    </div>\n" \
"    <img id=\"cam-stream\" style=\"display:none\" />\n" \
"  </div>\n" \
"  <div id=\"camera-controls\">\n" \
"    <button class=\"cam-btn\" onclick=\"camFullscreen()\">\n" \
"      <svg viewBox=\"0 0 24 24\"><path d=\"M7 14H5v5h5v-2H7v-3zm-2-4h2V7h3V5H5v5zm12 7h-3v2h5v-5h-2v3zM14 5v2h3v3h2V5h-5z\"/></svg>\n" \
"      全屏\n" \
"    </button>\n" \
"    <button class=\"cam-btn\" onclick=\"camScreenshot()\">\n" \
"      <svg viewBox=\"0 0 24 24\"><path d=\"M21 19V5c0-1.1-.9-2-2-2H5c-1.1 0-2 .9-2 2v14c0 1.1.9 2 2 2h14c1.1 0 2-.9 2-2zM8.5 13.5l2.5 3.01L14.5 12l4.5 6H5l3.5-4.5z\"/></svg>\n" \
"      截图\n" \
"    </button>\n" \
"    <button class=\"cam-btn\" onclick=\"camRefresh()\">\n" \
"      <svg viewBox=\"0 0 24 24\"><path d=\"M17.65 6.35C16.2 4.9 14.21 4 12 4c-4.42 0-7.99 3.58-7.99 8s3.57 8 7.99 8c3.73 0 6.84-2.55 7.73-6h-2.08c-.82 2.33-3.04 4-5.65 4-3.31 0-6-2.69-6-6s2.69-6 6-6c1.66 0 3.14.69 4.22 1.78L13 11h7V4l-2.35 2.35z\"/></svg>\n" \
"      刷新\n" \
"    </button>\n" \
"  </div>\n" \
"</div>\n" \
"<div id=\"tab-bar\">\n" \
"  <button class=\"tab-btn active\" data-tab=\"map\" onclick=\"switchTab('map')\">\n" \
"    <svg viewBox=\"0 0 24 24\"><path d=\"M12 2C8.13 2 5 5.13 5 9c0 5.25 7 13 7 13s7-7.75 7-13c0-3.87-3.13-7-7-7zm0 9.5c-1.38 0-2.5-1.12-2.5-2.5s1.12-2.5 2.5-2.5 2.5 1.12 2.5 2.5-1.12 2.5-2.5 2.5z\"/></svg>\n" \
"    地图导航\n" \
"  </button>\n" \
"  <button class=\"tab-btn\" data-tab=\"sensors\" onclick=\"switchTab('sensors')\">\n" \
"    <svg viewBox=\"0 0 24 24\"><path d=\"M19 3H5c-1.1 0-2 .9-2 2v14c0 1.1.9 2 2 2h14c1.1 0 2-.9 2-2V5c0-1.1-.9-2-2-2zm-7 14c-3.31 0-6-2.69-6-6s2.69-6 6-6 6 2.69 6 6-2.69 6-6 6zm0-10c-2.21 0-4 1.79-4 4s1.79 4 4 4 4-1.79 4-4-1.79-4-4-4z\"/></svg>\n" \
"    传感器\n" \
"  </button>\n" \
"  <button class=\"tab-btn\" data-tab=\"camera\" onclick=\"switchTab('camera')\">\n" \
"    <svg viewBox=\"0 0 24 24\"><path d=\"M17 10.5V7c0-.55-.45-1-1-1H4c-.55 0-1 .45-1 1v10c0 .55.45 1 1 1h12c.55 0 1-.45 1-1v-3.5l4 4v-11l-4 4z\"/></svg>\n" \
"    摄像头\n" \
"  </button>\n" \
"</div>\n" \
"<script>\n" \
"var JS_KEY = '%s';\n" \
"window._AMapSecurityConfig = { securityJsCode:'%s' };\n" \
"var script = document.createElement('script');\n" \
"script.src = 'https://webapi.amap.com/maps?v=2.0&key=' + JS_KEY + '&plugin=AMap.Driving,AMap.PlaceSearch,AMap.AutoComplete,AMap.Geocoder';\n" \
"script.onload = function() { initApp(); };\n" \
"document.head.appendChild(script);\n" \
"var mainMap, mapMarker, destMarker, driving, placeSearch, autoComp;\n" \
"var devicePos = null, destPos = null, gpsValid = false;\n" \
"var currentTab = 'map';\n" \
"var sensorTimer = null, fallAlertDismissed = false;\n" \
"function initApp() {\n" \
"  mainMap = new AMap.Map('map-container', { zoom:15, center:[116.4074,39.9042], resizeEnable:true });\n" \
"  mapMarker = new AMap.Marker({ position:[116.4074,39.9042], title:'ESP32-P4', animation:'AMAP_ANIMATION_DROP' });\n" \
"  mapMarker.setMap(mainMap);\n" \
"  driving = new AMap.Driving({ map:mainMap, panel:'nav-steps', autoFitView:true });\n" \
"  placeSearch = new AMap.PlaceSearch();\n" \
"  autoComp = new AMap.AutoComplete({ input:'nav-search-input' });\n" \
"  autoComp.on('select', function(e) {\n" \
"    if (e.poi && e.poi.location) startNavigation(e.poi.location);\n" \
"  });\n" \
"  mainMap.on('rightclick', function(e) {\n" \
"    if (devicePos) startNavigation(e.lnglat);\n" \
"  });\n" \
"  setInterval(updatePos, 3000);\n" \
"  updatePos();\n" \
"  updateSensors();\n" \
"  sensorTimer = setInterval(updateSensors, 3000);\n" \
"  initCamera();\n" \
"}\n" \
"function switchTab(tab) {\n" \
"  currentTab = tab;\n" \
"  document.querySelectorAll('.tab-content').forEach(function(el) { el.classList.remove('active'); });\n" \
"  document.querySelectorAll('.tab-btn').forEach(function(el) { el.classList.remove('active'); });\n" \
"  document.getElementById('tab-' + tab).classList.add('active');\n" \
"  document.querySelector('[data-tab=\"' + tab + '\"]').classList.add('active');\n" \
"  setTimeout(function() {\n" \
"    if (tab === 'map' && mainMap) mainMap.resize();\n" \
"  }, 100);\n" \
"  if (tab === 'camera') { camStartStream(); } else { camStopStream(); }\n" \
"}\n" \
"function updatePos() {\n" \
"  fetch('/api/gps').then(function(r) { return r.json(); }).then(function(d) {\n" \
"    var pos = new AMap.LngLat(d.lng, d.lat);\n" \
"    var isGps = d.source === 'gps';\n" \
"    gpsValid = isGps;\n" \
"    devicePos = pos;\n" \
"    var color = isGps ? '#ff4757' : '#ffb946';\n" \
"    var pulse = isGps ? 'animation:pulse 2s infinite;' : '';\n" \
"    var content = '<div style=\"position:relative;\"><div style=\"background:' + color + ';width:16px;height:16px;border-radius:50%%;border:3px solid #fff;box-shadow:0 2px 8px rgba(0,0,0,0.2);' + pulse + '\"></div>';\n" \
"    if (isGps) content += '<div style=\"position:absolute;top:-4px;left:-4px;width:24px;height:24px;border-radius:50%%;background:' + color + ';opacity:0.2;animation:ping 1.5s infinite;\"></div>';\n" \
"    content += '</div>';\n" \
"    mapMarker.setPosition(pos); mapMarker.setContent(content);\n" \
"    document.getElementById('map-lat').textContent = d.lat.toFixed(6);\n" \
"    document.getElementById('map-lng').textContent = d.lng.toFixed(6);\n" \
"    var s = document.getElementById('map-status');\n" \
"    if (isGps) { s.textContent = 'GPS ' + new Date().toLocaleTimeString(); s.style.color = 'var(--success)'; }\n" \
"    else { s.textContent = 'Indoor'; s.style.color = 'var(--warning)'; }\n" \
"    if (destPos) updateNavInfo();\n" \
"  }).catch(function() {\n" \
"    var s = document.getElementById('map-status');\n" \
"    s.textContent = 'Offline'; s.style.color = 'var(--danger)';\n" \
"  });\n" \
"}\n" \
"function setBar(id, pct, color) {\n" \
"  var el = document.getElementById(id);\n" \
"  if (el) { el.style.width = Math.min(100, Math.max(0, pct)) + '%%'; el.style.background = 'linear-gradient(90deg,' + color + ',' + color + '88)'; }\n" \
"}\n" \
"function updateSensors() {\n" \
"  fetch('/api/sensors').then(function(r) { return r.json(); }).then(function(d) {\n" \
"    var shk = d.mpu6050.shake;\n" \
"    var mt = d.mpu6050.motion;\n" \
"    var ax = d.mpu6050.accel.x, ay = d.mpu6050.accel.y, az = d.mpu6050.accel.z;\n" \
"    var gx = d.mpu6050.gyro.x, gy = d.mpu6050.gyro.y, gz = d.mpu6050.gyro.z;\n" \
"    var accelMag = Math.sqrt(ax*ax + ay*ay + az*az);\n" \
"    var gyroMag = Math.sqrt(gx*gx + gy*gy + gz*gz);\n" \
"    /* Fall alert */\n" \
"    if (shk && mt >= 2 && !fallAlertDismissed) {\n" \
"      document.getElementById('fall-alert').style.display = 'block';\n" \
"    } else if (!shk || mt < 2) {\n" \
"      document.getElementById('fall-alert').style.display = 'none';\n" \
"      fallAlertDismissed = false;\n" \
"    }\n" \
"    /* Map tab motion info */\n" \
"    var accelEl = document.getElementById('nav-accel');\n" \
"    if (accelEl) { accelEl.textContent = accelMag.toFixed(2) + 'g'; accelEl.style.color = accelMag > 1.5 ? 'var(--danger)' : 'var(--success)'; }\n" \
"    var motionEl = document.getElementById('nav-motion');\n" \
"    if (motionEl) { motionEl.textContent = mt===0?'静止':mt===1?'轻微':'剧烈'; motionEl.style.color = mt===0?'var(--success)':mt===1?'var(--warning)':'var(--danger)'; }\n" \
"    /* Sensor cards */\n" \
"    var t = d.dht11.temperature, h = d.dht11.humidity;\n" \
"    var tc = t>=15&&t<=30?'var(--success)':t<=40?'var(--warning)':'var(--danger)';\n" \
"    setVal('card-temp','sensor-temp', t.toFixed(1)+'\\u00B0C', tc); setBar('bar-temp', (t/50)*100, tc);\n" \
"    var hc = h>=30&&h<=70?'var(--success)':'var(--warning)';\n" \
"    setVal('card-humidity','sensor-humidity', h.toFixed(1)+'%%', hc); setBar('bar-humidity', h, hc);\n" \
"    var sm = d.mq2.raw_smoke;\n" \
"    var smc = sm<300?'var(--success)':sm<600?'var(--warning)':'var(--danger)';\n" \
"    setVal('card-smoke','sensor-smoke', sm, smc); setBar('bar-smoke', (sm/1023)*100, smc);\n" \
"    var hr = d.max30102.heart_rate, sp = d.max30102.spO2, fg = d.max30102.finger;\n" \
"    var hrc = fg?(hr>=60&&hr<=100?'var(--success)':'var(--warning)'):'var(--text3)';\n" \
"    setVal('card-heart','sensor-heart', fg?hr+' BPM':'无手指', hrc); setBar('bar-heart', fg?hr:0, hrc);\n" \
"    var spEl = document.getElementById('sensor-spo2-sub');\n" \
"    if (spEl) { spEl.textContent = '血氧: '+(fg?sp+'%%':'--'); spEl.style.color = fg?(sp>=95?'var(--success)':sp>=90?'var(--warning)':'var(--danger)'):'var(--text3)'; }\n" \
"    var mtc = mt===0?'var(--success)':mt===1?'var(--warning)':'var(--danger)';\n" \
"    setVal('card-motion','sensor-motion', mt===0?'静止':mt===1?'轻微运动':'剧烈运动', mtc); setBar('bar-motion', mt*40, mtc);\n" \
"    var pr = d.ld2410b.presence;\n" \
"    setVal('card-presence','sensor-presence', pr?'有人':'无人', pr?'var(--success)':'var(--text3)'); setBar('bar-presence', pr?100:0, 'var(--success)');\n" \
"    var accc = accelMag<1.2?'var(--success)':accelMag<1.8?'var(--warning)':'var(--danger)';\n" \
"    setVal('card-accel','sensor-accel', accelMag.toFixed(2)+'g', accc); setBar('bar-accel', (accelMag/3)*100, accc);\n" \
"    var axyz = document.getElementById('sensor-accel-xyz');\n" \
"    if (axyz) axyz.textContent = 'X:'+ax.toFixed(2)+' Y:'+ay.toFixed(2)+' Z:'+az.toFixed(2);\n" \
"    var gc = gyroMag<50?'var(--success)':gyroMag<150?'var(--warning)':'var(--danger)';\n" \
"    setVal('card-gyro','sensor-gyro', gyroMag.toFixed(1)+'\\u00B0/s', gc); setBar('bar-gyro', (gyroMag/300)*100, gc);\n" \
"    var gxyz = document.getElementById('sensor-gyro-xyz');\n" \
"    if (gxyz) gxyz.textContent = 'X:'+gx.toFixed(1)+' Y:'+gy.toFixed(1)+' Z:'+gz.toFixed(1);\n" \
"  }).catch(function() {\n" \
"    ['temp','humidity','smoke','heart','motion','presence','accel','gyro'].forEach(function(n) {\n" \
"      setVal('card-'+n,'sensor-'+n,'Error','var(--danger)');\n" \
"    });\n" \
"  });\n" \
"}\n" \
"function setVal(cardId,valId,text,color) {\n" \
"  var v = document.getElementById(valId);\n" \
"  if (v) { v.textContent = text; v.style.color = color; }\n" \
"  var c = document.getElementById(cardId);\n" \
"  if (c) { var bar = c.querySelector('.card-bar-fill'); if (bar) bar.style.background = 'linear-gradient(90deg,' + color + ',' + color + '88)'; }\n" \
"  if (c) c.style.setProperty('--card-color', color);\n" \
"}\n" \
"function dismissAlert() {\n" \
"  document.getElementById('fall-alert').style.display = 'none';\n" \
"  fallAlertDismissed = true;\n" \
"}\n" \
"function startNav() {\n" \
"  var q = document.getElementById('nav-search-input').value;\n" \
"  if (!q) return;\n" \
"  placeSearch.search(q, function(status, result) {\n" \
"    if (status === 'complete' && result.poiList && result.poiList.pois.length > 0)\n" \
"      startNavigation(result.poiList.pois[0].location);\n" \
"  });\n" \
"}\n" \
"function startNavigation(end) {\n" \
"  if (!devicePos) return;\n" \
"  destPos = end;\n" \
"  if (destMarker) { destMarker.setMap(null); }\n" \
"  var pin = '<div style=\"display:flex;flex-direction:column;align-items:center;width:32px;pointer-events:none;\">' +\n" \
"    '<div style=\"width:22px;height:22px;background:linear-gradient(135deg,#4f6ef7,#6c5ce7);border-radius:50%%;border:3px solid #fff;box-shadow:0 2px 8px rgba(79,110,247,0.4);\"></div>' +\n" \
"    '<div style=\"width:0;height:0;border-left:10px solid transparent;border-right:10px solid transparent;border-top:14px solid #4f6ef7;margin-top:-1px;\"></div>' +\n" \
"    '</div>';\n" \
"  destMarker = new AMap.Marker({ position:end, content:pin, offset:new AMap.Pixel(-16,-34), zIndex:110 });\n" \
"  destMarker.setMap(mainMap);\n" \
"  driving.clear();\n" \
"  driving.search(devicePos, end, function(status, result) {\n" \
"    console.log('Driving:', status, result);\n" \
"    if (status === 'complete' && result.routes && result.routes.length > 0) {\n" \
"      updateNavInfo();\n" \
"    } else {\n" \
"      document.getElementById('nav-steps').innerHTML = '<div style=\"padding:10px;color:var(--danger);font-weight:500;\">路线规划失败: ' + status + '</div>';\n" \
"    }\n" \
"  });\n" \
"}\n" \
"function updateNavInfo() {\n" \
"  if (!devicePos || !destPos) return;\n" \
"  var dist = devicePos.distance(destPos);\n" \
"  var dir = getDirection(devicePos, destPos);\n" \
"  document.getElementById('nav-distance').textContent = dist>=1000?(dist/1000).toFixed(1)+' km':Math.round(dist)+' m';\n" \
"  document.getElementById('nav-direction').textContent = dir;\n" \
"}\n" \
"function getDirection(from, to) {\n" \
"  var rad = Math.atan2(to.lng-from.lng, to.lat-from.lat);\n" \
"  var deg = rad*180/Math.PI;\n" \
"  if (deg < 0) deg += 360;\n" \
"  var dirs = ['北','东北','东','东南','南','西南','西','西北'];\n" \
"  return dirs[Math.round(deg/45) %% 8];\n" \
"}\n" \
"function clearNav() {\n" \
"  driving.clear(); destPos = null;\n" \
"  if (destMarker) { destMarker.setMap(null); destMarker = null; }\n" \
"  document.getElementById('nav-search-input').value = '';\n" \
"  document.getElementById('nav-distance').textContent = '--';\n" \
"  document.getElementById('nav-direction').textContent = '--';\n" \
"  document.getElementById('nav-steps').innerHTML = '';\n" \
"}\n" \
"function centerDevice() { if (devicePos) mainMap.setCenter(devicePos); }\n" \
"var camStreamActive = false;\n" \
"var camErrorCount = 0;\n" \
"var camStreamEl = null;\n" \
"var camLoadingEl = null;\n" \
"var camDotEl = null;\n" \
"var camStatusTextEl = null;\n" \
"function initCamera() {\n" \
"  camStreamEl = document.getElementById('cam-stream');\n" \
"  camLoadingEl = document.getElementById('cam-loading');\n" \
"  camDotEl = document.getElementById('cam-dot');\n" \
"  camStatusTextEl = document.getElementById('cam-status-text');\n" \
"  camStreamEl.onload = function() {\n" \
"    camErrorCount = 0;\n" \
"    camStreamEl.style.display = 'block';\n" \
"    camLoadingEl.style.display = 'none';\n" \
"    camDotEl.classList.add('connected');\n" \
"    camStatusTextEl.textContent = '已连接';\n" \
"  };\n" \
"  camStreamEl.onerror = function() {\n" \
"    camErrorCount++;\n" \
"    if (camErrorCount >= 3) {\n" \
"      camStreamEl.style.display = 'none';\n" \
"      camLoadingEl.style.display = 'block';\n" \
"      camLoadingEl.querySelector('div:last-child').textContent = '摄像头未就绪';\n" \
"      camDotEl.classList.remove('connected');\n" \
"      camStatusTextEl.textContent = '未就绪';\n" \
"    }\n" \
"  };\n" \
"}\n" \
"function camStartStream() {\n" \
"  if (camStreamActive) return;\n" \
"  camStreamActive = true;\n" \
"  camStreamEl.src = '/stream';\n" \
"  camLoadingEl.style.display = 'block';\n" \
"  camStatusTextEl.textContent = '连接中...';\n" \
"}\n" \
"function camStopStream() {\n" \
"  if (!camStreamActive) return;\n" \
"  camStreamActive = false;\n" \
"  camStreamEl.src = '';\n" \
"  camStreamEl.style.display = 'none';\n" \
"  camLoadingEl.style.display = 'block';\n" \
"  camLoadingEl.querySelector('div:last-child').textContent = '正在连接摄像头...';\n" \
"  camDotEl.classList.remove('connected');\n" \
"  camStatusTextEl.textContent = '未连接';\n" \
"  camErrorCount = 0;\n" \
"}\n" \
"function camFullscreen() {\n" \
"  var el = document.getElementById('camera-view');\n" \
"  if (el.requestFullscreen) el.requestFullscreen();\n" \
"  else if (el.webkitRequestFullscreen) el.webkitRequestFullscreen();\n" \
"}\n" \
"function camScreenshot() {\n" \
"  if (!camStreamActive || !camStreamEl.naturalWidth) return;\n" \
"  var canvas = document.createElement('canvas');\n" \
"  canvas.width = camStreamEl.naturalWidth;\n" \
"  canvas.height = camStreamEl.naturalHeight;\n" \
"  canvas.getContext('2d').drawImage(camStreamEl, 0, 0);\n" \
"  var link = document.createElement('a');\n" \
"  link.download = 'screenshot_' + new Date().toISOString().replace(/[:.]/g,'-') + '.jpg';\n" \
"  link.href = canvas.toDataURL('image/jpeg', 0.92);\n" \
"  link.click();\n" \
"}\n" \
"function camRefresh() {\n" \
"  camStopStream();\n" \
"  setTimeout(camStartStream, 500);\n" \
"}\n" \
"</script>\n" \
"</body>\n" \
"</html>"

#endif
