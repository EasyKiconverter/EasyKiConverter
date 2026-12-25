# 只在桌面 Linux 目标中使用本机进程、锁和文件交换接口。
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_sources(EasyKiConverterServices PRIVATE
        "${CMAKE_CURRENT_LIST_DIR}/../src/update/LinuxInstallStrategy.cpp"
        "${CMAKE_CURRENT_LIST_DIR}/../src/update/LinuxInstallStrategy.h"
        "${CMAKE_CURRENT_LIST_DIR}/../src/update/LinuxUpdateFiles.h")
endif()
