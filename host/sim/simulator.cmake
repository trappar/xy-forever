# The device simulator (xyf_dev/sim.py, docs/architecture/simulator.md): the device's own sources (target/, native/)
# as they are, built with XYF_SIM (target/platform/hw.hpp) and a variant's product defines. Included by
# host/CMakeLists.txt (the variants `uv sync` builds) and host/sim/CMakeLists.txt (another variant, on demand).
# Needs ROOT and Python_EXECUTABLE.
set(GENERATE ${CMAKE_CURRENT_LIST_DIR}/generate.py)
set(SIMGEN ${CMAKE_BINARY_DIR}/sim-gen)
execute_process(COMMAND ${Python_EXECUTABLE} ${GENERATE} sim-lists ${ROOT} ${CMAKE_BINARY_DIR}/sim-lists.cmake
                COMMAND_ERROR_IS_FATAL ANY)
include(${CMAKE_BINARY_DIR}/sim-lists.cmake)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${GENERATE} ${ROOT}/xyf_dev/sim_sources.py
             ${ROOT}/xyf_dev/sim.py ${ROOT}/xyf_dev/build/release.py ${ROOT}/xyf_dev/build/xyf_build.py)

# The trace fixture host/sim/devices.cpp includes (gen/trace_expected.inc).
set(SIM_GENERATED ${SIMGEN}/gen/trace_expected.inc)
add_custom_command(OUTPUT ${SIM_GENERATED}
  COMMAND ${Python_EXECUTABLE} ${GENERATE} sim-generated ${ROOT} ${SIMGEN}
  DEPENDS ${GENERATE} ${ROOT}/xyf_dev/sim.py ${ROOT}/xyf_dev/build/probe_report.py
  COMMENT "Generating the simulator's trace fixture" VERBATIM)
add_custom_target(sim_generated DEPENDS ${SIM_GENERATED})

set(SIM_FLAGS -w -O2 -UNDEBUG -fno-strict-aliasing -pthread)
list(TRANSFORM XYF_SIM_NATIVE REPLACE "(.+)" "${ROOT}/native/\\1.cpp" OUTPUT_VARIABLE SIM_NATIVE_CPP)
list(TRANSFORM XYF_SIM_TARGET REPLACE "(.+)" "${ROOT}/target/\\1.cpp" OUTPUT_VARIABLE SIM_TARGET_CPP)
list(TRANSFORM XYF_SIM_HOST REPLACE "(.+)" "${ROOT}/host/sim/\\1.cpp" OUTPUT_VARIABLE SIM_HOST_CPP)
set_property(SOURCE ${SIM_HOST_CPP} APPEND PROPERTY INCLUDE_DIRECTORIES ${ROOT}/host/sim)

# native/: no product defines, so one build serves every variant.
add_library(sim_native OBJECT ${SIM_NATIVE_CPP})
# with the format function: host/sim/stock_fat.ipp makes /fat32's image (as the device's) the first time.
set_source_files_properties(${ROOT}/native/fat_volume.cpp PROPERTIES COMPILE_DEFINITIONS XYF_FAT_MKFS=1)
set_target_properties(sim_native PROPERTIES CXX_STANDARD 17 CXX_EXTENSIONS OFF)
target_compile_options(sim_native PRIVATE ${SIM_FLAGS})

# xyf_simulator(TARGET VARIANT): the simulator built with generate.py sim-defines VARIANT (a sim.VARIANTS name or
# product_defines() options as JSON), every device and simulator source with them. The defines are -D options,
# not an included header: a source they do not change preprocesses alike in every variant, so ccache compiles it once.
function(xyf_simulator target variant)
  set(defines ${CMAKE_BINARY_DIR}/${target}-defines.cmake)
  execute_process(COMMAND ${Python_EXECUTABLE} ${GENERATE} sim-defines ${ROOT} ${variant} ${defines}
                  COMMAND_ERROR_IS_FATAL ANY)
  include(${defines})
  add_executable(${target} ${SIM_TARGET_CPP} ${SIM_HOST_CPP} $<TARGET_OBJECTS:sim_native>)
  add_dependencies(${target} sim_generated)
  set_target_properties(${target} PROPERTIES CXX_STANDARD 17 CXX_EXTENSIONS OFF)
  target_compile_options(${target} PRIVATE ${SIM_FLAGS})
  target_compile_definitions(${target} PRIVATE ${XYF_SIM_DEFINES})
  target_include_directories(${target} PRIVATE ${ROOT}/target ${SIMGEN}/gen)
  target_link_options(${target} PRIVATE -pthread)
endfunction()
