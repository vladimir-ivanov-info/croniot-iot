#include "Tasks/TaskRunRecord.h"

#include <map>
#include <mutex>
#include <string>

#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"

namespace croniot::task::runrecord {

namespace {

constexpr const char* TAG = "TaskRunRecord";
constexpr const char* kNamespace = "croniot_task";

// Task threads of different types call in at the same time.
std::mutex g_mutex;
// taskTypeUid -> taskUid running in this boot (mirrors what is in NVS).
std::map<int, int> g_running;

std::string keyFor(int taskTypeUid) {
    // NVS keys are at most 15 characters: "run_" + an int fits.
    return "run_" + std::to_string(taskTypeUid);
}

bool openNvs(nvs_open_mode_t mode, nvs_handle_t* handle) {
    esp_err_t err = nvs_open(kNamespace, mode, handle);
    if (err != ESP_OK) {
        // NOT_FOUND only means nothing was ever written (read-only open).
        if (err != ESP_ERR_NVS_NOT_FOUND) {
            ESP_LOGW(TAG, "nvs_open(%s) failed: %s", kNamespace, esp_err_to_name(err));
        }
        return false;
    }
    return true;
}

void writeRecord(int taskTypeUid, int taskUid) {
    nvs_handle_t handle;
    if (!openNvs(NVS_READWRITE, &handle)) return;
    std::string key = keyFor(taskTypeUid);
    if (nvs_set_i32(handle, key.c_str(), taskUid) != ESP_OK || nvs_commit(handle) != ESP_OK) {
        ESP_LOGW(TAG, "could not save running task %d of type %d", taskUid, taskTypeUid);
    }
    nvs_close(handle);
}

void eraseRecord(int taskTypeUid) {
    nvs_handle_t handle;
    if (!openNvs(NVS_READWRITE, &handle)) return;
    std::string key = keyFor(taskTypeUid);
    esp_err_t err = nvs_erase_key(handle, key.c_str());
    if (err == ESP_OK) {
        nvs_commit(handle);
    } else if (err != ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGW(TAG, "could not erase running task of type %d: %s", taskTypeUid, esp_err_to_name(err));
    }
    nvs_close(handle);
}

}  // namespace

void markRunning(int taskTypeUid, int taskUid) {
    std::lock_guard<std::mutex> lock(g_mutex);
    auto it = g_running.find(taskTypeUid);
    if (it != g_running.end() && it->second == taskUid) return;  // already saved
    g_running[taskTypeUid] = taskUid;
    writeRecord(taskTypeUid, taskUid);
}

void clear(int taskTypeUid, int taskUid) {
    std::lock_guard<std::mutex> lock(g_mutex);
    auto it = g_running.find(taskTypeUid);
    if (it == g_running.end() || it->second != taskUid) return;
    g_running.erase(it);
    eraseRecord(taskTypeUid);
}

bool isRunning(int taskTypeUid, int taskUid) {
    std::lock_guard<std::mutex> lock(g_mutex);
    auto it = g_running.find(taskTypeUid);
    return it != g_running.end() && it->second == taskUid;
}

bool takeInterrupted(int taskTypeUid, int* taskUid) {
    std::lock_guard<std::mutex> lock(g_mutex);
    nvs_handle_t handle;
    if (!openNvs(NVS_READWRITE, &handle)) return false;
    std::string key = keyFor(taskTypeUid);
    int32_t value = 0;
    bool found = nvs_get_i32(handle, key.c_str(), &value) == ESP_OK;
    if (found) {
        nvs_erase_key(handle, key.c_str());
        nvs_commit(handle);
        if (taskUid != nullptr) *taskUid = static_cast<int>(value);
    }
    nvs_close(handle);
    return found;
}

}  // namespace croniot::task::runrecord
