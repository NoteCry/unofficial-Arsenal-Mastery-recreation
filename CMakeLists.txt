# Arsenal Mastery for OpenRAC (docs/port/MODS.md, section 10):
#
#   python3 tools/fetch_sdk.py                     # the SDK sdk.lock pins, into .sdk/
#   cmake -S . -B build -G Ninja
#   cmake --build build
#   python3 .sdk/openrac-mod-sdk-*/tools/package_mod.py build/package/arsenal_mastery
#
# The rules that need no game are tested without one:
#   cmake --build build --target logic_test && ctest --test-dir build
cmake_minimum_required(VERSION 3.20)
project(arsenal_mastery LANGUAGES C CXX)

if(NOT OpenRACMod_DIR)
  if(DEFINED OPENRAC_SDK)
    set(OpenRACMod_DIR "${OPENRAC_SDK}/cmake")
  elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/sdk.lock")
    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/sdk.lock" lock)
    string(JSON sdk_version GET "${lock}" version)
    set(OpenRACMod_DIR "${CMAKE_CURRENT_SOURCE_DIR}/.sdk/openrac-mod-sdk-${sdk_version}/cmake")
    if(NOT EXISTS "${OpenRACMod_DIR}/OpenRACModConfig.cmake")
      message(FATAL_ERROR "No OpenRAC mod SDK ${sdk_version}: run python3 tools/fetch_sdk.py first "
                          "(or pass -DOPENRAC_SDK=<an unpacked SDK>)")
    endif()
  endif()
endif()
find_package(OpenRACMod 1.29 REQUIRED)

openrac_add_mod(arsenal_mastery MANIFEST openrac-mod.json SOURCES src/mod.cpp)
target_include_directories(arsenal_mastery PRIVATE src)

# The level, form and damage rules against the numbers of the RAC-RS mod's README: no game, no SDK.
enable_testing()
add_executable(logic_test EXCLUDE_FROM_ALL tests/logic_test.cpp)
target_include_directories(logic_test PRIVATE src)
target_compile_features(logic_test PRIVATE cxx_std_17)
add_test(NAME logic COMMAND logic_test)

# The built mod played through a fake game (Linux/macOS: it dlopen()s the library).
if(UNIX)
  add_executable(sim_test EXCLUDE_FROM_ALL tests/sim_test.cpp)
  target_include_directories(sim_test PRIVATE src "${OpenRACMod_DIR}/../include")
  target_compile_features(sim_test PRIVATE cxx_std_17)
  target_link_libraries(sim_test PRIVATE ${CMAKE_DL_LIBS})
  add_test(NAME simulation COMMAND sim_test $<TARGET_FILE:arsenal_mastery>)
endif()
