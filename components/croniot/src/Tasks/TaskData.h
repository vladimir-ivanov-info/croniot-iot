#ifndef TASKDATA_H
#define TASKDATA_H

#include <map>
#include <string>

class TaskData {

    public:
        int taskTypeUid = 0;
        int taskUid = 0;
        std::map<int, std::string> parametersValues;

};

#endif