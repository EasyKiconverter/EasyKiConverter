# 安装助手只依赖系统 API 和静态库，不加载待替换目录中的 Qt。
include(FetchContent)
set(EKC_NATIVE_ROOT "${CMAKE_CURRENT_LIST_DIR}/..")
set(EKC_WINDOWS "${EKC_NATIVE_ROOT}/src/update")

# 固定源码及摘要，禁用 miniz 自带的命令行工具、安装规则和写入 API。
FetchContent_Declare(ekc_miniz
    URL https://codeload.github.com/richgel999/miniz/tar.gz/refs/tags/3.1.2
    URL_HASH SHA256=98468f8924934b723276680f85238b6c78bf1f8b49b4459cc9b7214a20e2e9fb
    TLS_VERIFY TRUE
    SOURCE_SUBDIR easyki-no-subproject)
FetchContent_MakeAvailable(ekc_miniz)
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/miniz")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/miniz/miniz_export.h" "#define MINIZ_EXPORT\n")
add_library(EasyKiPortableArchive STATIC
    "${ekc_miniz_SOURCE_DIR}/miniz.c"
    "${ekc_miniz_SOURCE_DIR}/miniz_tinfl.c"
    "${ekc_miniz_SOURCE_DIR}/miniz_zip.c")
target_include_directories(EasyKiPortableArchive PUBLIC "${ekc_miniz_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/miniz")
target_compile_definitions(EasyKiPortableArchive PUBLIC
    MINIZ_NO_DEFLATE_APIS MINIZ_NO_ZLIB_APIS MINIZ_NO_STDIO)
add_library(EasyKiWindowsUpdateBridge STATIC
    "${EKC_WINDOWS}/WindowsNative.cpp" "${EKC_WINDOWS}/WindowsNative.h"
    "${EKC_WINDOWS}/WindowsUpdateBridge.cpp" "${EKC_WINDOWS}/WindowsUpdateBridge.h"
    "${EKC_WINDOWS}/WindowsInstallVerification.h")
target_include_directories(EasyKiWindowsUpdateBridge PUBLIC "${EKC_NATIVE_ROOT}/src")
target_link_libraries(EasyKiWindowsUpdateBridge PRIVATE EasyKiUpdateTrust bcrypt shell32 version wintrust crypt32 advapi32 user32)
add_library(EasyKiPortableUpdate STATIC "${EKC_WINDOWS}/WindowsPortable.cpp" "${EKC_WINDOWS}/WindowsPortable.h")
target_link_libraries(EasyKiPortableUpdate PRIVATE EasyKiWindowsUpdateBridge EasyKiPortableArchive)
add_executable(easyki-update-worker WIN32 "${EKC_WINDOWS}/WindowsInstallWorker.cpp")
target_link_libraries(easyki-update-worker PRIVATE EasyKiWindowsUpdateBridge EasyKiPortableUpdate EasyKiUpdateTrust shell32)
set_target_properties(EasyKiWindowsUpdateBridge EasyKiPortableArchive EasyKiPortableUpdate easyki-update-worker
    PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
foreach(native_target EasyKiWindowsUpdateBridge EasyKiPortableUpdate easyki-update-worker)
    target_compile_definitions(${native_target} PRIVATE NOMINMAX UNICODE _UNICODE)
    if(MSVC)
        target_compile_options(${native_target} PRIVATE /utf-8)
    endif()
endforeach()
if(MINGW)
    target_link_options(easyki-update-worker PRIVATE -static -municode)
endif()
if(TARGET easyki_log_worker)
    target_link_libraries(easyki_log_worker PRIVATE EasyKiWindowsUpdateBridge)
endif()
if(TARGET appEasyKiconverter_Cpp_Version)
    add_dependencies(appEasyKiconverter_Cpp_Version easyki-update-worker)
    install(TARGETS easyki-update-worker RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()
