# 在独立可执行文件内重编译验证器；测试锚不会进入应用或助手。
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/test-trust")
set(test_keys "${CMAKE_CURRENT_LIST_DIR}/trust/keys.json")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${test_keys}")
execute_process(COMMAND "${Python3_EXECUTABLE}" "${EKC_EMBED}" "${test_keys}"
    "${CMAKE_CURRENT_BINARY_DIR}/test-trust/UpdateTrustPins.inc" RESULT_VARIABLE test_trust_result)
if(NOT test_trust_result EQUAL 0)
    message(FATAL_ERROR "Invalid test keys")
endif()
add_executable(test_update_trust "${CMAKE_CURRENT_LIST_DIR}/test_update_trust.cpp"
    "${EKC_TRUST_ROOT}/src/core/update/ManifestTrust.cpp")
target_include_directories(test_update_trust PRIVATE "${EKC_TRUST_ROOT}/src" "${CMAKE_CURRENT_BINARY_DIR}/test-trust")
target_link_libraries(test_update_trust PRIVATE EasyKiEd25519 Qt6::Core Qt6::Test)
add_test(NAME test_update_trust COMMAND test_update_trust)
set_tests_properties(test_update_trust PROPERTIES LABELS "unit;fast")
