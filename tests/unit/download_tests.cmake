# 更新下载测试通过模拟网络与临时目录运行，禁止依赖真实联网和安装环境。
add_executable(test_update_download "${CMAKE_CURRENT_LIST_DIR}/test_update_download.cpp")
target_link_libraries(test_update_download PRIVATE Qt6::Test Qt6::Network EasyKiConverterServices)
add_test(NAME test_update_download COMMAND test_update_download)
set_tests_properties(test_update_download PROPERTIES LABELS "unit;fast")
