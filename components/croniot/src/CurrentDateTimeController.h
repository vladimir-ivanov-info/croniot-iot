#ifndef CURRENTDATETIMECONTROLLER_H
#define CURRENTDATETIMECONTROLLER_H

#include <cstdint>
#include <mutex>
#include <string>

#include "DateTime.h"
#include "network/http/HttpController.h"
#include "network/http/HttpProvider.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "StringUtil.h"

// Time of day of the board, learned from the server (POST /hour, /minute,
// /second): the server's local wall-clock time (Europe/Madrid in the VPS,
// docker-compose.prod.yml `TZ`), which is also the time the user picks in
// the app. No date, no zone. Kept from the uptime timer since the last
// sync, so it does not drift with the task's own delays; re-synced every
// 10 minutes, and every 30 s until the first sync works.
//
// Until a sync has worked the time is unknown: isSynced() is false and the
// scheduler does not run anything (before, a failed sync set the clock to
// 00:00 and tasks for midnight could fire).
class CurrentDateTimeController {

    public:

        static CurrentDateTimeController& instance() {
            static CurrentDateTimeController _instance;  // Simplified singleton
            return _instance;
        }

        // True when the time was received from the server. Keeps the
        // previous value if it fails or the answer is malformed.
        bool synchronizeWithServer(); //TODO simplify in 1 query later

        void run();

        // Updated once a second by the clock task, for whoever reads the
        // fields directly (the firmware's SensorCurrentTime). 00:00:00 until
        // synced.
        DateTime *getDateTime(){ return dateTime; }

        bool isSynced();

        // Current minute of the day (0..1439). False while not synced.
        bool currentMinuteOfDay(int& minuteOfDay);

        // True when `time` ("H:M") is the current minute. False if the
        // clock is not synced or `time` is malformed (never aborts).
        bool isCurrentTime(const std::string& time);


    private:
        CurrentDateTimeController() : dateTime(new DateTime()){}

        DateTime *dateTime;

        std::mutex mutex_;
        bool synced_ = false;
        int secondOfDayAtSync_ = 0;
        int64_t uptimeUsAtSync_ = 0;

        bool currentSecondOfDay(int& secondOfDay);

        static void taskFunction(void* pvParameters);
        TaskHandle_t taskHandle;
};


#endif
