# jinxed-writer-for-m5tab5: a writerdeck for the M5Stack Tab5.
#
# SPDX-License-Identifier: MIT
#
# Jinxed Writer as a boxed app (0059; the editor alone was boxed from
# 0057, u-jinxed-0018). One build:
#
#     idf.py set-target esp32p4
#     idf.py build flash monitor
#
# makes the writer's ELF (elf/, from main/) and the .bin whose
# main/standalone.c is the whole of a launcher: it brings the board up and
# runs that ELF in a box. The ELF runs from any launcher with a box too
# (build/jinxed_writer.app.elf).

cmake_minimum_required(VERSION 3.16)
# CMake 4.5's policy CMP0225 (ExternalProject passes
# CMAKE_INSTALL_PREFIX=<INSTALL_DIR>), NEW, for ESP-IDF's own
# ExternalProject calls -- the bootloader's -- which otherwise warn at every
# configure (Defeatist's u-defeatist-0027). Set before project.cmake: its
# functions keep the policies of its cmake_minimum_required(), which takes
# the default from here. Older CMake ignores it; nothing is installed.
set(CMAKE_POLICY_DEFAULT_CMP0225 NEW)

# Only main and what it requires is built (as MINIMAL_BUILD was).
set(COMPONENTS main)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

project(jinxed_writer)

# The settings page's Libraries (0002) are the ELF's, whose build has the
# settings page (elf/CMakeLists.txt).
