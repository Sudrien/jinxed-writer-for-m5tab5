# SPDX-License-Identifier: MIT
#
# The writer's ELF (0059; the editor alone until then, u-jinxed-0018):
# ../main built for a feckless box, with the .bin's own sdkconfig, so that
# both sides of the box are configured alike -- FatFs above all, which the
# storage section checks. Built by ../main/CMakeLists.txt; on its own:
#
#     cmake -S elf -B build/elf -DIDF_TARGET=esp32p4 \
#           -DJINXED_HOST_SDKCONFIG=$PWD/sdkconfig && make -C build/elf elf
#
# As Defeatist's elf/CMakeLists.txt.

cmake_minimum_required(VERSION 3.16)
# CMake 4.5's policy CMP0225 (ExternalProject passes
# CMAKE_INSTALL_PREFIX=<INSTALL_DIR>), NEW, for ESP-IDF's own
# ExternalProject calls -- the bootloader's -- which otherwise warn at every
# configure (Defeatist's u-defeatist-0027). Set before project.cmake: its
# functions keep the policies of its cmake_minimum_required(), which takes
# the default from here. Older CMake ignores it; nothing is installed.
set(CMAKE_POLICY_DEFAULT_CMP0225 NEW)

get_filename_component(_m5 "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(_partitions_line "CONFIG_PARTITION_TABLE_CUSTOM_FILENAME=\"${_m5}/partitions.csv\"")

if(JINXED_HOST_SDKCONFIG AND SDKCONFIG)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${JINXED_HOST_SDKCONFIG}")
    file(READ "${JINXED_HOST_SDKCONFIG}" _cfg)
    string(REGEX REPLACE "CONFIG_PARTITION_TABLE_CUSTOM_FILENAME=\"[^\"\n]*\""
           "${_partitions_line}" _cfg "${_cfg}")
    file(WRITE "${SDKCONFIG}.host" "${_cfg}")
    configure_file("${SDKCONFIG}.host" "${SDKCONFIG}" COPYONLY)
endif()

file(WRITE "${CMAKE_BINARY_DIR}/sdkconfig.elf.defaults" "${_partitions_line}\n")
set(SDKCONFIG_DEFAULTS "${_m5}/sdkconfig.defaults"
                       "${CMAKE_BINARY_DIR}/sdkconfig.elf.defaults")

set(EXTRA_COMPONENT_DIRS "${_m5}/main")
set(COMPONENTS main)

# The .bin's version, so esp_app_desc_t says the same in both.
if(JINXED_PROJECT_VER)
    set(PROJECT_VER "${JINXED_PROJECT_VER}")
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

idf_build_set_property(JINXED_ELF 1)
# One manifest serves both builds, so one lock: the .bin's (Defeatist's
# arrangement). The two builds then resolve to the same commits.
idf_build_set_property(DEPENDENCIES_LOCK "${_m5}/dependencies.lock")

project(jinxed_writer)

# Plain code linked into the ELF: the mail account and form (in a box's
# ELF, feckless_mail's mailsend() is the launcher's, feckless 9021), and
# the on-screen keyboard the form draws. In that order (0061): the link
# reads each archive once, left to right, and only mailform.o calls the
# keyboard's kbd_draw, kbd_edit and kbd_hit, so the keyboard named first
# was passed over before anything wanted it.
set(ELF_COMPONENTS feckless_mail feckless_keyboard
    feckless_launcher)   # 0063: the settings' way back (feckless 9023)
feckless_abi_box_elf(jinxed_writer)

# The settings page's Libraries (0002): the ELF's own build, its lock and
# components.
idf_component_get_property(main_lib main COMPONENT_LIB)
feckless_libversions(${main_lib} NAME "Jinxed Writer" LICENSE MIT)
