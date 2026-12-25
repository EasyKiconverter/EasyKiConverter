# 主程序和独立助手共享相同的只读信任锚及 Ed25519 实现。
include(FetchContent)
enable_language(C)
set(EKC_TRUST_ROOT "${CMAKE_CURRENT_LIST_DIR}/..")
set(EKC_PINS "${EKC_TRUST_ROOT}/config/update-trust.json")
set(EKC_EMBED "${EKC_TRUST_ROOT}/cmake/embed_update_trust.py")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${EKC_PINS}" "${EKC_EMBED}")
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/trust")
execute_process(COMMAND "${Python3_EXECUTABLE}" "${EKC_EMBED}" "${EKC_PINS}"
    "${CMAKE_CURRENT_BINARY_DIR}/trust/UpdateTrustPins.inc" RESULT_VARIABLE trust_result)
if(NOT trust_result EQUAL 0)
    message(FATAL_ERROR "Invalid update trust configuration")
endif()
FetchContent_Declare(ekc_monocypher
    URL https://monocypher.org/download/monocypher-4.0.3.tar.gz
    URL_HASH SHA512=40904ada5c7ee4f7741733e38b69a30a4b0561cbffba5ffe7c2dce16136d540251ec0d9056ff606510d3b5b708fb8a40db7e0870d4a0b2dc17ba2bfb880f8965
    TLS_VERIFY TRUE)
FetchContent_MakeAvailable(ekc_monocypher)
set(EKC_CRYPTO "${ekc_monocypher_SOURCE_DIR}/src")
add_library(EasyKiEd25519 STATIC "${EKC_CRYPTO}/monocypher.c" "${EKC_CRYPTO}/optional/monocypher-ed25519.c")
target_include_directories(EasyKiEd25519 PUBLIC "${EKC_CRYPTO}" "${EKC_CRYPTO}/optional")
add_library(EasyKiUpdateTrust STATIC "${EKC_TRUST_ROOT}/src/core/update/ManifestTrust.cpp")
target_include_directories(EasyKiUpdateTrust PUBLIC "${EKC_TRUST_ROOT}/src" PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/trust")
target_link_libraries(EasyKiUpdateTrust PRIVATE EasyKiEd25519)
set_target_properties(EasyKiUpdateTrust EasyKiEd25519 PROPERTIES
    AUTOMOC OFF AUTOUIC OFF AUTORCC OFF POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    target_compile_options(EasyKiUpdateTrust PRIVATE /utf-8)
endif()
