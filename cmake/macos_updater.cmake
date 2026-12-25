# Sparkle 仅接入带签名订阅源的发行构建；普通本地构建不自动下载框架。
enable_language(OBJCXX)
target_sources(EasyKiConverterServices PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/../src/update/MacInstallStrategy.mm"
    "${CMAKE_CURRENT_LIST_DIR}/../src/update/MacInstallStrategy.h")
set_target_properties(EasyKiConverterServices PROPERTIES OBJCXX_STANDARD 17 OBJCXX_STANDARD_REQUIRED YES)
set_source_files_properties("${CMAKE_CURRENT_LIST_DIR}/../src/update/MacInstallStrategy.mm"
    TARGET_DIRECTORY EasyKiConverterServices PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
target_link_libraries(EasyKiConverterServices PRIVATE "-framework Foundation" "-framework Security")
set(EASYKI_SPARKLE_FRAMEWORK "" CACHE PATH "Reviewed Sparkle.framework 2.11+ for signed macOS bundles")
if(EASYKI_SPARKLE_FRAMEWORK)
    if(NOT EXISTS "${EASYKI_SPARKLE_FRAMEWORK}/Headers/Sparkle.h")
        message(FATAL_ERROR "Missing Sparkle.framework headers")
    endif()
    target_compile_definitions(EasyKiConverterServices PRIVATE EASYKI_HAS_SPARKLE=1)
    target_link_libraries(EasyKiConverterServices PUBLIC "${EASYKI_SPARKLE_FRAMEWORK}")
endif()
