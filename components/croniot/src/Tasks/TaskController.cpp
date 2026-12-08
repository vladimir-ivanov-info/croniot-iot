#include <sstream>  // <--- necesario para std::istringstream
#include <map>
#include <string>
#include "esp_log.h"
#include "esp_timer.h"
#include "CJsonPtr.h"
#include "TaskController.h"
#include "comm/MessageBus.h"
#include "esp_system.h"
#include "log/Log.h"
#include "Tasks/TaskDedup.h"
#include "Tasks/TaskLifecycle.h"
#include "Tasks/TaskRunRecord.h"

namespace {

const char* resetReasonText(esp_reset_reason_t reason) {
    switch (reason) {
        case ESP_RST_POWERON: return "power-on";
        case ESP_RST_EXT: return "external reset";
        case ESP_RST_SW: return "software restart";
        case ESP_RST_PANIC: return "crash";
        case ESP_RST_INT_WDT:
        case ESP_RST_TASK_WDT:
        case ESP_RST_WDT: return "watchdog";
        case ESP_RST_DEEPSLEEP: return "deep sleep";
        case ESP_RST_BROWNOUT: return "brownout";
        default: return "other";
    }
}

// The durable copy of a terminal state: an event goes through the Journal
// and the Uplink, which resends it until the server acks it, so it
// survives a lost MQTT publish or a restart right after the task ends.
// The server applies it only if the task is not already in that state.
void recordFinalState(const TaskProgressUpdate& update) {
    // LogRecord messages are capped at 200 characters; "error" goes last
    // because the server reads each value up to the next " key=".
    std::string error = update.errorMessage.substr(0, 120);
    croniot::log::Level level = update.state == croniot::task::kStateCompleted
                                    ? croniot::log::Level::Info
                                    : croniot::log::Level::Warn;
    croniot::log::event(croniot::task::kFinalStateEvent, level,
                        {{"taskTypeUid", std::to_string(update.taskTypeUid)},
                         {"taskUid", std::to_string(update.taskUid)},
                         {"state", update.state},
                         {"error", error}});
}

}  // namespace

void TaskController::init(){

    ESP_LOGI("TaskController", "Tasks total: %d", tasks.size());
    //Important to declare before creating the tasks!
    progressUpdateQueue = xQueueCreate(10, sizeof(TaskProgressUpdate*));
    if (progressUpdateQueue == nullptr) {
        ESP_LOGE("TaskController", "Failed to create progressUpdateQueue");
    }

    // Before the tasks start (and subscribe): a new task of the same type
    // would overwrite the record of the interrupted one.
    reportInterruptedTasks();

    
    for(TaskBase *task : tasks){
        task->init();
        ESP_LOGI("TaskController", "init done");

        task->run();
        ESP_LOGI("TaskController", "task->run %d", task->getUid());
    }

    xTaskCreate(taskFunction, "TaskController", 4096, this, 5, &taskHandle);

    xTaskCreate(taskProgressUpdateFunction, "TaskProgressUpdateFunction", 2*4096, this, 5, &taskProgressUpdateHandle);


    ESP_LOGI("TaskController", "Initialized...");

}

void TaskController::taskFunction(void* pvParameters) {
    TaskController* taskInstance = static_cast<TaskController*>(pvParameters);

    ESP_LOGI("TaskController", "Task loop1 running...");

    while (true) {
        vTaskDelay(1000 / portTICK_PERIOD_MS);

        auto currentTasks = Storage::instance().getTasksForCurrentDateTime();

        if(!currentTasks.empty()){
            ESP_LOGW("TaskController", "getTasksForCurrentDateTime returned %d tasks", currentTasks.size());
        }

        for(const auto& taskParameters: currentTasks){
            int taskUid = taskParameters.first;
            auto parameters = taskInstance->stringToMap(taskParameters.second);
            SimpleTaskData simpleTaskData(taskUid, parameters);

            ESP_LOGI("TaskController", "Executing Task UID: %d", taskUid);

            for(TaskBase *task : taskInstance->tasks){
                if(task->getUid() == taskUid){
                    task->enqueueMessage(simpleTaskData);
                }
            }
        }
    }
}

void TaskController::taskProgressUpdateFunction(void* pvParameters) {
    TaskController* taskInstance = static_cast<TaskController*>(pvParameters);

    while(true){
        TaskProgressUpdate *raw = nullptr;
        if(xQueueReceive(taskInstance->progressUpdateQueue, &raw, portMAX_DELAY) == pdPASS && raw){
            std::unique_ptr<TaskProgressUpdate> taskProgressUpdate(raw);

            int64_t t0 = esp_timer_get_time();

            std::string message = taskProgressUpdate->toJson();

            int64_t t1 = esp_timer_get_time();
            Result publishResult = croniot::MessageBus::instance().publishTaskProgressUpdate(message);
            int64_t t2 = esp_timer_get_time();

            if (!publishResult.success) {
                ESP_LOGW("TaskController", "publishTaskProgressUpdate failed: %s", publishResult.message.c_str());
            }
            ESP_LOGD("TaskController", "TIMING: toJson=%lldus publish=%lldus total=%lldus | %s",
                     (t1-t0), (t2-t1), (t2-t0), message.c_str());
        }
    }
}

std::map<int, std::string> TaskController::stringToMap(const std::string& input) {
    std::map<int, std::string> result;
    std::istringstream stream(input);
    std::string line;

    while (std::getline(stream, line)) {
        auto pos = line.find('=');
        if (pos == std::string::npos) continue;

        std::string keyStr = line.substr(0, pos);
        std::string value = line.substr(pos + 1);
        //TODO:
        //try {
            int key = std::stoi(keyStr);
            result[key] = value;
        //} catch (...) {
       //     continue;
        //}
    }

    return result;
}

TaskData TaskController::processMessage(const std::string& message) {
    TaskData taskData;

    CJsonPtr root(cJSON_Parse(message.c_str()));
    if (!root) {
        ESP_LOGE("TaskController", "JSON parse failed");
        return taskData;
    }

    // Leer taskUid y taskTypeUid
    cJSON* taskUid = cJSON_GetObjectItem(root.get(), "taskUid");
    cJSON* taskTypeUid = cJSON_GetObjectItem(root.get(), "taskTypeUid");
    if (cJSON_IsNumber(taskUid)) {
        taskData.taskUid = taskUid->valueint;
    }
    if (cJSON_IsNumber(taskTypeUid)) {
        taskData.taskTypeUid = taskTypeUid->valueint;
    }

    // Leer parametersValues
    cJSON* parametersValues = cJSON_GetObjectItem(root.get(), "parametersValues");
    if (cJSON_IsObject(parametersValues)) {
        cJSON* item = parametersValues->child;
        while (item != nullptr) {
            int key = atoi(item->string);
            std::string value = cJSON_IsString(item) ? item->valuestring : "";

            taskData.parametersValues[key] = value;

            item = item->next;
        }
    }

    return taskData;
}


void TaskController::registerCallback(const std::string& deviceUuid, int taskTypeUid, TaskBase* taskInstance){
    tasksMap[taskTypeUid] = taskInstance;
    taskStateInfoSyncMap[taskTypeUid] = taskInstance;

    croniot::MessageBus::instance().subscribeTaskCommand(taskTypeUid, taskInstance);
    croniot::MessageBus::instance().subscribeTaskStateInfoSync(taskTypeUid, taskInstance);
}


void TaskController::processMessageTaskData(int taskTypeUid, const std::string& message, unsigned int length){
    int64_t tStart = esp_timer_get_time();

    ESP_LOGI("TaskController", "Processing MQTT message: %s", message.c_str());


    TaskData taskData = processMessage(message);
        ESP_LOGI("TaskController", "Processing MQTT message TaskData %d", taskData.taskTypeUid);

    // The server resends a task until it hears from the device, and MQTT
    // delivers at least once: a repeated taskUid must not run again.
    if (!croniot::task::dedup::acceptOnce(taskData.taskUid)) {
        ESP_LOGW("TaskController", "Ignoring repeated task %d (type %d)", taskData.taskUid, taskData.taskTypeUid);
        return;
    }


    TaskProgressUpdate update(taskData.taskTypeUid, taskData.taskUid, "RECEIVED", 0.0, "");
            ESP_LOGI("TaskController", "Enqueuing MQTT message TaskData");

    int64_t tBeforeEnqueue = esp_timer_get_time();
    enqueueTaskProgressUpdate(update);
    int64_t tAfterEnqueue = esp_timer_get_time();
    ESP_LOGD("TaskController", "TIMING processMessageTaskData: parse=%lldus enqueue=%lldus",
             (tBeforeEnqueue-tStart), (tAfterEnqueue-tBeforeEnqueue));


    for (const auto &par : taskData.parametersValues) {
      //  std::cout << "Clave: " << par.first << " | Valor: " << par.second << std::endl;
        ESP_LOGI("TaskController", " %d  --- %s", par.first, par.second.c_str());
    }

    if(taskData.parametersValues.find(COMMON_TASK_PARAMETER_TIME) != taskData.parametersValues.end()){
        std::string time = taskData.parametersValues[COMMON_TASK_PARAMETER_TIME];
        if(CurrentDateTimeController::instance().isCurrentTime(time)){
            runTaskRightNow(taskData);
        } else {
            Storage::instance().saveFutureTask(taskTypeUid, taskData);
        }
    } else {
        runTaskRightNow(taskData);
    }
}

void TaskController::processMessageTaskStateInfoSync(int taskTypeUid, const std::string& message, unsigned int length){
    ESP_LOGI("TaskController", "Processing MQTT task sync message: %s", message.c_str());

    int taskIndex = 0;
    for(TaskBase *task : tasks){
        
        if (task == nullptr) {
            ESP_LOGE("TaskController", "Task %d is NULL!", taskIndex);
            taskIndex++;
            continue;
        }
                    
        if(task->getUid() == taskTypeUid){
            std::string currentState = task->getCurrentState();

            TaskProgressUpdate taskProgressUpdate(taskTypeUid, -1, currentState, -1.0f, "");
            enqueueTaskProgressUpdate(taskProgressUpdate);

            ESP_LOGI("TaskController", "Message enqueued successfully");
        }
        
        taskIndex++;
    }
}

void TaskController::runTaskRightNow(TaskData& taskData){
    SimpleTaskData simpleData(taskData.taskUid, taskData.parametersValues);

    ESP_LOGI("TaskController", "Run task type UID: %d", taskData.taskTypeUid);
    ESP_LOGI("TaskController", "Number of tasks in list: %zu", tasks.size());

    int taskIndex = 0;
    for(TaskBase *task : tasks){
        
        if (task == nullptr) {
            ESP_LOGE("TaskController", "Task %d is NULL!", taskIndex);
            taskIndex++;
            continue;
        }
        
        ESP_LOGI("TaskController", "Task %d UID: %d", taskIndex, task->getUid());
        
        if(task->getUid() == taskData.taskTypeUid){
            ESP_LOGI("TaskController", "Found matching task %d, enqueuing message", taskIndex);
            task->enqueueMessage(simpleData);
            ESP_LOGI("TaskController", "Message enqueued successfully");
        }
        
        taskIndex++;
    }
    
    ESP_LOGI("TaskController", "runTaskRightNow completed");
}


std::string TaskController::byteArrayToString(uint8_t* data, unsigned int length) {
    return std::string(reinterpret_cast<char*>(data), length);
}

void TaskController::reportInterruptedTasks() {
    const char* reason = resetReasonText(esp_reset_reason());
    for (TaskBase* task : tasks) {
        if (task == nullptr) continue;
        int taskUid = 0;
        if (!croniot::task::runrecord::takeInterrupted(task->getUid(), &taskUid)) continue;

        ESP_LOGW("TaskController", "Task %d of type %d was interrupted by a restart (%s)",
                 taskUid, task->getUid(), reason);
        TaskProgressUpdate aborted(task->getUid(), taskUid, croniot::task::kStateAborted, 0.0f,
                                   std::string("The device restarted while the task was running (") +
                                       reason + ")");
        enqueueTaskProgressUpdate(aborted);
    }
}

void TaskController::finishIfStillRunning(int taskTypeUid, int taskUid) {
    if (!croniot::task::runrecord::isRunning(taskTypeUid, taskUid)) return;
    ESP_LOGW("TaskController", "Task %d of type %d ended without a final state", taskUid, taskTypeUid);
    TaskProgressUpdate error(taskTypeUid, taskUid, croniot::task::kStateError, 0.0f,
                             "The task ended without reporting a result");
    enqueueTaskProgressUpdate(error);
}

void TaskController::enqueueTaskProgressUpdate(TaskProgressUpdate& taskProgressUpdate){
    // Bookkeeping first, in the task's own thread: the record of a started
    // task is in NVS before the task touches any hardware.
    if (taskProgressUpdate.state == croniot::task::kStateRunning && taskProgressUpdate.taskUid >= 0) {
        croniot::task::runrecord::markRunning(taskProgressUpdate.taskTypeUid, taskProgressUpdate.taskUid);
    } else if (croniot::task::isTerminalState(taskProgressUpdate.state)) {
        croniot::task::runrecord::clear(taskProgressUpdate.taskTypeUid, taskProgressUpdate.taskUid);
        recordFinalState(taskProgressUpdate);
    }

    if (progressUpdateQueue == nullptr) return;

    auto* copy = new TaskProgressUpdate(taskProgressUpdate);
    if (!copy) return;

    if (xQueueSend(progressUpdateQueue, &copy, portMAX_DELAY) != pdPASS) {
        delete copy;
    }
}

