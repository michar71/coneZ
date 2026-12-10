cmake_minimum_required(VERSION 3.16)
project(conez-simulator LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

# ---- Version / build number ----
set(VERSION_MAJOR 0)
set(VERSION_MINOR 1)
set(BUILDNUM_FILE "${CMAKE_SOURCE_DIR}/buildnum.txt")
if(EXISTS "${BUILDNUM_FILE}")
    file(READ "${BUILDNUM_FILE}" _BUILDNUM)
    string(STRIP "${_BUILDNUM}" _BUILDNUM)
else()
    set(_BUILDNUM 0)
endif()
math(EXPR BUILD_NUMBER "${_BUILDNUM} + 1")

find_package(Qt6 REQUIRED COMPONENTS Widgets Network)
find_package(ZLIB REQUIRED)

# ---- wasm3 static library (pure C) ----
file(GLOB WASM3_SOURCES thirdparty/wasm3/source/*.c)
add_library(m3 STATIC ${WASM3_SOURCES})
target_include_directories(m3 PUBLIC thirdparty/wasm3/source)
target_compile_definitions(m3 PRIVATE
    d_m3HasWASI=0
    d_m3LogOutput=0
)
# Suppress warnings in vendored code
target_compile_options(m3 PRIVATE -w)

# ---- Embedded compilers (pure C, single-TU each) ----
# Separate libraries because both compilers share file names (buf.c, expr.c, etc.)
# and need different -I paths to resolve #include "file.c" correctly.

add_library(bas2wasm-embed STATIC src/compiler/bas2wasm_embed.c)
target_include_directories(bas2wasm-embed PRIVATE
    ${CMAKE_SOURCE_DIR}/../../tools/bas2wasm
)
target_compile_definitions(bas2wasm-embed PRIVATE BUILD_NUMBER=${BUILD_NUMBER})
target_compile_options(bas2wasm-embed PRIVATE -w)

add_library(c2wasm-embed STATIC src/compiler/c2wasm_embed.c)
target_include_directories(c2wasm-embed PRIVATE
    ${CMAKE_SOURCE_DIR}/../../tools/c2wasm
)
target_compile_definitions(c2wasm-embed PRIVATE BUILD_NUMBER=${BUILD_NUMBER})
target_compile_options(c2wasm-embed PRIVATE -w)

# ---- firmware WASM imports compiled unchanged ----
# The string imports (BASIC strings, the string pool and low heap) and the
# FORMAT / printf / snprintf / sscanf imports are the FIRMWARE's own source
# files, not a simulator copy: the simulator used to keep hand-mirrored copies
# and they drifted (documentation/known-bugs.txt #180). They reach WASM memory
# only through the wasm_mem_* helpers in wasm_psram_glue.cpp, which use plain
# memory here (d_m3UsePsramMemory is not defined), and print through
# printfnl(), which src/wasm/sim_fw_shim.cpp supplies.
#
# A separate library so that the firmware's include directory and the
# printManager.h stand-in are visible to these files only.
set(FW_WASM_DIR ${CMAKE_SOURCE_DIR}/../../firmware/src/wasm)
add_library(fw-wasm-shared STATIC
    ${FW_WASM_DIR}/wasm_imports_string.cpp
    ${FW_WASM_DIR}/wasm_format.cpp
    ${FW_WASM_DIR}/wasm_psram_glue.cpp
)
target_include_directories(fw-wasm-shared PRIVATE
    ${FW_WASM_DIR}
    src/wasm/fwshim
)
target_compile_definitions(fw-wasm-shared PRIVATE INCLUDE_WASM)
target_link_libraries(fw-wasm-shared PUBLIC m3)

# ---- simulator executable ----
set(SIM_SOURCES
    src/main.cpp
    src/mainwindow.cpp
    src/gui/led_strip_widget.cpp
    src/gui/console_widget.cpp
    src/gui/sensor_panel.cpp
    src/state/led_state.cpp
    src/state/sensor_state.cpp
    src/state/sim_config.cpp
    src/state/cue_engine.cpp
    src/state/mqtt_client.cpp
    src/state/artnet_sender.cpp
    src/state/artnet_receiver.cpp
    src/wasm/sim_wasm_runtime.cpp
    src/wasm/sim_wasm_imports_led.cpp
    src/wasm/sim_wasm_imports_sensors.cpp
    src/wasm/sim_wasm_imports_datetime.cpp
    src/wasm/sim_wasm_imports_system.cpp
    src/wasm/sim_wasm_imports_io.cpp
    src/wasm/sim_wasm_imports_file.cpp
    src/wasm/sim_wasm_imports_math.cpp
    src/wasm/sim_fw_shim.cpp
    src/wasm/sim_wasm_imports_gpio.cpp
    src/wasm/sim_wasm_imports_compression.cpp
    src/wasm/sim_wasm_imports_deflate.cpp
    src/state/inflate_util.cpp
    src/state/deflate_util.cpp
    src/worker/wasm_worker.cpp
    src/worker/compiler_worker.cpp
)

add_executable(conez-simulator ${SIM_SOURCES})

target_include_directories(conez-simulator PRIVATE
    src
    src/gui
    src/state
    src/wasm
    src/worker
    thirdparty/wasm3/source
)

target_compile_definitions(conez-simulator PRIVATE
    VERSION_MAJOR=${VERSION_MAJOR}
    VERSION_MINOR=${VERSION_MINOR}
    BUILD_NUMBER=${BUILD_NUMBER}
)

target_link_libraries(conez-simulator PRIVATE Qt6::Widgets Qt6::Network fw-wasm-shared m3 bas2wasm-embed c2wasm-embed ZLIB::ZLIB m)

# ---- headless runner: the same WASM runtime and host imports, no GUI ----
# Used by the compilers' runtime tests (tools/bas2wasm: make test-sim).
add_executable(conez-wasm-run
    src/wasm_run_main.cpp
    src/state/led_state.cpp
    src/state/sensor_state.cpp
    src/state/sim_config.cpp
    src/state/cue_engine.cpp
    src/wasm/sim_wasm_runtime.cpp
    src/wasm/sim_wasm_imports_led.cpp
    src/wasm/sim_wasm_imports_sensors.cpp
    src/wasm/sim_wasm_imports_datetime.cpp
    src/wasm/sim_wasm_imports_system.cpp
    src/wasm/sim_wasm_imports_io.cpp
    src/wasm/sim_wasm_imports_file.cpp
    src/wasm/sim_wasm_imports_math.cpp
    src/wasm/sim_fw_shim.cpp
    src/wasm/sim_wasm_imports_gpio.cpp
    src/wasm/sim_wasm_imports_compression.cpp
    src/wasm/sim_wasm_imports_deflate.cpp
    src/state/inflate_util.cpp
    src/state/deflate_util.cpp
)
target_include_directories(conez-wasm-run PRIVATE
    src src/state src/wasm thirdparty/wasm3/source
)
target_link_libraries(conez-wasm-run PRIVATE Qt6::Core fw-wasm-shared m3 ZLIB::ZLIB m)

# Increment build number after successful build
add_custom_command(TARGET conez-simulator POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E echo "${BUILD_NUMBER}" > "${BUILDNUM_FILE}"
    COMMENT "Build number: ${BUILD_NUMBER}"
)
