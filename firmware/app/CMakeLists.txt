cmake_minimum_required(VERSION 3.22)

#
# This file is generated only once,
# and is not re-generated if converter is called multiple times.
#
# User is free to modify the file as much as necessary
#

# Setup compiler settings
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)


# Define the build type
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Debug")
endif()

# Set the project name
set(CMAKE_PROJECT_NAME app)

# Enable compile command to ease indexing with e.g. clangd
set(CMAKE_EXPORT_COMPILE_COMMANDS TRUE)

# Core project settings
project(${CMAKE_PROJECT_NAME})
message("Build type: " ${CMAKE_BUILD_TYPE})

# Enable CMake support for ASM and C languages
enable_language(C ASM)

# Keep this PC's paths out of assert() messages and debug info (the build ID covers both), so every checkout builds the same image
get_filename_component(FW ${CMAKE_SOURCE_DIR}/.. ABSOLUTE)
get_filename_component(TOOLS ${CMAKE_C_COMPILER} DIRECTORY)
add_compile_options(-ffile-prefix-map=${FW}=. -ffile-prefix-map=${TOOLS}=tools -gno-record-gcc-switches)

# Create an executable object type
add_executable(${CMAKE_PROJECT_NAME})

# Add STM32CubeMX generated sources
add_subdirectory(cmake/stm32cubemx)

# The app starts after the MCUboot header at 0x08010400
target_compile_definitions(stm32cubemx INTERFACE VECT_TAB_OFFSET=0x10400)

# Link directories setup
target_link_directories(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined library search paths
)

# Add sources to executable
target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user sources here
    User/usb.c
    User/update.c
    User/infer.c
    User/infer_task.c
    User/alive.c
    User/crash.c
    User/log.c
    User/led.c
    ../nn.c
    ../boot/flash_map.c
    ../mcuboot/boot/bootutil/src/bootutil_public.c
    ../tinyusb/src/tusb.c
    ../tinyusb/src/common/tusb_fifo.c
    ../tinyusb/src/device/usbd.c
    ../tinyusb/src/class/cdc/cdc_device.c
    ../tinyusb/src/portable/st/stm32_fsdev/dcd_stm32_fsdev.c
    ../tinyusb/src/portable/st/stm32_fsdev/fsdev_common.c
)

# Number type of the inference code: -DNN_TYPE=INT8, INT16 or FLOAT32 (nn.h stops the build otherwise).
# Only these two files see it, so the names cannot clash with HAL, TinyUSB or MCUboot
set(NN_TYPE INT8 CACHE STRING "INT8, INT16 or FLOAT32")
set_source_files_properties(User/infer.c ../nn.c PROPERTIES
    COMPILE_DEFINITIONS "${NN_TYPE}"
    COMPILE_OPTIONS "-Wextra;-Werror;-Wdouble-promotion"
)
set_property(SOURCE ../nn.c APPEND PROPERTY COMPILE_OPTIONS -O2) # speed over size; the rest stays -Os

# Add include paths
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined include paths
    User
    ..
    ../boot/include
    ../mcuboot/boot/bootutil/include
    ../mcuboot/boot/bootutil/src
    ../tinyusb/src
)

# Add project symbols (macros)
target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined symbols
)

# User/crash.c puts the build ID in the dump, crash.py finds the ELF with it
target_link_options(${CMAKE_PROJECT_NAME} PRIVATE -Wl,--build-id=sha1)

# Remove wrong libob.a library dependency when using cpp files
list(REMOVE_ITEM CMAKE_C_IMPLICIT_LINK_LIBRARIES ob)

# Add linked libraries
target_link_libraries(${CMAKE_PROJECT_NAME}
    stm32cubemx

    # Add user defined libraries
)
