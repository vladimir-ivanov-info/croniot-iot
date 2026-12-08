#include <sstream>  // <--- necesario para std::istringstream
#include <map>
#include <string>
#include "esp_log.h"
#include "esp_timer.h"
#include "CJsonPtr.h"
#include "TaskController.h"
#include "TaskScheduler.h"
#include "comm/MessageBus.h"

void TaskController::init(){

    ESP_LOGI("TaskController", "Tasks total: %d", tasks.size());
    //Important to declare before creating the tasks!
    progressUpdateQueue = xQueueCreate(10, sizeof(TaskProgressUpdate*));
    if (progressUpdateQueue == nullptr) {
        ESP_LOGE("TaskController", "Failed to create progressUpdateQueue");
    }

    
    for(TaskBase *task : tasks){
        task->init();
        ESP_LOGI("TaskController", "init done");

        task->run();
        ESP_LOGI("TaskController", "task->run %d", task->getUid());
    }

    // 6 KB: it reads and writes the scheduled tasks in LittleFS.
    xTaskCreate(taskFunction, "TaskController", 6144, this, 5, &taskHandle);

    xTaskCreate(taskProgressUpdateFunction, "TaskProgressUpdateFunction", 2*4096, this, 5, &taskProgressUpdateHandle);


    ESP_LOGI("TaskController", "Initialized...");

}

void TaskController::taskFunction(void* pvParameters) {
    TaskController* taskInstance = static_cast<TaskController*>(pvParameters);

    ESP_LOGI("TaskController", "Task loop1 running...");

    while (true) {
        vTaskDelay(1000 / portTICK_PERIOD_MS);

        // Scheduled tasks (Tasks/TaskScheduler.h): store the new ones here,
        // where the stack has room for LittleFS, then run those whose
        // minute has come.
        for (TaskScheduler::StoreOutcome& outcome : TaskScheduler::instance().storePending()) {
            TaskProgressUpdate update(outcome.task.taskTypeUid, outcome.task.taskUid,
                                      outcome.stored ? "STORED_LOCALLY_IN_DESTINATION" : "ERROR", 0.0, outcome.error);
            taskInstance->enqueueTaskProgressUpdate(update);
        }
        for (TaskData& taskData : TaskScheduler::instance().takeDue()) {
            ESP_LOGI("TaskController", "Running scheduled task %d/%d", taskData.taskTypeUid, taskData.taskUid);
            taskInstance->runTaskRightNow(taskData);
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

    // With a start time, the task may be kept in flash for later; the
    // TaskController task stores it and reports STORED_LOCALLY_IN_DESTINATION.
    std::string scheduleError;
    switch (TaskScheduler::instance().accept(taskData, scheduleError)) {
        case TaskScheduler::Decision::RunNow:
            runTaskRightNow(taskData);
            break;
        case TaskScheduler::Decision::Deferred:
            break;
        case TaskScheduler::Decision::Rejected: {
            TaskProgressUpdate rejected(taskData.taskTypeUid, taskData.taskUid, "ERROR", 0.0, scheduleError);
            enqueueTaskProgressUpdate(rejected);
            break;
        }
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

void TaskController::enqueueTaskProgressUpdate(TaskProgressUpdate& taskProgressUpdate){
    if (progressUpdateQueue == nullptr) return;

    auto* copy = new TaskProgressUpdate(taskProgressUpdate);
    if (!copy) return;

    if (xQueueSend(progressUpdateQueue, &copy, portMAX_DELAY) != pdPASS) {
        delete copy;
    }
}

