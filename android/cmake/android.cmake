# Android (Quest 3) build of OpenMoHAA: android/build_native.sh configures the top CMakeLists.txt
# with the NDK toolchain and -DCMAKE_PROJECT_openmohaa_INCLUDE=<this file>, which CMake runs
# right after the project() call. SDL2, OpenAL Soft and gl4es are added from OMH_DEPS
# (android/fetch_deps.sh), OpenMoHAA's options are set for Android, and once the client
# target exists our glue joins it.
# Based on cricastrocoli/openmohaa-android native/android.cmake (GPL-2.0).
if(NOT OMH_DEPS)
  message(FATAL_ERROR "Set OMH_DEPS to the folder android/fetch_deps.sh filled")
endif()
set(OMH_ANDROID_DIR ${CMAKE_CURRENT_LIST_DIR}/..)

# --- SDL2 (zlib licence) -------------------------------------------------------------
set(SDL_SHARED ON CACHE BOOL "" FORCE)
set(SDL_STATIC OFF CACHE BOOL "" FORCE)
set(SDL_TEST OFF CACHE BOOL "" FORCE)
set(SDL2_DISABLE_SDL2MAIN OFF CACHE BOOL "" FORCE)
add_subdirectory(${OMH_DEPS}/SDL2-2.32.8 ${CMAKE_BINARY_DIR}/sdl2 EXCLUDE_FROM_ALL)

# --- OpenAL Soft (LGPL, loaded at run time as libopenal.so) --------------------------
set(ALSOFT_UTILS OFF CACHE BOOL "" FORCE)
set(ALSOFT_EXAMPLES OFF CACHE BOOL "" FORCE)
set(ALSOFT_INSTALL OFF CACHE BOOL "" FORCE)
set(ALSOFT_INSTALL_CONFIG OFF CACHE BOOL "" FORCE)
set(ALSOFT_INSTALL_HRTF_DATA OFF CACHE BOOL "" FORCE)
set(ALSOFT_INSTALL_AMBDEC_PRESETS OFF CACHE BOOL "" FORCE)
set(ALSOFT_INSTALL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(ALSOFT_INSTALL_UTILS OFF CACHE BOOL "" FORCE)
set(ALSOFT_BACKEND_OBOE OFF CACHE BOOL "" FORCE)  # OpenSL ES is in the NDK
set(LIBTYPE SHARED CACHE STRING "" FORCE)
add_subdirectory(${OMH_DEPS}/openal-soft-1.24.3 ${CMAKE_BINARY_DIR}/openal EXCLUDE_FROM_ALL)

# --- gl4es (MIT): desktop OpenGL 1.x on OpenGL ES, as libGL4ES.so --------------------
include(${CMAKE_CURRENT_LIST_DIR}/gl4es.cmake)

# --- OpenMoHAA (GPL-2.0) -------------------------------------------------------------
set(BUILD_SERVER OFF CACHE BOOL "" FORCE)
set(BUILD_CLIENT ON CACHE BOOL "" FORCE)
set(BUILD_RENDERER_GL1 ON CACHE BOOL "" FORCE)
set(BUILD_RENDERER_GL2 OFF CACHE BOOL "" FORCE)
set(BUILD_GAME_LIBRARIES ON CACHE BOOL "" FORCE)
set(BUILD_GAME_QVMS OFF CACHE BOOL "" FORCE)
set(USE_RENDERER_DLOPEN OFF CACHE BOOL "" FORCE)
set(USE_OPENAL_DLOPEN ON CACHE BOOL "" FORCE)
set(USE_HTTP OFF CACHE BOOL "" FORCE)
set(USE_CODEC_OPUS OFF CACHE BOOL "" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)

function(omh_android_finish)
  target_sources(openmohaa PRIVATE
    ${OMH_ANDROID_DIR}/glue/android_glue.c
    ${OMH_ANDROID_DIR}/glue/android_input.c)
  target_link_libraries(openmohaa PRIVATE SDL2::SDL2main GL4ES log android)
  add_dependencies(openmohaa OpenAL)
endfunction()
cmake_language(DEFER DIRECTORY ${CMAKE_SOURCE_DIR} CALL omh_android_finish)
