# SPDX-License-Identifier: MIT
#
# 0059: one directory, two builds, as Defeatist's (its u-defeatist-0028).
#
# - ../elf/ sets JINXED_ELF and builds the writer into an ELF for a
#   feckless box: every source here but standalone.c, with feckless's
#   storage_list.c and the chooser compiled in (the chooser's reader calls
#   the app's filter for every entry, which a launcher cannot do; one
#   archive, so ld rescans until files.o has pulled both, u-jinxed-0019).
#   The feckless components named are headers; their calls are imports the
#   box answers. feckless_keyboard and feckless_mail link in
#   (ELF_COMPONENTS, ../elf/CMakeLists.txt): plain code, and in a box's
#   ELF feckless_mail's mailsend() is the launcher's (feckless 9021).
# - The top level builds standalone.c, the whole of a launcher, runs
#   ../elf/ and embeds what it made.

idf_build_get_property(_jx_elf JINXED_ELF)

if(_jx_elf)
    set(_srcs "main.c" "display.c" "editor.c" "doclog.c" "settings.c" "sender.c"
              "spell.c" "md.c" "files.c" "fname.c" "power.c")
    if(NOT CMAKE_BUILD_EARLY_EXPANSION)
        idf_component_get_property(_sh feckless_storage_handler COMPONENT_DIR)
        list(APPEND _srcs "${_sh}/src/storage_list.c")
        idf_component_get_property(_ch feckless_chooser COMPONENT_DIR)
        list(APPEND _srcs "${_ch}/src/feckless_chooser.c")
    endif()
    idf_component_register(
        SRCS ${_srcs}
        INCLUDE_DIRS "."
        REQUIRES feckless_abi feckless_abi_storage feckless_abi_nvs feckless_abi_network
                 feckless_drivers feckless_graphics_handler feckless_storage_handler
                 feckless_nvs_handler feckless_chooser feckless_mail feckless_keyboard
                 feckless_network_handler feckless_libversions fatfs
                 esp_timer esp_hw_support esp_app_format heap
                 lwip                    # for elf_loader's esp_elf_symbol.c (u-jinxed-0006)
                 feckless_box_libc       # linked into the ELF
                 feckless_launcher       # 0063: the settings' way back; linked into the ELF
    )
    return()
endif()

idf_component_register(
    SRCS "standalone.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES feckless_umode feckless_box_calls
                  feckless_drivers feckless_graphics_handler
                  feckless_storage_handler feckless_mail
                  feckless_nvs_handler feckless_libversions
                  feckless_network_handler feckless_chooser feckless_keyboard
                  feckless_abi feckless_box_libc
                  feckless_launcher       # 0063: the way back, when the writer asks
                  usb esp_hw_support esp_timer esp_app_format heap freertos lwip
)

# The ELF, built by ../elf into this build and embedded; and a copy beside
# the .bin, build/jinxed_writer.app.elf, the file another launcher is given
# (its name up to the first '_' is the NVS namespace Avoidant gives it:
# "jinxed", the writer's).
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    include(ExternalProject)
    idf_build_get_property(_idf_path IDF_PATH)
    idf_build_get_property(_target IDF_TARGET)
    idf_build_get_property(_build_dir BUILD_DIR)
    idf_build_get_property(_sdkconfig SDKCONFIG)
    idf_build_get_property(_project_dir PROJECT_DIR)
    idf_build_get_property(_project_ver PROJECT_VER)
    set(_elf_dir "${_build_dir}/elf")
    set(_elf "${_elf_dir}/jinxed_writer.app.elf")
    externalproject_add(jinxed_writer_elf
        SOURCE_DIR "${_project_dir}/elf"
        BINARY_DIR "${_elf_dir}"
        CMAKE_ARGS -DIDF_PATH=${_idf_path}
                   -DIDF_TARGET=${_target}
                   -DSDKCONFIG=${_elf_dir}/sdkconfig
                   -DJINXED_HOST_SDKCONFIG=${_sdkconfig}
                   -DJINXED_PROJECT_VER=${_project_ver}
                   # What CMake 4.5 passes by itself (CMP0225), given here so
                   # it does not warn and every CMake does the same. Nothing
                   # is installed.
                   -DCMAKE_INSTALL_PREFIX=<INSTALL_DIR>
                   # elf_loader's unstripped copy, <name>.app.elf.debug, for
                   # addr2line on a fault's ELF address (Defeatist's
                   # u-defeatist-0039). The ELF loaded is stripped.
                   -DELF_LOADER_KEEP_DEBUG_ELF=ON
        CMAKE_GENERATOR "Unix Makefiles"
        BUILD_COMMAND make elf
        BUILD_ALWAYS 1
        BUILD_BYPRODUCTS "${_elf}" "${_elf}.debug"
        INSTALL_COMMAND ""
    )
    add_dependencies(${COMPONENT_LIB} jinxed_writer_elf)
    add_custom_command(TARGET jinxed_writer_elf POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_elf}" "${_build_dir}/jinxed_writer.app.elf"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_elf}.debug" "${_build_dir}/jinxed_writer.app.elf.debug"
        VERBATIM)
    elf_embed_aligned_binary(${COMPONENT_LIB} "${_elf}" BINARY)
endif()
