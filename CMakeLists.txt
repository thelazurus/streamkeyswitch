cmake_minimum_required(VERSION 3.28...3.30)

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/common/bootstrap.cmake" NO_POLICY_SCOPE)

project(${_name} VERSION ${_version})

option(ENABLE_FRONTEND_API "Use obs-frontend-api for UI functionality" ON)
option(ENABLE_QT "Use Qt functionality" ON)
option(STREAMKEYSWITCH_TESTS "Build unit tests" OFF)

if(NOT ENABLE_FRONTEND_API OR NOT ENABLE_QT)
  message(FATAL_ERROR "Stream Key Switcher requires ENABLE_FRONTEND_API and ENABLE_QT")
endif()

include(compilerconfig)
include(defaults)
include(helpers)

add_library(${CMAKE_PROJECT_NAME} MODULE)

find_package(libobs REQUIRED)
find_package(obs-frontend-api REQUIRED)
find_package(Qt6 REQUIRED COMPONENTS Core Widgets Network)

target_link_libraries(
  ${CMAKE_PROJECT_NAME}
  PRIVATE OBS::libobs OBS::obs-frontend-api Qt6::Core Qt6::Widgets Qt6::Network
)

target_compile_options(
  ${CMAKE_PROJECT_NAME}
  PRIVATE $<$<C_COMPILER_ID:Clang,AppleClang>:-Wno-quoted-include-in-framework-header -Wno-comma>
)

set_target_properties(
  ${CMAKE_PROJECT_NAME}
  PROPERTIES AUTOMOC ON AUTOUIC ON AUTORCC ON
)

target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE PLUGIN_VERSION="${PLUGIN_VERSION}")

target_sources(
  ${CMAKE_PROJECT_NAME}
  PRIVATE
    src/plugin-main.cpp
    src/plugin-state.cpp
    src/plugin-state.hpp
    src/stream-key-entry.hpp
    src/providers.cpp
    src/providers.hpp
    src/services.cpp
    src/services.hpp
    src/switcher.cpp
    src/switcher.hpp
    src/switcher-dock.cpp
    src/switcher-dock.hpp
    src/settings-dialog.cpp
    src/settings-dialog.hpp
)

set_target_properties_plugin(${CMAKE_PROJECT_NAME} PROPERTIES OUTPUT_NAME ${_name})

if(STREAMKEYSWITCH_TESTS)
  enable_testing()
  find_package(Qt6 REQUIRED COMPONENTS Test)
  add_executable(test-providers tests/test-providers.cpp src/providers.cpp)
  target_include_directories(test-providers PRIVATE src)
  target_compile_definitions(test-providers PRIVATE PLUGIN_VERSION="${PLUGIN_VERSION}")
  target_link_libraries(test-providers PRIVATE OBS::libobs Qt6::Core Qt6::Network Qt6::Test)
  set_target_properties(test-providers PROPERTIES AUTOMOC ON)
  add_test(NAME providers COMMAND test-providers)
endif()
