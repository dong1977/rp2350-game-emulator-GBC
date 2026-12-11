# Generated Cmake Pico project file

cmake_minimum_required(VERSION 3.13)

set(PICO_BUILD_TYPE Speed)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Initialise pico_sdk from installed location
# (note this can come from environment, CMake cache etc)

# == DO NOT EDIT THE FOLLOWING LINES for the Raspberry Pi Pico VS Code Extension to work ==
if(WIN32)
    set(USERHOME $ENV{USERPROFILE})
else()
    set(USERHOME $ENV{HOME})
endif()
set(sdkVersion 2.2.0)
set(toolchainVersion 13_2_Rel1)
set(picotoolVersion 2.2.0-a4)
set(picoVscode ${USERHOME}/.pico-sdk/cmake/pico-vscode.cmake)
if (EXISTS ${picoVscode})
    include(${picoVscode})
endif()
# ====================================================================================
set(PICO_BOARD pico2 CACHE STRING "Board type")
set(PICO_FLASH_SIZE_BYTES 8388608) # 8MB
# Pull in Raspberry Pi Pico SDK (must be before project)
include(pico_sdk_import.cmake)

project(gameboy_cgb C CXX ASM)

# Initialise the Raspberry Pi Pico SDK
pico_sdk_init()


#target_compile_options(gameboy_cgb PRIVATE -O3 -flto)
#target_link_options(gameboy_cgb PRIVATE -O3 -flto)
# Add executable. Default name is the project name, version 0.1

add_executable(gameboy_cgb main.c st7789.c gb_audio.c AsciiLib.c image.s)

pico_set_program_name(gameboy_cgb "gameboy_cgb")
pico_set_program_version(gameboy_cgb "0.1")

target_compile_options(gameboy_cgb PRIVATE -O2)
target_link_options(gameboy_cgb PRIVATE -O2)
# Generate PIO header
#pico_generate_pio_header(gameboy_cgb ${CMAKE_CURRENT_LIST_DIR}/blink.pio)
pico_generate_pio_header(gameboy_cgb ${CMAKE_CURRENT_LIST_DIR}/tft_parallel.pio)
pico_generate_pio_header(gameboy_cgb ${CMAKE_CURRENT_LIST_DIR}/gb_audio_i2s.pio)

# Modify the below lines to enable/disable output over UART/USB
pico_enable_stdio_uart(gameboy_cgb 0)
pico_enable_stdio_usb(gameboy_cgb 1)

# Add the standard library to the build


# Add the standard include files to the build
target_include_directories(gameboy_cgb PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}
)

# Add any user requested libraries
target_link_libraries(gameboy_cgb 
        pico_stdlib
        pico_bootrom
        hardware_dma
        hardware_irq
        hardware_pio
        hardware_timer
        hardware_gpio
        pico_multicore
        hardware_sync hardware_pll
        hardware_clocks       
        )

pico_add_extra_outputs(gameboy_cgb)

