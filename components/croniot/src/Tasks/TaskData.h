#ifndef TASKDATA_H
#define TASKDATA_H

#include <map>

class TaskData {

    public:
        int taskTypeUid = 0;
        int taskUid = 0;  // 0 = no identity (a message without taskUid is never deduplicated)
        std::map<int, std::string> parametersValues;

};

#endif