# ccache when it is on PATH (mise.toml pins it): a source compiles once across the simulator's variants, worktrees
# of one machine (paths relative to the checkout, the checkout's folder not hashed) and CI's runs (ci.yml keeps
# the cache). Included by host/CMakeLists.txt and host/sim/CMakeLists.txt. Needs ROOT.
find_program(XYF_CCACHE ccache)
if(XYF_CCACHE)
  get_filename_component(CCACHE_ROOT ${ROOT} ABSOLUTE)
  set(CMAKE_C_COMPILER_LAUNCHER ${CMAKE_COMMAND} -E env CCACHE_BASEDIR=${CCACHE_ROOT} CCACHE_NOHASHDIR=true ${XYF_CCACHE})
  set(CMAKE_CXX_COMPILER_LAUNCHER ${CMAKE_C_COMPILER_LAUNCHER})
endif()
