##
# @file CMakeLists.txt
# @brief Mini Apps firmware for the ki-board hardware (T5AI-Core).
#        One launcher firmware hosting several Mini Apps (calendar, to-do,
#        2048, ragdoll cat) with cloud voice + on-device MCP tools.
#

set(APP_PATH ${CMAKE_CURRENT_LIST_DIR})
set(CORE_PATH ${APP_PATH}/core)

file(STRINGS "${APP_PATH}/VERSION" AK_PROJECT_VERSION LIMIT_COUNT 1)
string(STRIP "${AK_PROJECT_VERSION}" AK_PROJECT_VERSION)

aux_source_directory(${APP_PATH}/src APP_SRCS)
aux_source_directory(${APP_PATH}/src/framework APP_FW_SRCS)
aux_source_directory(${APP_PATH}/src/voice APP_VOICE_SRCS)
aux_source_directory(${APP_PATH}/src/storage APP_STORE_SRCS)
aux_source_directory(${APP_PATH}/src/apps APP_MINI_SRCS)
aux_source_directory(${CORE_PATH}/src CORE_SRCS)

add_library(${EXAMPLE_LIB})

target_sources(${EXAMPLE_LIB}
    PRIVATE
        ${APP_SRCS}
        ${APP_FW_SRCS}
        ${APP_VOICE_SRCS}
        ${APP_STORE_SRCS}
        ${APP_MINI_SRCS}
        ${CORE_SRCS}
)

target_include_directories(${EXAMPLE_LIB}
    PRIVATE
        ${APP_PATH}/include
        ${APP_PATH}/src/framework
        ${APP_PATH}/src/voice
        ${APP_PATH}/src/storage
        ${CORE_PATH}/include
        # T5AI SPI DMA needs an explicit cache clean for PSRAM framebuffers.
        ${CMAKE_SOURCE_DIR}/platform/T5AI/t5_os/ap/components/cmsis/CMSIS_5/CMSIS/Core/Include
        ${CMAKE_SOURCE_DIR}/platform/T5AI/t5_os/ap/components/cmsis/CMSIS_5/Device/Beken/armstar
)

target_compile_definitions(${EXAMPLE_LIB}
    PRIVATE PROJECT_VERSION=\"${AK_PROJECT_VERSION}\"
)

if(CONFIG_AK_MINIAPPS_VOICE STREQUAL "y")
    target_compile_definitions(${EXAMPLE_LIB} PRIVATE AK_VOICE_CLOUD=1)
endif()
