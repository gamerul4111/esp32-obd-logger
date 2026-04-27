#include "web_server.h"
#include "shared_types.h"
#include "sd_logger.h"
#include "dtc_lookup.h"
#include "esp_log.h"
#include "esp_http_server.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <string.h>
#include <dirent.h>
#include <stdlib.h>

static const char *TAG = "WEB";

static httpd_handle_t s_server = nullptr;
static int            s_ws_fd  = -1;

// ── Embedded HTML Dashboard ───────────────────────────────────────────────
static const char INDEX_HTML[] =
"<!DOCTYPE html><html lang='ro'><head>"
"<meta charset='UTF-8'>"
"<meta name='viewport' content='width=device-width,initial-scale=1'>"
"<title>OBD Dashboard</title>"
"<style>"
"body{font-family:monospace;background:#111;color:#0f0;margin:0;padding:10px}"
"h1{color:#0ff;margin:0 0 6px}"
".topbar{display:flex;flex-wrap:wrap;gap:8px;align-items:center;margin-bottom:10px;"
"background:#1a1a1a;border:1px solid #333;border-radius:6px;padding:8px 12px}"
".titem{font-size:.8em;color:#aaa}"
".titem span{color:#0ff;font-weight:bold}"
".sd-ok{color:#0f0}.sd-err{color:#f00}"
".grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(170px,1fr));gap:8px}"
".card{background:#1a1a1a;border:1px solid #0f0;border-radius:6px;padding:10px}"
".lbl{color:#888;font-size:.75em}"
".val{font-size:1.5em;color:#0f0}"
".unit{color:#888;font-size:.8em}"
".ml{margin-top:12px;background:#1a1a1a;border:1px solid #ff0;border-radius:6px;padding:10px}"
".dtc{margin-top:12px;background:#1a1a1a;border:1px solid #f80;border-radius:6px;padding:10px}"
".dtc-ok{color:#0f0}.dtc-err{color:#f44;font-weight:bold}"
".sc{font-size:2em}.ano{color:#f00}.ok{color:#0f0}"
".mods{font-size:.72em;margin-top:4px;color:#aaa}"
"a.btn{display:inline-block;margin-top:12px;padding:8px 18px;background:#0f0;"
"color:#000;text-decoration:none;border-radius:4px;font-weight:bold}"
"#wst{color:#ff0;font-size:.75em}"
"</style></head><body>"
"<h1>ESP32-P4 OBD Logger</h1>"
"<div class='topbar'>"
"<div class='titem'>Ora: <span id='clk'>--:--:--</span></div>"
"<div class='titem'>WiFi: <span id='wst'>Connecting...</span></div>"
"<div class='titem'>SD: <span id='sdst'>--</span></div>"
"<div class='titem'>Spatiu: <span id='sdsz'>--</span></div>"
"</div>"
"<div class='grid'>"
"<div class='card'><div class='lbl'>RPM</div><div class='val' id='rpm'>--</div></div>"
"<div class='card'><div class='lbl'>Viteza</div><div class='val' id='spd'>--</div><span class='unit'>km/h</span></div>"
"<div class='card'><div class='lbl'>Temp Racire</div><div class='val' id='clt'>--</div><span class='unit'>°C</span></div>"
"<div class='card'><div class='lbl'>Throttle</div><div class='val' id='thr'>--</div><span class='unit'>%</span></div>"
"<div class='card'><div class='lbl'>Incarcare Motor</div><div class='val' id='ld'>--</div><span class='unit'>%</span></div>"
"<div class='card'><div class='lbl'>MAF</div><div class='val' id='maf'>--</div><span class='unit'>g/s</span></div>"
"<div class='card'><div class='lbl'>O2 Voltage</div><div class='val' id='o2'>--</div><span class='unit'>V</span></div>"
"<div class='card'><div class='lbl'>Temp Admisie</div><div class='val' id='iat'>--</div><span class='unit'>°C</span></div>"
"<div class='card'><div class='lbl'>Timing</div><div class='val' id='tim'>--</div><span class='unit'>°</span></div>"
"<div class='card'><div class='lbl'>Tensiune Bat.</div><div class='val' id='bat'>--</div><span class='unit'>V</span></div>"
"</div>"
"<div class='ml'>"
"<div class='lbl'>ML Anomalie Score</div>"
"<div class='sc' id='msc'>--</div>"
"<div id='mst'>Necalibrat</div>"
"<div class='mods'>RPM:<span id='sr'>-</span> "
"Temp:<span id='st2'>-</span> "
"Load:<span id='sl'>-</span> "
"Fuel:<span id='sf'>-</span> "
"Timing:<span id='stm'>-</span></div>"
"</div>"
"<div class='dtc' id='dtcbox'>"
"<div class='lbl'>Coduri DTC</div>"
"<div id='dtclist' style='font-size:.85em;margin-top:4px'>Astept date...</div>"
"</div>"
"<a class='btn' href='/download'>Download CSV</a>"
"<script>"
"setInterval(function(){"
"document.getElementById('clk').textContent=new Date().toLocaleTimeString('ro-RO');"
"},1000);"
"document.getElementById('clk').textContent=new Date().toLocaleTimeString('ro-RO');"
"var ws=new WebSocket('ws://'+location.host+'/ws');"
"ws.onopen=function(){document.getElementById('wst').textContent='Conectat';"
"document.getElementById('wst').style.color='#0f0';};"
"ws.onclose=function(){document.getElementById('wst').textContent='Deconectat';"
"document.getElementById('wst').style.color='#f00';"
"setTimeout(function(){location.reload();},3000);};"
"ws.onmessage=function(e){"
"var d=JSON.parse(e.data);"
"var f=function(id,v,dec){document.getElementById(id).textContent=v!==undefined?v.toFixed(dec):'--';};"
"f('rpm',d.rpm,0);f('spd',d.speed_kmh,0);f('clt',d.coolant_temp_c,1);"
"f('thr',d.throttle_pct,1);f('ld',d.engine_load_pct,1);f('maf',d.maf_g_s,2);"
"f('o2',d.o2_voltage_v,3);f('iat',d.intake_temp_c,1);f('tim',d.timing_advance_deg,1);"
"f('bat',d.battery_voltage_v,2);"
"if(d.sd){"
"var ss=document.getElementById('sdst');"
"if(d.sd.mounted){ss.textContent='OK';ss.className='sd-ok';}"
"else{ss.textContent='Lipsa';ss.className='sd-err';}"
"var used=d.sd.total_mb-d.sd.free_mb;"
"document.getElementById('sdsz').textContent="
"used+'MB / '+d.sd.total_mb+'MB';}"
"if(d.ml){"
"var sc=d.ml.anomaly_score.toFixed(3);"
"var el=document.getElementById('msc');"
"el.textContent=sc;el.className='sc '+(d.ml.is_anomaly?'ano':'ok');"
"document.getElementById('mst').textContent=d.ml.status;"
"document.getElementById('sr').textContent=d.ml.score_rpm.toFixed(2);"
"document.getElementById('st2').textContent=d.ml.score_temp.toFixed(2);"
"document.getElementById('sl').textContent=d.ml.score_load.toFixed(2);"
"document.getElementById('sf').textContent=d.ml.score_fuel.toFixed(2);"
"document.getElementById('stm').textContent=d.ml.score_timing.toFixed(2);"
"}"
"var dtcEl=document.getElementById('dtclist');"
"if(d.dtc!==undefined){"
"if(d.dtc.length===0){dtcEl.innerHTML='<span class=\\'dtc-ok\\'>Niciun cod DTC activ</span>';}"
"else{"
"var html='';"
"for(var j=0;j<d.dtc.length;j++){"
"html+='<div class=\\'dtc-err\\'>'+d.dtc[j].code"
"+(d.dtc[j].desc?(' — '+d.dtc[j].desc):'')+'</div>';}"
"dtcEl.innerHTML=html;}}"
"};"
"</script></body></html>";

// ── JSON helpers ──────────────────────────────────────────────────────────

static uint32_t g_json_call_cnt = 0;
static telemetry_t g_cached_snap = {};  // Cache for use if mutex times out
static ml_result_t g_cached_ml = {};
static dtc_data_t g_cached_dtc = {};

static int build_json(char *buf, int buf_len)
{
    g_json_call_cnt++;
    bool log_this = (g_json_call_cnt <= 5);
    
    // SNAPSHOT phase: try to acquire with SMALL timeout (10ms only!)
    // If can't acquire quickly, use cached data to avoid blocking web task
    telemetry_t snap = g_cached_snap;  // Start with cached version
    ml_result_t ml   = g_cached_ml;
    dtc_data_t  dtc  = g_cached_dtc;
    
    TickType_t timeout_10ms = pdMS_TO_TICKS(10);  // SMALL timeout
    uint32_t mutex_timeout_cnt = 0;
    
    // Try to get fresh telem data
    if (xSemaphoreTake(g_telem_mutex, timeout_10ms) == pdTRUE) {
        snap = g_telem;
        ml   = g_ml;
        g_cached_snap = g_telem;  // Update cache
        g_cached_ml = g_ml;
        xSemaphoreGive(g_telem_mutex);
    } else {
        mutex_timeout_cnt++;
        if (mutex_timeout_cnt <= 3 || mutex_timeout_cnt % 50 == 0) {
            ESP_LOGD(TAG, "Telem mutex timeout (using cache), timeouts=%lu", mutex_timeout_cnt);
        }
    }
    
    // Try to get fresh DTC data
    if (xSemaphoreTake(g_dtc_mutex, timeout_10ms) == pdTRUE) {
        dtc = g_dtc;
        g_cached_dtc = g_dtc;  // Update cache
        xSemaphoreGive(g_dtc_mutex);
    }
    
    bool     sd_ok  = false;
    uint64_t sd_tot = 0, sd_free = 0;
    sd_logger_get_info(&sd_ok, &sd_tot, &sd_free);

    if (log_this) {
        ESP_LOGI(TAG, "JSON build #%lu: RPM=%.0f valid=%d snap_src=%s", 
                 g_json_call_cnt, snap.rpm, snap.valid, 
                 mutex_timeout_cnt > 0 ? "cache" : "fresh");
    }

    // BUILD phase: no mutexes held - guaranteed to complete quickly
    int pos = snprintf(buf, (size_t)buf_len,
        "{\"rpm\":%.1f,\"speed_kmh\":%.1f,\"coolant_temp_c\":%.1f,"
        "\"throttle_pct\":%.1f,\"engine_load_pct\":%.1f,\"maf_g_s\":%.2f,"
        "\"o2_voltage_v\":%.3f,\"intake_temp_c\":%.1f,\"timing_advance_deg\":%.1f,"
        "\"battery_voltage_v\":%.2f,\"timestamp_ms\":%lu,\"o2_v2\":%.3f,"
        "\"sd\":{\"mounted\":%s,\"total_mb\":%llu,\"free_mb\":%llu},"
        "\"ml\":{\"anomaly_score\":%.3f,\"is_anomaly\":%s,\"calibrated\":%s,"
        "\"status\":\"%s\",\"score_rpm\":%.2f,\"score_temp\":%.2f,"
        "\"score_load\":%.2f,\"score_fuel\":%.2f,\"score_timing\":%.2f},"
        "\"dtc\":[",
        snap.rpm, snap.speed_kmh, snap.coolant_temp_c,
        snap.throttle_pct, snap.engine_load_pct, snap.maf_g_s,
        snap.o2_v1, snap.intake_temp_c, snap.timing_advance_deg,
        snap.battery_voltage_v, (unsigned long)snap.timestamp_ms, snap.o2_v2,
        sd_ok ? "true" : "false", sd_tot, sd_free,
        ml.anomaly_score, ml.is_anomaly ? "true" : "false",
        ml.calibrated ? "true" : "false", ml.status_str,
        ml.score_rpm, ml.score_temp, ml.score_load,
        ml.score_fuel, ml.score_timing);

    // Add DTC codes as JSON array
    if (dtc.count > 0) {
        for (uint8_t i = 0; i < dtc.count && pos < buf_len - 50; i++) {
            char code_str[8];
            dtc_to_str(dtc.codes[i], code_str);
            const char *desc = dtc_lookup(dtc.codes[i]);
            
            pos += snprintf(buf + pos, (size_t)(buf_len - pos),
                "%s{\"code\":\"%s\",\"desc\":\"%s\"}",
                i ? "," : "", code_str, desc ? desc : "unknown");
        }
    }

    pos += snprintf(buf + pos, (size_t)(buf_len - pos), "]}");
    
    if (pos >= buf_len - 20) {
        ESP_LOGW(TAG, "JSON buffer near overflow: pos=%d buf_len=%d", pos, buf_len);
    }
    
    return pos;
}

// ── Request Handlers ──────────────────────────────────────────────────────

static esp_err_t handler_index(httpd_req_t *req)
{
    ESP_LOGI(TAG, "Handler index called - serving HTML");
    httpd_resp_set_type(req, "text/html");
    esp_err_t ret = httpd_resp_send(req, INDEX_HTML, HTTPD_RESP_USE_STRLEN);
    ESP_LOGI(TAG, "HTML sent, ret=%d", ret);
    return ret;
}

static esp_err_t handler_data(httpd_req_t *req)
{
    char buf[1600];
    int  len = build_json(buf, (int)sizeof(buf));
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, buf, len);
}

static esp_err_t handler_download(httpd_req_t *req)
{
    // Find the latest predict_N.csv file
    char latest_file[512] = {0};
    uint32_t max_counter = 0;
    
    DIR *dir = opendir(SD_MOUNT_POINT);
    if (dir == nullptr) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR,
                            "Cannot open SD directory");
        return ESP_FAIL;
    }
    
    struct dirent *entry;
    while ((entry = readdir(dir)) != nullptr) {
        // Look for predict_N.csv files
        uint32_t counter = 0;
        if (sscanf(entry->d_name, "predict%lu.csv", (unsigned long*)&counter) == 1 ||
            sscanf(entry->d_name, "PREDICT%lu.CSV", (unsigned long*)&counter) == 1) {
            if (counter > max_counter) {
                max_counter = counter;
                snprintf(latest_file, sizeof(latest_file), SD_MOUNT_POINT "/%s", entry->d_name);
            }
        }
    }
    closedir(dir);
    
    if (max_counter == 0 || latest_file[0] == '\0') {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR,
                            "No predict CSV files found on SD card");
        return ESP_FAIL;
    }

    FILE *rf = fopen(latest_file, "r");
    if (rf == nullptr) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR,
                            "Cannot open latest CSV for reading");
        return ESP_FAIL;
    }

    httpd_resp_set_type(req, "text/csv");
    httpd_resp_set_hdr(req, "Content-Disposition",
                       "attachment; filename=\"predict_latest.csv\"");

    char  chunk[512];
    size_t n;
    while ((n = fread(chunk, 1, sizeof(chunk), rf)) > 0) {
        if (httpd_resp_send_chunk(req, chunk, (ssize_t)n) != ESP_OK) break;
    }
    fclose(rf);
    httpd_resp_send_chunk(req, nullptr, 0);
    return ESP_OK;
}

static esp_err_t handler_ws(httpd_req_t *req)
{
    ESP_LOGI(TAG, "WS handler called, method=%d", req->method);
    if (req->method == HTTP_GET) {
        s_ws_fd = httpd_req_to_sockfd(req);
        ESP_LOGI(TAG, "WebSocket client conectat, fd=%d", s_ws_fd);
        return ESP_OK;
    }
    // Drain any incoming frame (ping / text from client)
    httpd_ws_frame_t pkt = {};
    uint8_t          buf[64] = {};
    pkt.type    = HTTPD_WS_TYPE_TEXT;
    pkt.payload = buf;
    httpd_ws_recv_frame(req, &pkt, sizeof(buf) - 1);
    return ESP_OK;
}

// ── Init ──────────────────────────────────────────────────────────────────

void web_server_init(void)
{
    httpd_config_t config    = HTTPD_DEFAULT_CONFIG();
    config.lru_purge_enable  = true;

    if (httpd_start(&s_server, &config) != ESP_OK) {
        ESP_LOGE(TAG, "Eroare pornire HTTP server");
        return;
    }

    httpd_uri_t uri_index = {};
    uri_index.uri     = "/";
    uri_index.method  = HTTP_GET;
    uri_index.handler = handler_index;
    httpd_register_uri_handler(s_server, &uri_index);

    httpd_uri_t uri_data = {};
    uri_data.uri     = "/data";
    uri_data.method  = HTTP_GET;
    uri_data.handler = handler_data;
    httpd_register_uri_handler(s_server, &uri_data);

    httpd_uri_t uri_download = {};
    uri_download.uri     = "/download";
    uri_download.method  = HTTP_GET;
    uri_download.handler = handler_download;
    httpd_register_uri_handler(s_server, &uri_download);

    httpd_uri_t uri_ws = {};
    uri_ws.uri          = "/ws";
    uri_ws.method       = HTTP_GET;
    uri_ws.handler      = handler_ws;
    uri_ws.is_websocket = true;
    httpd_register_uri_handler(s_server, &uri_ws);

    ESP_LOGI(TAG, "HTTP server pornit pe portul 80");
}

// ── Task: push JSON over WebSocket at 10 Hz ───────────────────────────────

void web_server_task(void *arg)
{
    char buf[1600];  // Larger buffer for JSON + DTCs
    uint32_t loop_cnt = 0;
    uint32_t send_fail_cnt = 0;
    uint32_t timeout_cnt = 0;

    ESP_LOGI(TAG, "web_server_task started, buffer size=%zu", sizeof(buf));

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(50));  // 20 Hz (50ms)
        loop_cnt++;

        // Log every 10 cycles (500ms)
        if (loop_cnt <= 5 || loop_cnt % 10 == 0) {
            ESP_LOGI(TAG, "WEB tick #%lu: server=%p ws_fd=%d send_fails=%lu timeouts=%lu", 
                     loop_cnt, s_server, s_ws_fd, send_fail_cnt, timeout_cnt);
        }

        if (s_server == nullptr || s_ws_fd < 0) {
            continue;  // Wait for WebSocket connection
        }

        int len = build_json(buf, (int)sizeof(buf));
        
        if (len <= 0 || len >= (int)sizeof(buf)) {
            ESP_LOGW(TAG, "Invalid JSON length: %d", len);
            continue;
        }

        httpd_ws_frame_t pkt = {};
        pkt.type    = HTTPD_WS_TYPE_TEXT;
        pkt.payload = (uint8_t *)buf;
        pkt.len     = (size_t)len;
        pkt.final   = true;

        esp_err_t ret = httpd_ws_send_frame_async(s_server, s_ws_fd, &pkt);
        
        if (ret != ESP_OK) {
            send_fail_cnt++;
            if (send_fail_cnt <= 5 || send_fail_cnt % 100 == 0) {
                ESP_LOGW(TAG, "WebSocket send failed: ret=0x%X (fail_cnt=%lu)", ret, send_fail_cnt);
            }
            
            // If send fails repeatedly, reset connection
            if (send_fail_cnt > 50) {
                ESP_LOGE(TAG, "WebSocket send failing repeatedly - disconnecting");
                s_ws_fd = -1;
                send_fail_cnt = 0;
            }
        } else {
            // Send successful, reset fail counter
            if (send_fail_cnt > 0) {
                ESP_LOGI(TAG, "WebSocket send recovered after %lu failures", send_fail_cnt);
                send_fail_cnt = 0;
            }
        }
    }
}
