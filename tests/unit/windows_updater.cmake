# 支持独立安装助手验证，不依赖 Qt 测试启动器。
set(EKC_NATIVE_TESTS "${CMAKE_CURRENT_LIST_DIR}")
add_executable(test_windows_install_verification
    "${EKC_NATIVE_TESTS}/test_windows_install_verification.cpp" "${CMAKE_BINARY_DIR}/windows_meta.rc")
target_include_directories(test_windows_install_verification PRIVATE "${EKC_NATIVE_TESTS}/../..")
target_compile_definitions(test_windows_install_verification PRIVATE EXPECTED_VERSION=L"${APP_DISPLAY_VERSION}")
target_link_libraries(test_windows_install_verification PRIVATE EasyKiWindowsUpdateBridge bcrypt version)
add_test(NAME test_windows_install_verification COMMAND test_windows_install_verification)
set_tests_properties(test_windows_install_verification PROPERTIES LABELS "unit;fast")

# 仅在临时目录运行本机进程协议和 ZIP 文件切换，不调用管理员安装程序。
add_executable(test_windows_lifecycle "${EKC_NATIVE_TESTS}/test_windows_lifecycle.cpp")
target_link_libraries(test_windows_lifecycle PRIVATE EasyKiWindowsUpdateBridge EasyKiPortableUpdate)
target_compile_definitions(test_windows_lifecycle PRIVATE NOMINMAX UNICODE _UNICODE)
set_target_properties(test_windows_lifecycle PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
if(MINGW)
    target_link_options(test_windows_lifecycle PRIVATE -static)
elseif(MSVC)
    target_compile_options(test_windows_lifecycle PRIVATE /utf-8)
endif()
add_dependencies(test_windows_lifecycle easyki-update-worker)
add_test(NAME test_windows_lifecycle COMMAND "${Python3_EXECUTABLE}"
    "${EKC_NATIVE_TESTS}/test_windows_lifecycle.py" "$<TARGET_FILE:test_windows_lifecycle>" "$<TARGET_FILE:easyki-update-worker>")
set_tests_properties(test_windows_lifecycle PROPERTIES LABELS "integration;updater" TIMEOUT 95)
