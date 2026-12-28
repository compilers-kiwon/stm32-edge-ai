# MCUboot 부트로더. 시작 코드와 HAL 은 CubeMX 가 만든 app 폴더의 것을 함께 쓴다.
cmake_minimum_required(VERSION 3.22)
project(boot C ASM)

set(APP ${CMAKE_SOURCE_DIR}/../app)
set(HAL ${APP}/Drivers/STM32H5xx_HAL_Driver)
set(BL ${CMAKE_SOURCE_DIR}/../mcuboot/boot/bootutil)
set(EXT ${CMAKE_SOURCE_DIR}/../mcuboot/ext)

get_filename_component(FW ${CMAKE_SOURCE_DIR}/.. ABSOLUTE)
add_compile_options(-fmacro-prefix-map=${FW}=.) # assert 에 이 PC 의 경로가 들어가지 않게
set(CMAKE_C_STANDARD 11)
add_compile_options(-mcpu=cortex-m33 -mthumb -mfpu=fpv5-sp-d16 -mfloat-abi=hard -Os -g -ffunction-sections -fdata-sections)

add_executable(boot
    main.c flash_map.c pubkey.c
    ${APP}/startup_stm32h563xx.s
    ${APP}/Core/Src/system_stm32h5xx.c
    ${HAL}/Src/stm32h5xx_hal.c
    ${HAL}/Src/stm32h5xx_hal_cortex.c
    ${HAL}/Src/stm32h5xx_hal_flash.c
    ${HAL}/Src/stm32h5xx_hal_flash_ex.c
    ${HAL}/Src/stm32h5xx_hal_icache.c
    ${HAL}/Src/stm32h5xx_hal_rcc.c
    ${BL}/src/bootutil_area.c
    ${BL}/src/bootutil_find_key.c
    ${BL}/src/bootutil_img_hash.c
    ${BL}/src/bootutil_loader.c
    ${BL}/src/bootutil_misc.c
    ${BL}/src/bootutil_public.c
    ${BL}/src/fault_injection_hardening.c
    ${BL}/src/image_ecdsa.c
    ${BL}/src/image_validate.c
    ${BL}/src/loader.c
    ${BL}/src/swap_misc.c
    ${BL}/src/swap_offset.c
    ${BL}/src/tlv.c
    ${EXT}/tinycrypt/lib/source/ecc.c
    ${EXT}/tinycrypt/lib/source/ecc_dsa.c
    ${EXT}/tinycrypt/lib/source/sha256.c
    ${EXT}/tinycrypt/lib/source/utils.c
    ${EXT}/mbedtls-asn1/src/asn1parse.c
    ${EXT}/mbedtls-asn1/src/platform_util.c)
set_source_files_properties(main.c flash_map.c PROPERTIES COMPILE_OPTIONS "-Wall;-Wextra")

target_include_directories(boot PRIVATE include
    ${BL}/include ${BL}/src ${EXT}/tinycrypt/lib/include ${EXT}/mbedtls-asn1/include
    ${APP}/Core/Inc ${HAL}/Inc ${APP}/Drivers/CMSIS/Device/ST/STM32H5xx/Include ${APP}/Drivers/CMSIS/Include)
target_compile_definitions(boot PRIVATE USE_HAL_DRIVER STM32H563xx)
target_link_options(boot PRIVATE -mcpu=cortex-m33 -mthumb -mfpu=fpv5-sp-d16 -mfloat-abi=hard
    -T${CMAKE_SOURCE_DIR}/boot.ld --specs=nano.specs --specs=nosys.specs -Wl,--gc-sections -Wl,-Map=boot.map -Wl,--print-memory-usage)
set_target_properties(boot PROPERTIES SUFFIX .elf LINK_DEPENDS ${CMAKE_SOURCE_DIR}/boot.ld)
