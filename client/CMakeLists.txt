cmake_minimum_required(VERSION 3.24)
project(hzh_remote LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets Network WebSockets)

add_executable(hzh-remote
  src/main.cpp
  src/appconfig.h
  src/appconfig.cpp
  src/auth.h
  src/auth.cpp
  src/signalingclient.h
  src/signalingclient.cpp
  src/hostsession.h
  src/hostsession.cpp
  src/controllersession.h
  src/controllersession.cpp
  src/mainwindow.h
  src/mainwindow.cpp
)

target_include_directories(hzh-remote PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(hzh-remote PRIVATE Qt6::Widgets Qt6::Network Qt6::WebSockets)

if(WIN32)
  target_compile_definitions(hzh-remote PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

if(MSVC)
  target_compile_options(hzh-remote PRIVATE /utf-8 /permissive- /W4)
else()
  target_compile_options(hzh-remote PRIVATE -Wall -Wextra)
endif()

enable_testing()
add_executable(core_test
  tests/core_test.cpp
  src/appconfig.cpp
  src/auth.cpp
)
target_include_directories(core_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(core_test PRIVATE Qt6::Core Qt6::Network)
add_test(NAME core_test COMMAND core_test)

add_executable(integration_test
  tests/integration_test.cpp
  src/appconfig.cpp
  src/auth.cpp
  src/signalingclient.cpp
  src/hostsession.cpp
  src/controllersession.cpp
)
target_include_directories(integration_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(integration_test PRIVATE Qt6::Core Qt6::Network Qt6::WebSockets)
add_test(NAME integration_test COMMAND integration_test)
