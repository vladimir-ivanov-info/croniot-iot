#include "Tasks/TaskDedup.h"

#include <mutex>

#include "esp_log.h"
#include "nvs.h"
#include "Tasks/RecentTaskUids.h"

namespace croniot::task::dedup {

namespace {

constexpr const char* TAG = "TaskDedup";
// Same namespace as TaskRunRecord.
constexpr const char* kNamespace = "croniot_task";
constexpr const char* kKey = "recent_uids";

// MQTT and BLE deliver orders from different threads.
std::mutex g_mutex;
RecentTaskUids g_recent;
bool g_loaded = false;

void loadOnce() {
    if (g_loaded) return;
    g_loaded = true;
    nvs_handle_t handle;
    if (nvs_open(kNamespace, NVS_READONLY, &handle) != ESP_OK) return;  // nothing saved yet
    RecentTaskUids::Snapshot snapshot{};
    size_t size = sizeof(snapshot);
    if (nvs_get_blob(handle, kKey, &snapshot, &size) == ESP_OK) {
        if (!g_recent.restore(&snapshot, size)) {
            ESP_LOGW(TAG, "ignoring saved task uids of unexpected size %u", static_cast<unsigned>(size));
        }
    }
    nvs_close(handle);
}

void save() {
    nvs_handle_t handle;
    if (nvs_open(kNamespace, NVS_READWRITE, &handle) != ESP_OK) {
        ESP_LOGW(TAG, "could not open NVS to save task uids");
        return;
    }
    const RecentTaskUids::Snapshot& snapshot = g_recent.snapshot();
    if (nvs_set_blob(handle, kKey, &snapshot, sizeof(snapshot)) != ESP_OK || nvs_commit(handle) != ESP_OK) {
        ESP_LOGW(TAG, "could not save task uids");
    }
    nvs_close(handle);
}

}  // namespace

bool acceptOnce(int taskUid) {
    if (!RecentTaskUids::hasIdentity(taskUid)) return true;
    std::lock_guard<std::mutex> lock(g_mutex);
    loadOnce();
    if (!g_recent.add(taskUid)) return false;
    // Before the task runs: a restart right after this still knows the uid.
    save();
    return true;
}

}  // namespace croniot::task::dedup
