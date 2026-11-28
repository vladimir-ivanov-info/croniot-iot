#include "WifiHttpController.h"
#include "../NetworkManager.h"
#include "esp_log.h"
#include "esp_http_client.h"

#define TAG "WifiHttpController"

#include "WifiHttpController.h"
#include "../NetworkManager.h"
#include "esp_log.h"
#include "esp_http_client.h"
#include "esp_netif.h"
#include "esp_netif_ip_addr.h"
#include <array>
#include <cinttypes>
#include <cstring>

#include "../../log/FailureStreak.h"

#define TAG "WifiHttpController"

static Result make_error(const char *msg) { return {false, msg}; }

namespace {

// A server that does not answer is retried by the caller for as long as it
// takes. Only the first failure of a streak is described; the following ones
// would repeat the same ~20 lines (this file's, plus ESP-IDF's own) each time.
croniot::log::FailureStreak g_failures;

// ESP-IDF's HTTP stack logs every failed connect at error level under these
// tags. They add nothing to the failure already reported here, so they are
// muted while a streak lasts, and put back as they were.
class MutedLibraryLogs {
public:
    explicit MutedLibraryLogs(bool mute) : mute_(mute) {
        if (!mute_) return;
        for (size_t i = 0; i < kTags.size(); ++i) {
            previous_[i] = esp_log_level_get(kTags[i]);
            esp_log_level_set(kTags[i], ESP_LOG_NONE);
        }
    }
    ~MutedLibraryLogs() {
        if (!mute_) return;
        for (size_t i = 0; i < kTags.size(); ++i) esp_log_level_set(kTags[i], previous_[i]);
    }
    MutedLibraryLogs(const MutedLibraryLogs&) = delete;
    MutedLibraryLogs& operator=(const MutedLibraryLogs&) = delete;

private:
    static constexpr std::array<const char*, 3> kTags = {"esp-tls", "transport_base", "HTTP_CLIENT"};
    bool mute_;
    std::array<esp_log_level_t, 3> previous_{};
};

void reportFailure(const std::string& route, const char* cause) {
    if (g_failures.recordFailure(cause)) {
        ESP_LOGW(TAG, "POST %s failed: %s (repeats are not logged until it works again)", route.c_str(), cause);
    }
}

}  // namespace

Result WifiHttpController::sendHttpPost(const std::string& payload,
                                        const std::string& route)
{
    Result result(false, "Default result");

    /* ---------- Construir URL ---------- */
    const std::string host  = NetworkManager::instance().serverAddress;
    const uint16_t    port  = NetworkManager::instance().serverPort;
    const std::string url   = "http://" + host + ":" + std::to_string(port) + route;

    // While the previous call failed, repeating its detail is noise.
    const bool repeating = g_failures.quiet();
    MutedLibraryLogs mutedLibraries(repeating);
    const esp_log_level_t detail = repeating ? ESP_LOG_DEBUG : ESP_LOG_WARN;

    ESP_LOG_LEVEL(repeating ? ESP_LOG_DEBUG : ESP_LOG_INFO, TAG, "POST %s : %s", url.c_str(), payload.c_str());

    /* ---------- Configuración ---------- */
    esp_http_client_config_t cfg{};
    cfg.url              = url.c_str();          // se envía la URL completa
    cfg.host             = host.c_str();         // solo informativo
    cfg.port             = port;
    cfg.method           = HTTP_METHOD_POST;
    cfg.timeout_ms       = 10'000;               // 10 s
    cfg.transport_type   = HTTP_TRANSPORT_OVER_TCP;
    cfg.buffer_size      = 1024;                 // RX
    cfg.buffer_size_tx   = 1024;                 // TX
    cfg.keep_alive_enable = true;
    cfg.keep_alive_idle = 5;
    cfg.keep_alive_interval = 5;
    cfg.keep_alive_count = 3;

    esp_http_client_handle_t cli = esp_http_client_init(&cfg);
    if (!cli) return Result(false, "http init failed");

    /* ---------- Cabeceras ---------- */
    esp_http_client_set_header(cli, "Content-Type", "application/json");
    esp_http_client_set_header(cli, "Accept",       "application/json");

    /* ---------- Intentar con backoff exponencial ---------- */
    static constexpr int MAX_RETRIES = 3;
    static constexpr int BASE_DELAY_MS = 2000;  // 2s, 4s, 8s

    for (int attempt = 0; attempt <= MAX_RETRIES; ++attempt) {
        if (attempt > 0) {
            int delay_ms = BASE_DELAY_MS * (1 << (attempt - 1));
            ESP_LOG_LEVEL(detail, TAG, "Retry %d/%d in %d ms...", attempt, MAX_RETRIES, delay_ms);
            vTaskDelay(pdMS_TO_TICKS(delay_ms));
        }

        /* ---------- Abrir conexión ---------- */
        esp_err_t err = esp_http_client_open(cli, payload.length());
        if (err != ESP_OK) {
            ESP_LOG_LEVEL(detail, TAG, "Connection failed: %s", esp_err_to_name(err));
            if (attempt == MAX_RETRIES) {
                esp_http_client_cleanup(cli);
                reportFailure(route, esp_err_to_name(err));
                return Result(false, esp_err_to_name(err));
            }
            continue;
        }

        /* ---------- Enviar cuerpo ---------- */
        int wr = esp_http_client_write(cli, payload.c_str(), payload.length());
        if (wr < 0 || static_cast<size_t>(wr) != payload.length()) {
            ESP_LOG_LEVEL(detail, TAG, "Write failed");
            esp_http_client_close(cli);
            if (attempt == MAX_RETRIES) {
                esp_http_client_cleanup(cli);
                reportFailure(route, "write failed");
                return Result(false, "write failed");
            }
            continue;
        }

        /* ---------- Recibir respuesta ---------- */
        if (const uint32_t failedBefore = g_failures.recordSuccess(); failedBefore > 0) {
            ESP_LOGI(TAG, "POST %s reachable again after %" PRIu32 " failed calls", route.c_str(), failedBefore);
        }
        int status      = esp_http_client_fetch_headers(cli);
        int content_len = esp_http_client_get_content_length(cli);

        ESP_LOGI(TAG, "HTTP %d, Content-Length hdr=%d", status, content_len);

        std::string body;
        if (content_len > 0) body.reserve(content_len);

        char buf[256];
        int  rlen;
        while ((rlen = esp_http_client_read(cli, buf, sizeof(buf))) > 0) {
            body.append(buf, rlen);
        }
        ESP_LOGI(TAG, "Body (%zu B): %s", body.size(), body.c_str());

        /* ---------- Interpretar ---------- */
        if (!body.empty()) {
            result = parseResult(body);
        } else {
            result = Result(false, "empty body");
        }

        /* ---------- Liberar ---------- */
        esp_http_client_close(cli);
        esp_http_client_cleanup(cli);
        return result;
    }

    /* No debería llegar aquí, pero por seguridad */
    esp_http_client_cleanup(cli);
    return Result(false, "max retries exceeded");
}