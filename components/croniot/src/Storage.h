#ifndef STORAGE_H
#define STORAGE_H

#include <string>
#include <map>
#include <vector>
#include <cstdio>

//#include "esp_123log.h"
//#include "esp_123littlefs.h"   // Usamos LittleFS en lugar de SPIFFS
#include "cJSON.h"

#include "UserCredentials.h"
#include "Tasks/ScheduledTask.h"
#include "Tasks/TaskData.h"
#include "CurrentDateTimeController.h"  // not used here; other files get esp_log.h & co. through it
#include "provision/WifiCredentials.h"
#include <optional>

struct ServerData {
    std::string serverAddress;
};

class Storage {
public:
    static Storage& instance() {
        static Storage* _instance = nullptr;
        if (_instance == nullptr) {
            _instance = new Storage();
        }
        return *_instance;
    }

    ServerData getServerData();
    void saveServerData(const ServerData& serverData);

    UserCredentials readUserCredentials();
    void saveUserCredentials(const UserCredentials& credentials);

    // /littlefs/wifi.json (provision/WifiCredentials.h). nullopt when the
    // file is missing or unreadable; a damaged file is logged, not fatal.
    std::optional<croniot::provision::WifiCredentials> readWifiCredentials();
    bool saveWifiCredentials(const croniot::provision::WifiCredentials& credentials);
    bool clearWifiCredentials();

    // Tasks programmed for later, in /littlefs/scheduled_tasks/ (one file
    // each, format in Tasks/ScheduledTask.h). Only TaskScheduler uses these.
    struct StoredScheduledTask {
        std::string fileName;
        croniot::tasks::ScheduledTask task;
    };

    // False, with the reason in `error`, if it could not be stored (folder,
    // write, or kMaxScheduledTasks reached). `uniqueSuffix` tells apart
    // orders without a taskUid (fileNameFor).
    bool saveScheduledTask(const croniot::tasks::ScheduledTask& task, uint32_t uniqueSuffix, std::string& error);

    // Every stored task. Files that cannot be read back (damaged, or left
    // half-written by a power cut) are deleted and logged.
    std::vector<StoredScheduledTask> readScheduledTasks();

    bool removeScheduledTask(const std::string& fileName);

private:
    Storage();   // Implementado en .cpp (monta LittleFS)
    ~Storage();  // Implementado en .cpp (desmonta LittleFS)

    bool fileExists(const char* path);
    std::string readFile(const char* path);
    bool writeFile(const char* path, const std::string& content);
};

#endif // STORAGE_H
