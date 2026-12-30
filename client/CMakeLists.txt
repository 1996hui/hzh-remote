cmake_minimum_required(VERSION 3.24)
project(hzh_remote LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets Network WebSockets)

# FFmpeg discovery: pkg-config on Linux, manual FFMPEG_ROOT on Windows.
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
  pkg_check_modules(FFMPEG QUIET IMPORTED_TARGET libavcodec libavutil libswscale)
endif()
if(FFMPEG_FOUND)
  set(FFMPEG_LINK_TARGET PkgConfig::FFMPEG)
else()
  set(FFMPEG_ROOT "" CACHE PATH "FFmpeg SDK root (contains include/ and lib/)")
  if(NOT FFMPEG_ROOT AND DEFINED ENV{FFMPEG_ROOT})
    set(FFMPEG_ROOT "$ENV{FFMPEG_ROOT}")
  endif()
  find_path(FFMPEG_INCLUDE_DIR libavcodec/avcodec.h HINTS "${FFMPEG_ROOT}/include")
  find_library(AVCODEC_LIB NAMES avcodec libavcodec HINTS "${FFMPEG_ROOT}/lib")
  find_library(AVUTIL_LIB NAMES avutil libavutil HINTS "${FFMPEG_ROOT}/lib")
  find_library(SWSCALE_LIB NAMES swscale libswscale HINTS "${FFMPEG_ROOT}/lib")
  find_library(SWRESAMPLE_LIB NAMES swresample libswresample HINTS "${FFMPEG_ROOT}/lib")
  if(NOT FFMPEG_INCLUDE_DIR OR NOT AVCODEC_LIB OR NOT AVUTIL_LIB OR NOT SWSCALE_LIB OR NOT SWRESAMPLE_LIB)
    message(FATAL_ERROR "FFmpeg not found. Install pkg-config + FFmpeg dev on Linux, or pass -DFFMPEG_ROOT=<FFmpeg shared SDK> on Windows.")
  endif()
  add_library(ffmpeg_sdk INTERFACE)
  target_include_directories(ffmpeg_sdk INTERFACE "${FFMPEG_INCLUDE_DIR}")
  target_link_libraries(ffmpeg_sdk INTERFACE "${AVCODEC_LIB}" "${AVUTIL_LIB}" "${SWSCALE_LIB}" "${SWRESAMPLE_LIB}")
  set(FFMPEG_LINK_TARGET ffmpeg_sdk)
endif()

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
  src/logging.h
  src/logging.cpp
  src/capture.h
  src/capture.cpp
  src/videodecoder.h
  src/videodecoder.cpp
  src/inputinjector.h
  src/inputinjector.cpp
  src/remoteview.h
  src/remoteview.cpp
  src/remotewindow.h
  src/remotewindow.cpp
  src/keyboardhook.h
  src/keyboardhook.cpp
  src/audio.h
  src/audio.cpp
)

if(WIN32)
  enable_language(RC)
  target_sources(hzh-remote PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/win/app.rc")
endif()

target_include_directories(hzh-remote PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(hzh-remote PRIVATE Qt6::Widgets Qt6::Network Qt6::WebSockets ${FFMPEG_LINK_TARGET})

if(WIN32)
  target_compile_definitions(hzh-remote PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
  target_link_libraries(hzh-remote PRIVATE gdi32 user32 winmm ole32 uuid)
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
  src/logging.cpp
  src/signalingclient.cpp
  src/hostsession.cpp
  src/controllersession.cpp
)
target_include_directories(integration_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(integration_test PRIVATE Qt6::Core Qt6::Network Qt6::WebSockets)
add_test(NAME integration_test COMMAND integration_test)

add_executable(media_test
  tests/media_test.cpp
  src/logging.cpp
  src/capture.cpp
  src/videodecoder.cpp
)
target_include_directories(media_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(media_test PRIVATE Qt6::Core Qt6::Gui ${FFMPEG_LINK_TARGET})
if(WIN32)
  target_link_libraries(media_test PRIVATE gdi32 user32)
endif()
add_test(NAME media_test COMMAND media_test)

add_executable(audio_test
  tests/audio_test.cpp
  src/logging.cpp
  src/audio.cpp
)
target_include_directories(audio_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(audio_test PRIVATE Qt6::Core ${FFMPEG_LINK_TARGET})
if(WIN32)
  target_link_libraries(audio_test PRIVATE winmm ole32 uuid)
endif()
add_test(NAME audio_test COMMAND audio_test)
