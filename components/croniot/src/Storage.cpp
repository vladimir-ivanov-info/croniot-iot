#include "Storage.h"

#include "esp_log.h"
#include "CJsonPtr.h"
#include <sys/stat.h>
#include <dirent.h>
#include <fstream>
#include <sstream>

#include "esp_littlefs.h"

#include <cstring>    // for strcmp

static const char *TAG = "Storage";

Storage::Storage() {
    // Montar LittleFS al crear la instancia.
    //
    // partition_label EXPLÍCITO a propósito: con NULL, esp_littlefs busca
    // la PRIMERA partición de subtipo "littlefs" en partitions.csv, en el
    // orden en que aparece en la tabla (esp_littlefs.c: esp_littlefs_init,
    // rama "Find first partition with littlefs subtype"). Desde que la
    // PR4 introdujo `archive` (littlefs, para el stream `data` del
    // journal) ANTES que `littlefs` en la tabla, ese NULL habría montado
    // silenciosamente `archive` aquí en vez de la partición de
    // credenciales - un bug real, no solo hipotético, que la PR4 dejó
    // latente hasta esta PR.
    esp_vfs_littlefs_conf_t conf = {
        .base_path = "/littlefs",
        .partition_label = "littlefs",
        .format_if_mount_failed = true,
        .dont_mount = false
    };

    esp_err_t ret = esp_vfs_littlefs_register(&conf);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to mount or format LittleFS (%s)", esp_err_to_name(ret));
    } else {
        ESP_LOGI(TAG, "LittleFS mounted successfully");
    }
}

Storage::~Storage() {
    esp_vfs_littlefs_unregister(NULL);
    ESP_LOGI(TAG, "LittleFS unmounted");
}

ServerData Storage::getServerData() {
    ServerData serverData;
    std::ifstream file("/littlefs/server_data.json");
    if (!file.is_open()) {
        ESP_LOGW(TAG, "Could not open server_data.json");
        return serverData;
    }

    std::stringstream buffer;
    buffer << file.rdbuf();
    file.close();

    CJsonPtr root(cJSON_Parse(buffer.str().c_str()));
    if (root) {
        cJSON *address = cJSON_GetObjectItem(root.get(), "serverAddress");
        if (cJSON_IsString(address)) {
            serverData.serverAddress = address->valuestring;
        }
    }

    return serverData;
}

void Storage::saveServerData(const ServerData &serverData) {
    CJsonPtr root(cJSON_CreateObject());
    cJSON_AddStringToObject(root.get(), "serverAddress", serverData.serverAddress.c_str());

    char *jsonStr = cJSON_Print(root.get());
    std::ofstream file("/littlefs/server_data.json");
    if (file.is_open()) {
        file << jsonStr;
        file.close();
    }
    cJSON_free(jsonStr);
}

namespace {
constexpr const char* kWifiPath = "/littlefs/wifi.json";
constexpr const char* kWifiTmpPath = "/littlefs/wifi.json.tmp";
}  // namespace

std::optional<croniot::provision::WifiCredentials> Storage::readWifiCredentials() {
    std::ifstream file(kWifiPath);
    if (!file.is_open()) return std::nullopt;  // never set: not an error

    std::stringstream buffer;
    buffer << file.rdbuf();
    auto credentials = croniot::provision::parseWifiJson(buffer.str());
    if (!credentials) ESP_LOGW(TAG, "%s is damaged; ignoring it", kWifiPath);
    return credentials;
}

bool Storage::saveWifiCredentials(const croniot::provision::WifiCredentials& credentials) {
    // Written aside and renamed over the old file: LittleFS renames
    // atomically, so a power cut leaves either the old network or the
    // new one, never a truncated file that reads as "not configured".
    {
        std::ofstream file(kWifiTmpPath, std::ios::trunc);
        if (!file.is_open()) {
            ESP_LOGE(TAG, "Could not write %s", kWifiTmpPath);
            return false;
        }
        file << croniot::provision::encodeWifiJson(credentials);
        file.close();
        if (file.fail()) {
            ESP_LOGE(TAG, "Could not write %s", kWifiTmpPath);
            remove(kWifiTmpPath);
            return false;
        }
    }
    if (rename(kWifiTmpPath, kWifiPath) != 0) {
        ESP_LOGE(TAG, "Could not replace %s", kWifiPath);
        remove(kWifiTmpPath);
        return false;
    }
    return true;
}

bool Storage::clearWifiCredentials() {
    struct stat st;
    if (stat(kWifiPath, &st) != 0) return true;  // nothing to forget
    return remove(kWifiPath) == 0;
}

UserCredentials Storage::readUserCredentials() {
    UserCredentials credentials;
    std::ifstream file("/littlefs/credentials.json");
    if (!file.is_open()) {
        ESP_LOGW(TAG, "Could not open credentials.json");
        return credentials;
    }

    std::stringstream buffer;
    buffer << file.rdbuf();
    file.close();

    CJsonPtr root(cJSON_Parse(buffer.str().c_str()));
    if (root) {
        auto extract = [&](const char *key) -> std::string {
            cJSON *item = cJSON_GetObjectItem(root.get(), key);
            return cJSON_IsString(item) ? std::string(item->valuestring) : std::string("");
        };

        credentials.accountEmail = extract("accountEmail");
        credentials.accountUuid = extract("accountUuid");
        credentials.accountPassword = extract("accountPassword");
        credentials.deviceUuid = extract("deviceUuid");
        credentials.deviceName = extract("deviceName");
        credentials.deviceToken = extract("deviceToken");
        credentials.deviceDescription = extract("deviceDescription");
    }

    return credentials;
}

void Storage::saveUserCredentials(const UserCredentials &credentials) {
    CJsonPtr root(cJSON_CreateObject());
    cJSON_AddStringToObject(root.get(), "accountEmail", credentials.accountEmail.c_str());
    cJSON_AddStringToObject(root.get(), "accountUuid", credentials.accountUuid.c_str());
    cJSON_AddStringToObject(root.get(), "accountPassword", credentials.accountPassword.c_str());
    cJSON_AddStringToObject(root.get(), "deviceUuid", credentials.deviceUuid.c_str());
    cJSON_AddStringToObject(root.get(), "deviceName", credentials.deviceName.c_str());
    cJSON_AddStringToObject(root.get(), "deviceToken", credentials.deviceToken.c_str());
    cJSON_AddStringToObject(root.get(), "deviceDescription", credentials.deviceDescription.c_str());

    char *jsonStr = cJSON_Print(root.get());
    std::ofstream file("/littlefs/credentials.json");
    if (file.is_open()) {
        file << jsonStr;
        file.close();
    }
    cJSON_free(jsonStr);
}

namespace {
// Flat directory, one file per task (Tasks/ScheduledTask.h for the format).
// Before 2026-12 the code wrote to "/tasks/<type>/HH/MM/", outside the
// LittleFS mount point, so nothing was ever stored there.
constexpr const char* kScheduledTasksDir = "/littlefs/scheduled_tasks";
constexpr const char* kTmpSuffix = ".tmp";

std::string scheduledTaskPath(const std::string& fileName) {
    return std::string(kScheduledTasksDir) + "/" + fileName;
}

bool endsWith(const std::string& text, const char* suffix) {
    size_t n = strlen(suffix);
    return text.size() >= n && text.compare(text.size() - n, n, suffix) == 0;
}

bool ensureScheduledTasksDir() {
    struct stat st;
    if (stat(kScheduledTasksDir, &st) == 0) return S_ISDIR(st.st_mode);
    if (mkdir(kScheduledTasksDir, 0775) != 0) {
        ESP_LOGE(TAG, "Could not create %s", kScheduledTasksDir);
        return false;
    }
    return true;
}

// Regular files of the directory, by name.
std::vector<std::string> listScheduledTaskFiles() {
    std::vector<std::string> names;
    DIR* dir = opendir(kScheduledTasksDir);
    if (!dir) return names;  // never created: nothing stored
    struct dirent* entry;
    while ((entry = readdir(dir)) != nullptr) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;
        if (entry->d_type == DT_DIR) continue;
        names.emplace_back(entry->d_name);
    }
    closedir(dir);
    return names;
}

// Whole file, unless it is larger than `maxBytes`.
bool readSmallFile(const std::string& path, size_t maxBytes, std::string& out) {
    FILE* file = fopen(path.c_str(), "r");
    if (!file) return false;
    out.clear();
    char buf[256];
    size_t n;
    bool ok = true;
    while ((n = fread(buf, 1, sizeof(buf), file)) > 0) {
        if (out.size() + n > maxBytes) {
            ok = false;
            break;
        }
        out.append(buf, n);
    }
    if (ferror(file)) ok = false;
    fclose(file);
    return ok;
}
}  // namespace

bool Storage::saveScheduledTask(const croniot::tasks::ScheduledTask& task, uint32_t uniqueSuffix,
                                std::string& error) {
    if (!ensureScheduledTasksDir()) {
        error = "could not create the scheduled tasks folder";
        return false;
    }

    const std::string fileName = croniot::tasks::fileNameFor(task, uniqueSuffix);
    const std::string path = scheduledTaskPath(fileName);
    const std::string tmpPath = path + kTmpSuffix;

    // A duplicate delivery of the same order replaces its file, so it does
    // not count against the limit.
    struct stat st;
    if (stat(path.c_str(), &st) != 0) {
        int stored = 0;
        for (const std::string& name : listScheduledTaskFiles()) {
            if (!endsWith(name, kTmpSuffix)) ++stored;
        }
        if (stored >= croniot::tasks::kMaxScheduledTasks) {
            error = "too many scheduled tasks (" + std::to_string(stored) + ")";
            return false;
        }
    }

    // Written aside and renamed (atomic in LittleFS): a power cut never
    // leaves a half-written task that would run with missing parameters.
    const std::string content = croniot::tasks::serialize(task);
    FILE* file = fopen(tmpPath.c_str(), "w");
    if (!file) {
        error = "could not open " + tmpPath;
        return false;
    }
    size_t written = fwrite(content.data(), 1, content.size(), file);
    bool closed = fclose(file) == 0;
    if (written != content.size() || !closed) {
        remove(tmpPath.c_str());
        error = "could not write " + tmpPath;
        return false;
    }
    if (rename(tmpPath.c_str(), path.c_str()) != 0) {
        remove(tmpPath.c_str());
        error = "could not rename to " + path;
        return false;
    }
    ESP_LOGI(TAG, "Scheduled task saved: %s (at %s)", path.c_str(),
             croniot::tasks::formatTimeOfDay(task.minuteOfDay).c_str());
    return true;
}

std::vector<Storage::StoredScheduledTask> Storage::readScheduledTasks() {
    std::vector<StoredScheduledTask> result;
    for (const std::string& name : listScheduledTaskFiles()) {
        const std::string path = scheduledTaskPath(name);
        if (endsWith(name, kTmpSuffix)) {
            // Left by a power cut between write and rename: never complete.
            ESP_LOGW(TAG, "Removing unfinished %s", path.c_str());
            remove(path.c_str());
            continue;
        }
        std::string content;
        StoredScheduledTask stored;
        stored.fileName = name;
        if (!readSmallFile(path, croniot::tasks::kMaxScheduledTaskBytes, content) ||
            !croniot::tasks::deserialize(content, stored.task)) {
            // Otherwise it would be read, and logged, every minute forever.
            ESP_LOGE(TAG, "Removing unreadable scheduled task %s", path.c_str());
            remove(path.c_str());
            continue;
        }
        result.push_back(std::move(stored));
    }
    return result;
}

bool Storage::removeScheduledTask(const std::string& fileName) {
    return remove(scheduledTaskPath(fileName).c_str()) == 0;
}
