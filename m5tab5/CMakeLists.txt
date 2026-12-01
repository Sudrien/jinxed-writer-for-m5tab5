# jinxed-writer-for-m5tab5: a writerdeck for the M5Stack Tab5.
#
# SPDX-License-Identifier: MIT
#
# Jinxed Writer, with its editor in a feckless box (0057; u-jinxed-0018,
# where it was boxed/, a project of its own beside this one). One build:
#
#     idf.py set-target esp32p4
#     idf.py build flash monitor
#
# The .bin is main/main.c and the writer's main/ less editor.c; elf/ builds
# the editor's ELF from the same main/, and the .bin embeds it. The board,
# the keyboard, the sender, power and the settings page are the .bin's; the
# text and what is parsed from the card are the box's (UMODE.md).

cmake_minimum_required(VERSION 3.16)
# CMake 4.5's policy CMP0225 (ExternalProject passes
# CMAKE_INSTALL_PREFIX=<INSTALL_DIR>), NEW, for ESP-IDF's own
# ExternalProject calls -- the bootloader's -- which otherwise warn at every
# configure (Defeatist's u-defeatist-0027). Set before project.cmake: its
# functions keep the policies of its cmake_minimum_required(), which takes
# the default from here. Older CMake ignores it; nothing is installed.
set(CMAKE_POLICY_DEFAULT_CMP0225 NEW)

# jinxed_box, the table and Jinxed's own calls (components/); jinxed_bindeps,
# whose manifest names what only the .bin links (the network, mail, the
# box's host side), so that the ELF's build, which reads main's manifest
# too, does not resolve and compile them.
list(APPEND EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/components"
                                 "${CMAKE_CURRENT_LIST_DIR}/jinxed_bindeps")
# Only main and what it requires is built (as MINIMAL_BUILD was).
set(COMPONENTS main)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

project(jinxed_writer)

# The settings page's Libraries (0002): this build's lock and components,
# which is the .bin's. The ELF's own (feckless_box_libc, the two ABI
# sections) are not in it.
idf_component_get_property(main_lib main COMPONENT_LIB)
feckless_libversions(${main_lib} NAME "Jinxed Writer" LICENSE MIT)
