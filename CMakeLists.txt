cmake_minimum_required(VERSION 3.16)

project(streamkeyswitch VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(libobs REQUIRED)
find_package(obs-frontend-api REQUIRED)
find_package(Qt6 REQUIRED COMPONENTS Core Widgets Network)

add_library(${PROJECT_NAME} MODULE
  src/plugin-main.cpp
  src/plugin-state.cpp
  src/plugin-state.hpp
  src/stream-key-entry.hpp
  src/providers.cpp
  src/providers.hpp
  src/switcher.cpp
  src/switcher.hpp
  src/switcher-dock.cpp
  src/switcher-dock.hpp
  src/settings-dialog.cpp
  src/settings-dialog.hpp
)

target_compile_definitions(${PROJECT_NAME} PRIVATE
  PLUGIN_VERSION="${PROJECT_VERSION}"
)

target_link_libraries(${PROJECT_NAME} PRIVATE
  OBS::libobs
  OBS::obs-frontend-api
  Qt6::Core
  Qt6::Widgets
  Qt6::Network
)

set_target_properties(${PROJECT_NAME} PROPERTIES PREFIX "")

if(MSVC)
  target_compile_options(${PROJECT_NAME} PRIVATE /W4)
else()
  target_compile_options(${PROJECT_NAME} PRIVATE -Wall -Wextra)
endif()

# Installs using the per-user / ProgramData plugin layout understood by OBS 28+
# on Linux and Windows:
#   <prefix>/streamkeyswitch/bin/64bit/streamkeyswitch.{so,dll}
#   <prefix>/streamkeyswitch/data/locale/en-US.ini
# Linux:   cmake --install build --prefix ~/.config/obs-studio/plugins
# Windows: cmake --install build --prefix "C:/ProgramData/obs-studio/plugins"
install(TARGETS ${PROJECT_NAME}
  LIBRARY DESTINATION ${PROJECT_NAME}/bin/64bit
  RUNTIME DESTINATION ${PROJECT_NAME}/bin/64bit
)
install(DIRECTORY data/ DESTINATION ${PROJECT_NAME}/data)
