cmake_minimum_required(VERSION 3.20)
project(ki1_recomp VERSION 0.1.0 LANGUAGES C CXX)

# Recomp de Killer Instinct (arcade, 1994). Ver KI1_RECOMP.md.
#
#   cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
#   cmake --build build
#
# Objetivos:
#   ki_tool    verificación/inspección de los volcados del usuario
#   ki_recomp  recompilador MIPS -> C++ (lee capture/, escribe generated/)
#   ki1        el juego (intérprete + código recompilado si generated/ tiene algo)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# SDL3: el toolchain RetComM trae SDL3 estático en deps/ (env.sh/env.bat exportan SDL3_DIR).
if(NOT SDL3_DIR AND DEFINED ENV{SDL3_DIR})
  set(SDL3_DIR "$ENV{SDL3_DIR}")
endif()
if(NOT SDL3_DIR AND EXISTS "$ENV{USERPROFILE}/.local/share/retcomm/toolchains/cmake-clang-v1/latest/deps/lib/cmake/SDL3")
  set(SDL3_DIR "$ENV{USERPROFILE}/.local/share/retcomm/toolchains/cmake-clang-v1/latest/deps/lib/cmake/SDL3")
endif()

set(KI_WARN -Wall -Wno-unused-label -Wno-unused-variable -Wno-unused-but-set-variable)

# ---------------------------------------------------------------- contenido (volcados: reconocer, leer, instalar)
# Sin SDL: lo comparten ki_tool, ki1 y ki_tests.
include(FetchContent)
# miniz (MIT): zips (sus alias tipo zlib son macros, no chocan con el zlib de libchdr).
FetchContent_Declare(miniz GIT_REPOSITORY https://github.com/richgel999/miniz.git GIT_TAG 3.0.2 GIT_SHALLOW TRUE)
# libchdr (BSD-3): discos .chd de MAME. Commit fijo.
FetchContent_Declare(libchdr GIT_REPOSITORY https://github.com/rtissera/libchdr.git GIT_TAG 72db197125ab29f1ef3bec4066884ec0e10851c8)
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(BUILD_FUZZER OFF CACHE BOOL "" FORCE)
set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(INSTALL_STATIC_LIBS OFF CACHE BOOL "" FORCE)
set(WITH_SYSTEM_ZLIB OFF CACHE BOOL "" FORCE)
set(CHDR_WANT_TESTS OFF CACHE BOOL "" FORCE)
# nlohmann/json (MIT): library.json.
FetchContent_Declare(json URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
  URL_HASH SHA256=d6c65aca6b1ed68e7a182f4757257b107ae403032760ed6ef121c9d55e81757d)
FetchContent_MakeAvailable(miniz libchdr json)
# Dear ImGui (MIT): no trae CMakeLists, se compila aquí abajo (ki_imgui).
FetchContent_Declare(imgui GIT_REPOSITORY https://github.com/ocornut/imgui.git GIT_TAG v1.92.9b GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(imgui)

# Archivos incluidos en el ejecutable: plantilla game.ini y fuente de la interfaz.
function(ki_embed src sym out)
  file(READ "${src}" hex HEX)
  string(LENGTH "${hex}" n)
  math(EXPR n "${n} / 2")
  string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," arr "${hex}")
  file(WRITE "${out}" "#include <cstddef>\nextern const unsigned char ${sym}[] = {${arr}0};\nextern const size_t ${sym}Size = ${n};\n")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${src}")
endfunction()
set(KI_EMBED_DIR "${CMAKE_BINARY_DIR}/generated_ui")
ki_embed("${CMAKE_SOURCE_DIR}/config/game.example.ini" kGameExampleIni "${KI_EMBED_DIR}/game_example_ini.cpp")
ki_embed("${imgui_SOURCE_DIR}/misc/fonts/Roboto-Medium.ttf" kUiFont "${KI_EMBED_DIR}/ui_font.cpp")
add_library(ki_embed STATIC "${KI_EMBED_DIR}/game_example_ini.cpp" "${KI_EMBED_DIR}/ui_font.cpp")

file(GLOB KI_CONTENT_SOURCES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/runtime/content/*.cpp")
add_library(ki_content STATIC ${KI_CONTENT_SOURCES})
target_include_directories(ki_content PUBLIC runtime)
target_compile_options(ki_content PRIVATE ${KI_WARN})
target_link_libraries(ki_content PRIVATE miniz chdr-static nlohmann_json::nlohmann_json)
if(WIN32)
  target_link_libraries(ki_content PUBLIC shell32)
endif()

# ---------------------------------------------------------------- herramientas (sin SDL)
add_executable(ki_tool tools/ki_tool.cpp runtime/disk.cpp)
target_link_libraries(ki_tool PRIVATE ki_content)
target_include_directories(ki_tool PRIVATE runtime)
target_compile_options(ki_tool PRIVATE ${KI_WARN})

# ---------------------------------------------------------------- pruebas
enable_testing()
file(GLOB KI_TEST_SOURCES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/tests/*.cpp")
add_executable(ki_tests ${KI_TEST_SOURCES} runtime/disk.cpp runtime/settings.cpp runtime/ui/strings.cpp runtime/ui/launcher_core.cpp)
target_link_libraries(ki_tests PRIVATE ki_content ki_embed SDL3::SDL3)
target_compile_definitions(ki_tests PRIVATE KI_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_include_directories(ki_tests PRIVATE runtime tests)
target_compile_options(ki_tests PRIVATE ${KI_WARN})
add_test(NAME ki_tests COMMAND ki_tests)

add_executable(ki_recomp recompiler/ki_recomp.cpp)
target_compile_options(ki_recomp PRIVATE ${KI_WARN})

# ---------------------------------------------------------------- juego
find_package(SDL3 REQUIRED CONFIG)

add_library(ki_imgui STATIC
  ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp ${imgui_SOURCE_DIR}/imgui_tables.cpp
  ${imgui_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlrenderer3.cpp)
target_include_directories(ki_imgui PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_link_libraries(ki_imgui PUBLIC SDL3::SDL3)
target_compile_options(ki_imgui PRIVATE -w)

file(GLOB KI_GENERATED CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/generated/ki1_rec_*.cpp")
if(KI_GENERATED)
  message(STATUS "ki1: usando ${CMAKE_SOURCE_DIR}/generated (código recompilado)")
  set(KI_REC_SOURCES ${KI_GENERATED})
else()
  message(STATUS "ki1: sin código generado todavía -> sólo intérprete (ver KI1_RECOMP.md, paso 3)")
  set(KI_REC_SOURCES runtime/rec_empty.cpp)
endif()

add_library(ki_generated STATIC ${KI_REC_SOURCES})
target_include_directories(ki_generated PUBLIC runtime)
# El código generado es enorme y lineal: -O1 compila mucho más rápido y rinde casi igual.
target_compile_options(ki_generated PRIVATE -O1 -w)

add_executable(ki1
  runtime/main.cpp
  runtime/settings.cpp
  runtime/ui/strings.cpp
  runtime/ui/imgui_layer.cpp
  runtime/ui/panels.cpp
  runtime/ui/launcher.cpp
  runtime/ui/launcher_core.cpp
  runtime/machine.cpp
  runtime/cpu_interp.cpp
  runtime/ide.cpp
  runtime/disk.cpp
  runtime/dcs.cpp
  runtime/netplay.cpp)
target_include_directories(ki1 PRIVATE runtime common)
target_compile_options(ki1 PRIVATE ${KI_WARN})
target_compile_definitions(ki1 PRIVATE KI1_VERSION="${PROJECT_VERSION}")
target_link_libraries(ki1 PRIVATE ki_generated ki_content ki_embed ki_imgui SDL3::SDL3)
if(WIN32)
  target_link_libraries(ki1 PRIVATE ws2_32)
endif()
if(MINGW)
  target_link_options(ki1 PRIVATE -static)
endif()
