#include <algorithm>
#include <cstring>
#include "WifiNetworkConnectionController.h"
#include "../StatusLed.h"

static const char* TAG = "WifiNetworkConnectionController";

namespace {
constexpr int64_t kBaseReconnectDelayUs = 2 * 1000 * 1000;   // 2 s
constexpr int64_t kMaxReconnectDelayUs = 30 * 1000 * 1000;   // 30 s
constexpr int kMaxBackoffShift = 5;                          // 2*2^5 = 64 s, already clamped above
}  // namespace

bool WifiNetworkConnectionController::init(NetworkConnectionProvider::WifiConnectedCallback wifiConnectedCallback) {
    this->wifiConnectedCallback = wifiConnectedCallback;
    wifiConnected = false;

    ESP_LOGI(TAG, "Starting WiFi initialization...");

    // ✅ Reset completo de NVS
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
        ESP_LOGI(TAG, "NVS erased and reinitialized");
    }

    // ✅ Inicialización con reset forzado
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    
    // Intentar deinicializar WiFi si ya existe
    esp_err_t deinit_result = esp_wifi_deinit();
    if (deinit_result == ESP_OK) {
        ESP_LOGI(TAG, "Previous WiFi deinitialized");
    }
    vTaskDelay(pdMS_TO_TICKS(200));  // Delay para estabilización
    
    esp_netif_create_default_wifi_sta();

    // ✅ Configuración robusta con calibración forzada
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    cfg.nvs_enable = 1;           // Habilitar NVS para calibración
    cfg.nano_enable = 0;          // Desactivar nano formatting
    cfg.ampdu_rx_enable = 0;      // Desactivar AMPDU para señal débil
    cfg.ampdu_tx_enable = 0;      // Desactivar AMPDU TX también
    
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    
    // PHY calibration data preserved across boots (faster startup)

    // ✅ Configuración de país antes de todo
    wifi_country_t country = {
        .cc = "ES",
        .schan = 1,
        .nchan = 13,
        .max_tx_power = 20,
        .policy = WIFI_COUNTRY_POLICY_AUTO
    };
    esp_err_t country_result = esp_wifi_set_country(&country);
    ESP_LOGI(TAG, "Country set result: %s", esp_err_to_name(country_result));

    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID,
        &WifiNetworkConnectionController::wifiEventHandler,
        this, nullptr));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP,
        &WifiNetworkConnectionController::wifiEventHandler,
        this, nullptr));

    // ✅ Configuración WiFi optimizada para señal débil
    wifi_config_t wifi_cfg = {};
    auto& nm = NetworkManager::instance();
    strncpy((char*)wifi_cfg.sta.ssid, nm.wifiSsid.c_str(), sizeof(wifi_cfg.sta.ssid));
    strncpy((char*)wifi_cfg.sta.password, nm.wifiPassword.c_str(), sizeof(wifi_cfg.sta.password));
    
    // Configuración específica para señal débil
    wifi_cfg.sta.channel = 0;                           // Auto-scan
    wifi_cfg.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;   // Escanear todos los canales
    wifi_cfg.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL; // Conectar por señal más fuerte
    wifi_cfg.sta.threshold.rssi = -127;                 // Umbral muy bajo para señal débil
    wifi_cfg.sta.threshold.authmode = WIFI_AUTH_OPEN;   // Cualquier modo de auth
    wifi_cfg.sta.bssid_set = false;                     // No fijar BSSID específico
    
    esp_err_t err = esp_wifi_set_mode(WIFI_MODE_STA);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_set_mode failed: %s", esp_err_to_name(err));
        return false;
    }
    err = esp_wifi_set_config(WIFI_IF_STA, &wifi_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_set_config failed: %s", esp_err_to_name(err));
        return false;
    }
    err = esp_wifi_start();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_start failed: %s", esp_err_to_name(err));
        return false;
    }

    // ✅ Tiempo para estabilización del RF
    ESP_LOGI(TAG, "Waiting for RF stabilization...");
    vTaskDelay(pdMS_TO_TICKS(1000));

    // ✅ Configuraciones de potencia después de start
    //POWER SAVE: esp_err_t ps_result = esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
    esp_err_t ps_result = esp_wifi_set_ps(WIFI_PS_NONE);
    ESP_LOGI(TAG, "Power save MIN_MODEM result: %s", esp_err_to_name(ps_result));
    
    esp_err_t power_result = esp_wifi_set_max_tx_power(84);
    ESP_LOGI(TAG, "Max TX power set result: %s", esp_err_to_name(power_result));
    
    // ✅ Múltiples intentos de configuración de protocolo
    for (int i = 0; i < 3; i++) {
        esp_err_t protocol_result = esp_wifi_set_protocol(WIFI_IF_STA, 
            WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G | WIFI_PROTOCOL_11N);
        ESP_LOGI(TAG, "Protocol set attempt %d result: %s", i+1, esp_err_to_name(protocol_result));
        if (protocol_result == ESP_OK) break;
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    
    // ✅ Bandwidth para mejor alcance
    esp_err_t bw_result = esp_wifi_set_bandwidth(WIFI_IF_STA, WIFI_BW_HT20);
    ESP_LOGI(TAG, "Bandwidth set result: %s", esp_err_to_name(bw_result));

    // ✅ Verificación del estado antes de conectar
    wifi_mode_t mode;
    esp_wifi_get_mode(&mode);
    ESP_LOGI(TAG, "WiFi mode: %d", mode);

    wifi_config_t current_config;
    esp_wifi_get_config(WIFI_IF_STA, &current_config);
    ESP_LOGI(TAG, "WiFi config SSID: %s", current_config.sta.ssid);


    // ✅ Configuraciones adicionales para mantener potencia
//esp_wifi_set_storage(WIFI_STORAGE_RAM);  // No guardar en flash
//esp_wifi_set_ps(WIFI_PS_NONE);           // Confirmar power saving OFF

    ESP_LOGI(TAG_WIFI, "Wi-Fi started, connecting to '%s'", nm.wifiSsid.c_str());
    started_ = true;
    err = esp_wifi_connect();
    if (err != ESP_OK) {
        ESP_LOGE(TAG_WIFI, "esp_wifi_connect failed: %s", esp_err_to_name(err));
        return false;
    }

    return true;
}

void WifiNetworkConnectionController::applyCredentials(const std::string& ssid, const std::string& password) {
    NetworkManager::instance().setWifiCredentials(ssid, password);
    if (!started_) return;

    if (reconnectTimer != nullptr) esp_timer_stop(reconnectTimer);
    reconnectAttempt = 0;
    idle_ = ssid.empty();
    // Leaving on purpose is reported as WIFI_REASON_ASSOC_LEAVE; the flag
    // makes the handler neither retry it nor count it as a failed attempt.
    expectLeave_ = true;
    esp_wifi_disconnect();
    if (idle_) {
        ESP_LOGI(TAG_WIFI, "No WiFi credentials: staying disconnected");
        return;
    }

    wifi_config_t cfg = {};
    esp_wifi_get_config(WIFI_IF_STA, &cfg);
    memset(cfg.sta.ssid, 0, sizeof(cfg.sta.ssid));
    memset(cfg.sta.password, 0, sizeof(cfg.sta.password));
    // Not NUL-terminated at full length, which is what the driver expects
    // for a 32-byte SSID or a 64-hex-digit PSK.
    memcpy(cfg.sta.ssid, ssid.data(), std::min(ssid.size(), sizeof(cfg.sta.ssid)));
    memcpy(cfg.sta.password, password.data(), std::min(password.size(), sizeof(cfg.sta.password)));
    esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG_WIFI, "esp_wifi_set_config failed: %s", esp_err_to_name(err));
        return;
    }
    ESP_LOGI(TAG_WIFI, "Connecting to '%s'", ssid.c_str());
    err = esp_wifi_connect();
    if (err != ESP_OK) ESP_LOGW(TAG_WIFI, "esp_wifi_connect failed: %s", esp_err_to_name(err));
}

void WifiNetworkConnectionController::beginAttempt() {
    if (attemptEvents_ == nullptr) attemptEvents_ = xEventGroupCreate();
    lastReason_ = 0;
    xEventGroupClearBits(attemptEvents_, kAttemptConnected | kAttemptFailed);
}

bool WifiNetworkConnectionController::waitAttempt(uint32_t timeoutMs, int& reason, std::string& ip) {
    EventBits_t bits = xEventGroupWaitBits(attemptEvents_, kAttemptConnected | kAttemptFailed, pdTRUE,
                                           pdFALSE, pdMS_TO_TICKS(timeoutMs));
    if (bits & kAttemptConnected) {
        ip = lastIp_;
        return true;
    }
    reason = (bits & kAttemptFailed) ? lastReason_ : 0;
    return false;
}

void WifiNetworkConnectionController::reconnectTimerCallback(void* arg) {
    auto* inst = static_cast<WifiNetworkConnectionController*>(arg);
    esp_err_t err = esp_wifi_connect();
    if (err != ESP_OK) {
        ESP_LOGW(TAG_WIFI, "Reconnect attempt failed to start: %s", esp_err_to_name(err));
    }
}

void WifiNetworkConnectionController::wifiEventHandler(void* arg,
    esp_event_base_t base, int32_t id, void* data)
{
    auto& inst = WifiNetworkConnectionController::instance();

    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        auto* event = static_cast<wifi_event_sta_disconnected_t*>(data);
        int reason = event ? event->reason : -1;
        ESP_LOGW(TAG_WIFI, "Disconnected (reason=%d)", reason);
        inst.setWifiConnected(false);
        NetworkManager::instance().setConnectedToWifi(false);

        // We left on purpose (applyCredentials), or there is nothing to
        // reconnect to: neither a failed attempt nor a reason to retry.
        // Only our own leave: the same reason from the access point is a
        // real drop. exchange() clears the flag either way, so a
        // disconnect() that produced no event can't swallow a later one.
        bool ourLeave = inst.expectLeave_.exchange(false);
        if ((reason == WIFI_REASON_ASSOC_LEAVE && ourLeave) || inst.idle_) return;

        if (inst.attemptEvents_ != nullptr) {
            inst.lastReason_ = reason;
            xEventGroupSetBits(inst.attemptEvents_, kAttemptFailed);
        }
        CRONIOT_COUNT(wifi_reconnect);

        int shift = std::min(inst.reconnectAttempt, kMaxBackoffShift);
        int64_t delayUs = std::min(kBaseReconnectDelayUs << shift, kMaxReconnectDelayUs);
        inst.reconnectAttempt++;

        if (inst.reconnectTimer == nullptr) {
            esp_timer_create_args_t timerArgs = {};
            timerArgs.callback = &WifiNetworkConnectionController::reconnectTimerCallback;
            timerArgs.arg = &inst;
            timerArgs.name = "wifi_reconnect";
            esp_timer_create(&timerArgs, &inst.reconnectTimer);
        } else {
            esp_timer_stop(inst.reconnectTimer);  // no-op if it wasn't running
        }
        ESP_LOGI(TAG_WIFI, "Reconnecting in %lld ms (attempt %d)", delayUs / 1000, inst.reconnectAttempt);
        esp_timer_start_once(inst.reconnectTimer, static_cast<uint64_t>(delayUs));
    }
    else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t* event = static_cast<ip_event_got_ip_t*>(data);
        ESP_LOGI(TAG_WIFI, "Got IP: " IPSTR, IP2STR(&event->ip_info.ip));
        if (inst.attemptEvents_ != nullptr) {
            char ip[16];
            snprintf(ip, sizeof(ip), IPSTR, IP2STR(&event->ip_info.ip));
            inst.lastIp_ = ip;
            xEventGroupSetBits(inst.attemptEvents_, kAttemptConnected);
        }
        inst.setWifiConnected(true);
        NetworkManager::instance().setConnectedToWifi(true);
        inst.reconnectAttempt = 0;

        if (!inst.taskCreated) {
            // First connection: full authentication + MQTT init
            inst.taskCreated = true;
            inst.wifiConnectedCallback("---WiFi connected!---");
        } else {
            // WiFi reconnected: MQTT will auto-reconnect and re-subscribe (handled in MQTT_EVENT_CONNECTED)
            ESP_LOGI(TAG_WIFI, "WiFi reconnected — MQTT will re-subscribe automatically");
        }
    }
}

void WifiNetworkConnectionController::setWifiConnected(bool connected) {
    // Configura el pin LED
    gpio_config_t io_conf = {
        .pin_bit_mask = 1ULL << ledPin,
        .mode         = GPIO_MODE_OUTPUT,
        .pull_up_en   = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE
    };
    gpio_config(&io_conf);

    // Lit while there is no WiFi. A firmware update may be blinking the LED
    // right now; StatusLed keeps this level for when it stops.
    croniot::network::StatusLed::instance().setBase(ledPin, !connected);
    wifiConnected = connected;

    ESP_LOGI(TAG, "###WIFI CONNECTED STATE: %s", wifiConnected ? "true" : "false");
}

bool WifiNetworkConnectionController::connectedToNetwork() {
    return wifiConnected;
}

void WifiNetworkConnectionController::mqttTask(void* pvParameters) {
    auto* inst = static_cast<WifiNetworkConnectionController*>(pvParameters);
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(500));
        inst->handleMqtt();
        //TODO esp_task_wdt_reset();
    }
}

void WifiNetworkConnectionController::handleMqtt() {
    if (!wifiConnected) {
        return;
    }
    if (!authInitDone) {
        auto authenticated = AuthenticationController::instance().init();
         ESP_LOGI(TAG, "###------------------------------------------------------");
        
        authInitDone = true;
    }
}
