cmake_minimum_required(VERSION 3.21)
project(ShadowNote VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(MSVC)
  add_compile_options(/utf-8 /W3)
endif()

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Gui Widgets Network WebSockets Svg Pdf PrintSupport)

add_library(sncore STATIC
  src/core/library.cpp
  src/sync/syncserver.cpp)
target_include_directories(sncore PUBLIC src)
target_link_libraries(sncore PUBLIC Qt6::Core Qt6::Network Qt6::WebSockets)

option(SN_APP "Build the application" ON)
if(SN_APP)
  file(GLOB APP_SOURCES CONFIGURE_DEPENDS src/main.cpp src/canvas/*.cpp src/ui/*.cpp)
  qt_add_executable(ShadowNote WIN32 ${APP_SOURCES} resources/app.qrc)
  if(WIN32)
    target_sources(ShadowNote PRIVATE resources/app.rc)
  endif()
  target_link_libraries(ShadowNote PRIVATE sncore Qt6::Gui Qt6::Widgets Qt6::Svg Qt6::Pdf Qt6::PrintSupport)
  install(TARGETS ShadowNote RUNTIME DESTINATION bin BUNDLE DESTINATION .)
endif()

# the server without any window, for the sync tests
add_executable(snserve tests/serve.cpp)
target_link_libraries(snserve PRIVATE sncore)
