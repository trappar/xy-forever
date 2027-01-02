# The native code built for the host, for the tests: one nanobind extension (xyf_hosttest._native, a
# submodule per bind/NAME.cpp) and one doctest binary (xyf_hosttest/doctest: the C++ unit tests). `uv sync` builds
# both once; a C++ edit rebuilds only what it touched (pyproject.toml: cache-keys, build-dir; the build runs in
# the project environment, not an isolated one, so the build folder survives between builds).
#
# Everything here is C++17, as the firmware is; firmware-shared code also builds with -Wall -Wextra -Werror.
cmake_minimum_required(VERSION 3.20...3.31)
project(xyf_hosttest LANGUAGES C CXX)

set(ROOT ${CMAKE_CURRENT_SOURCE_DIR}/..)
set(WARN -Wall -Wextra -Werror)
include(${CMAKE_CURRENT_SOURCE_DIR}/ccache.cmake)
find_package(Python 3.14 COMPONENTS Interpreter Development.Module REQUIRED)
find_package(nanobind CONFIG REQUIRED)

# Each firmware source compiles once (gnu++17) into one object library the extension links.
set(FIRMWARE_SOURCES)
set(MODULES)
# xyf_module(NAME SOURCES...): bind/NAME.cpp binds NAME (void bind_NAME(nanobind::module_&)), with the
# repository sources it tests (relative to the repository root).
function(xyf_module name)
  set(MODULES ${MODULES} ${name} PARENT_SCOPE)
  set(sources ${FIRMWARE_SOURCES})
  foreach(source ${ARGN})
    list(APPEND sources ${ROOT}/${source})
  endforeach()
  list(REMOVE_DUPLICATES sources)
  set(FIRMWARE_SOURCES ${sources} PARENT_SCOPE)
endfunction()

xyf_module(aes native/aes.cpp)
xyf_module(hash native/hash.cpp)
xyf_module(official_content native/hash.cpp)
xyf_module(ldr native/ldr.cpp native/work.cpp)
xyf_module(policy native/package_policy.cpp native/text.cpp)
xyf_module(p224 native/p224.cpp native/tfw_signature.cpp native/hash.cpp)
xyf_module(json native/json.cpp)
xyf_module(peer_boot native/peer_boot.cpp native/hash.cpp target/platform/crc32.cpp)
xyf_module(zip native/zip.cpp native/inflate.cpp)
xyf_module(mtp_responder native/mtp_responder.cpp target/platform/copy.cpp)
xyf_module(package_record native/json.cpp target/records/manifest.cpp target/records/package_record.cpp)
xyf_module(tfw_work native/tfw_os.cpp native/tfw.cpp native/tfw_signature.cpp native/p224.cpp native/aes.cpp
           native/hash.cpp native/inflate.cpp native/ldr.cpp native/zip.cpp native/package_policy.cpp)
xyf_module(manifest target/records/manifest.cpp target/records/filelist.cpp target/records/recognise.cpp target/records/store.cpp)
xyf_module(tfw native/tfw.cpp native/aes.cpp native/hash.cpp)
xyf_module(crc32 target/platform/crc32.cpp native/inflate.cpp)
xyf_module(sound_pack_archive target/link/file_engine.cpp target/records/manifest.cpp native/zip.cpp native/inflate.cpp
           native/pack_manifest.cpp native/hash.cpp native/json.cpp)
xyf_module(storage_server target/spans/span_check.cpp target/link/storage_server.cpp target/link/file_engine.cpp)
xyf_module(file_write target/link/storage_server.cpp target/link/file_engine.cpp)
xyf_module(store target/records/store.cpp)
xyf_module(state target/records/store.cpp target/platform/crc32.cpp target/records/state.cpp native/json.cpp)
xyf_module(file_client target/link/file_client.cpp)
xyf_module(peer_services target/link/peer_services.cpp native/peer_boot.cpp native/hash.cpp native/inflate.cpp
           target/platform/crc32.cpp)
xyf_module(file_engine target/link/file_engine.cpp)
xyf_module(stage2 target/boot/stage2.cpp target/platform/crc32.cpp native/hash.cpp)
xyf_module(usb_menu target/usb/usb_proto.cpp target/platform/crc32.cpp target/menu/usb_menu.cpp target/link/storage_server.cpp)
xyf_module(ui target/platform/decimal.cpp target/ui/gfx.cpp target/ui/pages.cpp target/ui/frame.cpp native/inflate.cpp target/records/store.cpp native/json.cpp
           target/boot/library.cpp target/records/state.cpp target/platform/crc32.cpp target/boot/catalog.cpp target/boot/changes.cpp target/ui/menu.cpp
           target/ui/menu_view.cpp target/ui/tutorial.cpp target/ui/tutorial_view.cpp target/ui/mods.cpp target/ui/mods_view.cpp target/content/content.cpp target/content/open_xy_mods.cpp native/ble_image.cpp native/hash.cpp)

add_library(firmware OBJECT ${FIRMWARE_SOURCES})
set_target_properties(firmware PROPERTIES CXX_STANDARD 17 CXX_EXTENSIONS ON POSITION_INDEPENDENT_CODE ON)
target_compile_options(firmware PRIVATE ${WARN})
target_compile_definitions(firmware PUBLIC XYF_BLE_PAGE=1) # the menu with its Bluetooth pages
target_include_directories(firmware PRIVATE ${ROOT}/native ${ROOT}/target)

set(BIND_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/bind/module.cpp)
set(REGISTRY "")
foreach(name ${MODULES})
  list(APPEND BIND_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/bind/${name}.cpp)
  string(APPEND REGISTRY "XYF_MODULE(${name})\n")
endforeach()
file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/modules.inc CONTENT "${REGISTRY}")

nanobind_add_module(_native NB_STATIC ${BIND_SOURCES} $<TARGET_OBJECTS:firmware>)
set_target_properties(_native PROPERTIES CXX_STANDARD 17)
# Python.h first in every binding, as Python requires (on Linux, a standard header before it defines _POSIX_C_SOURCE).
target_compile_options(_native PRIVATE ${WARN} "SHELL:-include Python.h")
target_compile_definitions(_native PRIVATE XYF_BLE_PAGE=1)
target_include_directories(_native PRIVATE ${ROOT} ${ROOT}/target ${CMAKE_CURRENT_BINARY_DIR})
install(TARGETS _native LIBRARY DESTINATION xyf_hosttest)

# The doctest binary: every C++ unit test (tests/native/NAME_test.cpp), with address and undefined-behaviour
# sanitizers; tests/test_doctest.py runs every case. xyf_doctest_sources(SOURCES...): the repository
# sources the cases link, compiled once each (gnu++17, sanitized).
set(SANITIZE -fsanitize=address,undefined -fno-omit-frame-pointer)
set(DOCTEST_FIRMWARE)
function(xyf_doctest_sources)
  set(sources ${DOCTEST_FIRMWARE})
  foreach(source ${ARGN})
    list(APPEND sources ${ROOT}/${source})
  endforeach()
  list(REMOVE_DUPLICATES sources)
  set(DOCTEST_FIRMWARE ${sources} PARENT_SCOPE)
endfunction()

xyf_doctest_sources(native/text.cpp native/hash.cpp native/aes.cpp)
xyf_doctest_sources(native/json.cpp)
xyf_doctest_sources(native/zip.cpp native/inflate.cpp native/work.cpp)
xyf_doctest_sources(target/content/content.cpp target/content/blob.cpp target/content/pack_plan.cpp target/content/open_xy_mods.cpp)
xyf_doctest_sources(target/records/store.cpp target/records/replace.cpp native/json.cpp target/records/manifest.cpp
                    target/records/package_record.cpp)
xyf_doctest_sources(target/platform/boot_services.cpp target/platform/cold_heap.cpp target/boot/cold_storage.cpp target/platform/retained_lookup.cpp
                    target/records/filelist.cpp target/spans/span_check.cpp target/platform/crc32.cpp target/boot/library.cpp target/records/state.cpp
                    target/boot/catalog.cpp target/boot/changes.cpp target/ui/menu.cpp target/records/state_write.cpp
                    target/usb/usb_proto.cpp)
xyf_doctest_sources(target/platform/copy.cpp target/platform/decimal.cpp target/ui/frame.cpp target/ui/gfx.cpp target/ui/pages.cpp target/ui/tutorial.cpp
                    target/ui/menu_view.cpp native/ble_image.cpp native/hash.cpp)
# FatFs with its format function, which only these tests use (to make a volume); the device build has none.
xyf_doctest_sources(native/fat_volume.cpp)
xyf_doctest_sources(host/sim/packet_engine.cpp)
set_source_files_properties(${ROOT}/native/fat_volume.cpp PROPERTIES COMPILE_DEFINITIONS XYF_FAT_MKFS=1)

add_library(firmware_sanitized OBJECT ${DOCTEST_FIRMWARE})
set_target_properties(firmware_sanitized PROPERTIES CXX_STANDARD 17 CXX_EXTENSIONS ON)
target_compile_options(firmware_sanitized PRIVATE ${WARN} ${SANITIZE})
target_compile_definitions(firmware_sanitized PRIVATE XYF_BLE_PAGE=1 XYF_PACKET_ENGINE_MODEL=1)
target_include_directories(firmware_sanitized PRIVATE ${ROOT}/native ${ROOT}/target)

file(GLOB DOCTEST_CASES CONFIGURE_DEPENDS ${ROOT}/tests/native/*_test.cpp)
set_source_files_properties(${ROOT}/tests/native/json_test.cpp PROPERTIES
                            COMPILE_DEFINITIONS XYF_NATIVE_JSON="${ROOT}/tests/native-json.json")
add_executable(doctest ${CMAKE_CURRENT_SOURCE_DIR}/bind/doctest_main.cpp ${DOCTEST_CASES}
               $<TARGET_OBJECTS:firmware_sanitized>)
set_target_properties(doctest PROPERTIES CXX_STANDARD 17)
target_compile_options(doctest PRIVATE ${WARN} ${SANITIZE})
target_compile_definitions(doctest PRIVATE XYF_BLE_PAGE=1)
target_link_options(doctest PRIVATE ${SANITIZE})
target_include_directories(doctest PRIVATE ${ROOT}/native ${ROOT}/target ${ROOT}/tests/native
                           ${ROOT}/third_party/doctest)
install(TARGETS doctest RUNTIME DESTINATION xyf_hosttest)

# Six case files run production code cut from the sources at build time (tests/native/extract.py).
set(EXTRACTED ${CMAKE_CURRENT_BINARY_DIR}/extracted)
set(EXTRACT_OUT ${EXTRACTED}/role_a_dispatch.inc ${EXTRACTED}/lifecycle.inc ${EXTRACTED}/fake_fs.inc
                ${EXTRACTED}/default.inc ${EXTRACTED}/install_verify.inc ${EXTRACTED}/content_row.inc
                ${EXTRACTED}/content_carry.inc ${EXTRACTED}/persist.inc ${EXTRACTED}/busy_rule.inc)
file(GLOB EXTRACT_PARTS CONFIGURE_DEPENDS ${ROOT}/target/menu/usb_menu*.?pp ${ROOT}/target/boot/file_boot*.ipp)
add_custom_command(OUTPUT ${EXTRACT_OUT}
  COMMAND ${Python_EXECUTABLE} ${ROOT}/tests/native/extract.py ${ROOT} ${EXTRACTED}
  DEPENDS ${ROOT}/tests/native/extract.py ${ROOT}/tests/source_text.py ${ROOT}/target/link/peer_services.cpp
          ${ROOT}/target/boot/cold_storage.cpp ${ROOT}/target/link/storage_server.cpp ${ROOT}/target/link/storage_server_engine.ipp
          ${ROOT}/target/boot/file_boot.cpp ${ROOT}/target/ui/key_ui.cpp ${ROOT}/target/ui/key_ui_menu.ipp
          ${ROOT}/target/boot/mods_io.cpp ${ROOT}/target/boot/mods_save.ipp ${ROOT}/target/boot/mods_config.ipp
          ${ROOT}/tests/native/library_test.cpp ${EXTRACT_PARTS}
  VERBATIM)
target_sources(doctest PRIVATE ${EXTRACT_OUT})
target_include_directories(doctest PRIVATE ${EXTRACTED})

# Programs and loadable libraries the tests and the host tools run, each its own build with its own defines and
# flags where the extension's one build cannot serve: fresh static state per test (a library copied and loaded
# again), a define's variants, the sanitizers, a host tool, the simulator. xyf_hosttest.program(NAME) finds one
# (programs.json: its file).
# xyf_program(NAME [LIBRARY] [FORK_EACH] SOURCES... [OPTIONS...] [INCLUDES...]): SOURCES relative to the
# repository root, or absolute (generated); OPTIONS the compile flags (-O0 unless one is given; -fsanitize also
# links); a LIBRARY is a loadable bundle for ctypes; FORK_EACH: host/test/fork_each.cpp runs main (tests/fork_each.py);
function(xyf_program name)
  cmake_parse_arguments(P "LIBRARY;FORK_EACH" "" "SOURCES;OPTIONS;INCLUDES" ${ARGN})
  if(P_FORK_EACH)
    list(APPEND P_SOURCES host/test/fork_each.cpp)
    list(APPEND P_OPTIONS -Dmain=fork_each_main)
  endif()
  set(sources)
  foreach(source ${P_SOURCES})
    if(IS_ABSOLUTE ${source})
      list(APPEND sources ${source})
    else()
      list(APPEND sources ${ROOT}/${source})
    endif()
  endforeach()
  if(P_LIBRARY)
    add_library(${name} MODULE ${sources})
    install(TARGETS ${name} LIBRARY DESTINATION xyf_hosttest/bin)
  else()
    add_executable(${name} ${sources})
    install(TARGETS ${name} RUNTIME DESTINATION xyf_hosttest/bin)
  endif()
  set_target_properties(${name} PROPERTIES CXX_STANDARD 17 CXX_EXTENSIONS OFF PREFIX "")
  target_compile_options(${name} PRIVATE -O0 -UNDEBUG ${P_OPTIONS})
  list(FILTER P_OPTIONS INCLUDE REGEX "^-f(no-)?sanitize")
  target_link_options(${name} PRIVATE ${P_OPTIONS})
  target_include_directories(${name} PRIVATE ${P_INCLUDES})
  set_property(GLOBAL APPEND PROPERTY XYF_PROGRAMS "\"${name}\": \"$<TARGET_FILE_NAME:${name}>\"")
endfunction()

# The simulator: its source lists (sim_sources), its generated trace fixture, xyf_simulator().
include(${CMAKE_CURRENT_SOURCE_DIR}/sim/simulator.cmake)
set(STRICT -Wall -Wextra -Werror)
set(ASAN -fsanitize=address,undefined -fno-omit-frame-pointer)
set(ASAN_STRICT -O1 -g ${ASAN} -fno-sanitize-recover=all)
set(FREESTANDING -ffreestanding -fno-builtin)

# Offline Bluetooth updater and power-cut driver. No serial port or device libraries.
xyf_program(ble_cuts OPTIONS -O2 ${STRICT} -DXYF_PACKET_ENGINE_MODEL=1 INCLUDES ${ROOT}/host/sim ${ROOT}/native ${ROOT}/target
  SOURCES host/sim/packet_engine.cpp host/test/ble_cuts.cpp host/sim/ble_model.cpp native/ble_wire.cpp native/ble_image.cpp native/ble_update.cpp native/hash.cpp)
xyf_program(ble_gate OPTIONS -O2 ${STRICT} -DXYF_PACKET_ENGINE_MODEL=1 INCLUDES ${ROOT}/host/sim ${ROOT}/native ${ROOT}/target
  SOURCES host/sim/packet_engine.cpp host/test/ble_gate.cpp host/sim/ble_model.cpp native/ble_wire.cpp native/hash.cpp)

# tfw_import_source on the device's path (__bfin__).
xyf_program(tfw_import_source OPTIONS -O2 ${STRICT} -Wno-unknown-attributes -D__bfin__=1
  -DXYF_HOST_CYCLES=1
  INCLUDES ${ROOT}/target
  SOURCES host/test/tfw_import_source_bridge.cpp target/content/tfw_device_check.cpp target/content/tfw_import_source.cpp
          target/link/file_engine.cpp target/platform/boot_services.cpp native/tfw_check.cpp native/tfw.cpp native/work.cpp native/tfw_signature.cpp
          native/p224.cpp native/aes.cpp native/hash.cpp native/text.cpp target/platform/copy.cpp target/platform/crc32.cpp target/usb/usb_proto.cpp)
xyf_program(clock LIBRARY OPTIONS ${STRICT} INCLUDES ${ROOT}/target SOURCES host/test/clock_bridge.cpp)
# The composite USB driver against the stack model.
xyf_program(mtp_usb OPTIONS -O1 ${STRICT} ${ASAN} INCLUDES ${ROOT}/target SOURCES target/usb/mtp_usb.cpp target/usb/mtp_usb_test.cpp native/mtp_responder.cpp native/text.cpp target/platform/copy.cpp)
xyf_program(proto LIBRARY OPTIONS -O1 ${STRICT} INCLUDES ${ROOT}/target
  SOURCES target/usb/usb_proto.cpp target/platform/copy.cpp target/platform/crc32.cpp host/test/proto_bridge.cpp)
xyf_program(crash_screen OPTIONS ${STRICT} -fsanitize=address,undefined INCLUDES ${ROOT}/target
  SOURCES host/test/crash_screen_main.cpp)
# The device's memcpy family (native/memory.cpp) against libc, symbols renamed in the program.
xyf_program(memory_check OPTIONS ${STRICT} INCLUDES ${ROOT}/native SOURCES host/test/memory_main.cpp)
xyf_program(zip_bridge_sanitized FORK_EACH OPTIONS -O1 ${STRICT} ${ASAN} INCLUDES ${ROOT}/target
  SOURCES host/test/zip_bridge.cpp native/zip.cpp native/inflate.cpp native/work.cpp target/platform/crc32.cpp)
# zip and inflate as the freestanding firmware builds them: their objects call no runtime (test_native_zip.py).
add_library(zip_freestanding STATIC ${ROOT}/native/zip.cpp ${ROOT}/native/inflate.cpp ${ROOT}/native/work.cpp ${ROOT}/target/platform/crc32.cpp)
set_target_properties(zip_freestanding PROPERTIES CXX_STANDARD 17 CXX_EXTENSIONS OFF PREFIX "")
target_include_directories(zip_freestanding PRIVATE ${ROOT}/target)
target_compile_options(zip_freestanding PRIVATE -O2 ${FREESTANDING} -fno-exceptions -fno-rtti -fno-stack-protector)
install(TARGETS zip_freestanding ARCHIVE DESTINATION xyf_hosttest/bin)
set_property(GLOBAL APPEND PROPERTY XYF_PROGRAMS "\"zip_freestanding\": \"$<TARGET_FILE_NAME:zip_freestanding>\"")

# tfw_extract, with cold.cpp's ranges (target/boot/cold_policy.inc).
set(EXTRACT_SOURCES host/tools/tfw_extract.cpp native/work.cpp native/tfw_os.cpp native/tfw.cpp native/tfw_check.cpp native/tfw_signature.cpp
                    native/p224.cpp native/aes.cpp native/hash.cpp native/text.cpp native/inflate.cpp target/platform/crc32.cpp native/ldr.cpp
                    native/package_policy.cpp)
foreach(variant "" _sanitized)
  set(flags -O2 -DXYF_PACKET_ENGINE_MODEL=1)
  set(engine host/sim/packet_engine.cpp)
  set(each)
  if(variant)
    set(flags ${ASAN_STRICT})
    set(engine)  # hash.cpp's own rounds, under the sanitizers
    set(each FORK_EACH)  # many runs for one sanitizer start (tests/fork_each.py)
  endif()
  xyf_program(tfw_extract${variant} ${each} OPTIONS ${flags} ${STRICT} INCLUDES ${ROOT}/target
    SOURCES ${EXTRACT_SOURCES} ${engine})
endforeach()

# The simulator variants the tests start (xyf_dev/sim.py VARIANTS); another one builds on demand (host/sim/).
foreach(variant ${XYF_SIM_VARIANTS})
  xyf_simulator(sim-${variant} ${variant})
  install(TARGETS sim-${variant} RUNTIME DESTINATION xyf_hosttest/bin)
  set_property(GLOBAL APPEND PROPERTY XYF_PROGRAMS "\"sim-${variant}\": \"sim-${variant}\"")
endforeach()

get_property(programs GLOBAL PROPERTY XYF_PROGRAMS)
list(JOIN programs ",\n  " programs)
file(GENERATE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/programs.json CONTENT "{\n  ${programs}\n}\n")
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/programs.json DESTINATION xyf_hosttest)
