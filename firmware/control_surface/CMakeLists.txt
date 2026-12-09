# SPDX-License-Identifier: PolyForm-Shield-1.0.0
cmake_minimum_required(VERSION 3.13)
set(PICO_BOARD pico)
include($ENV{PICO_SDK_PATH}/external/pico_sdk_import.cmake)
project(control_surface C CXX ASM)
pico_sdk_init()

add_executable(control_surface
    src/hw/main.c src/hw/leds_hw.c src/hw/i2c_hw.c
    src/pure/pot_filter.c src/pure/inputs.c src/pure/power.c src/pure/limiter.c
    src/pure/tribuf.c src/pure/link.c src/pure/render.c src/pure/face.c src/pure/anim.c src/pure/led_geo.c)
pico_generate_pio_header(control_surface ${CMAKE_CURRENT_LIST_DIR}/src/hw/ws2812.pio)
target_compile_options(control_surface PRIVATE -Wall -Wextra)
target_compile_definitions(control_surface PRIVATE
    PICO_STDIO_USB_STDOUT_TIMEOUT_US=1000   # jamais plus d'1 ms bloque par le port de debug
    PICO_STDIO_USB_CONNECT_WAIT_TIMEOUT_MS=0)
target_link_libraries(control_surface PRIVATE
    pico_stdlib pico_i2c_slave hardware_adc hardware_dma hardware_i2c hardware_pio hardware_irq hardware_sync)
pico_enable_stdio_usb(control_surface 1)
pico_enable_stdio_uart(control_surface 0)
pico_add_extra_outputs(control_surface)
