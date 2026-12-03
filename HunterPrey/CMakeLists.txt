cmake_minimum_required(VERSION 3.21)
project(HunterPrey VERSION 1.0 LANGUAGES C CXX)

# ------------------------------------------------------------------ Optionen
option(HP_WITH_VIEWER "Simulationsfenster mit raylib bauen" ON)
option(HP_ALLOW_DEBUG "Debug-Build erlauben (zum Debuggen; 10-30x langsamer, fuer Training unbrauchbar)" OFF)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build-Typ" FORCE)
endif()

if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT HP_ALLOW_DEBUG)
    message(FATAL_ERROR
        "\nHunterPrey: CMAKE_BUILD_TYPE ist 'Debug'. Das Training laeuft damit 10-30x langsamer.\n"
        "Loesung: Ordner out/build/<preset> loeschen und neu konfigurieren mit\n"
        "    cmake --preset x64-release -DCMAKE_BUILD_TYPE=Release\n"
        "(Visual Studio vorher schliessen - es kann den Cache auf Debug zuruecksetzen.)\n"
        "Wirklich zum Debuggen: -DHP_ALLOW_DEBUG=ON (Preset 'x64-debug' tut das schon).\n")
endif()

if(CMAKE_BUILD_TYPE)
    message(STATUS "HunterPrey Build-Typ: ${CMAKE_BUILD_TYPE}")
    if(NOT CMAKE_BUILD_TYPE MATCHES "^(Release|RelWithDebInfo|MinSizeRel)$")
        message(WARNING "Build-Typ '${CMAKE_BUILD_TYPE}' ist NICHT optimiert: das Training laeuft 10-30x langsamer! "
                        "Fuer Training 'x64-release' waehlen. Bei altem CMake-Cache: Ordner out/build/<preset> loeschen und neu konfigurieren.")
    endif()
endif()

# ------------------------------------------------------------------ Programm
add_executable(HunterPrey
    src/main.cpp
    src/app/Commands.cpp
    src/core/Config.cpp
    src/nn/NeuralNet.cpp
    src/evo/Evolution.cpp
    src/evo/BrainTransfer.cpp
    src/sim/World.cpp
    src/sim/Match.cpp
    src/train/Trainer.cpp
    src/train/Benchmark.cpp
    src/io/BrainIO.cpp
    src/io/WebExport.cpp
)
target_include_directories(HunterPrey PRIVATE src)

# Projektordner fest eintragen: Gehirne, config.ini und Dashboard liegen dort.
target_compile_definitions(HunterPrey PRIVATE HP_PROJECT_DIR="${CMAKE_SOURCE_DIR}")

if(MSVC)
    target_compile_options(HunterPrey PRIVATE /W4 /utf-8 /permissive- /MP
        /wd4244 /wd4267   # float/int-Konvertierungen sind hier gewollt
    )
    target_compile_definitions(HunterPrey PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX WIN32_LEAN_AND_MEAN)
    set_property(DIRECTORY ${CMAKE_SOURCE_DIR} PROPERTY VS_STARTUP_PROJECT HunterPrey)
    set_property(TARGET HunterPrey PROPERTY VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
else()
    target_compile_options(HunterPrey PRIVATE -Wall -Wextra)
endif()

find_package(Threads REQUIRED)
target_link_libraries(HunterPrey PRIVATE Threads::Threads)

# ------------------------------------------------------------------ raylib (Simulationsfenster)
if(HP_WITH_VIEWER)
    find_package(raylib 5.0 QUIET)      # z.B. aus vcpkg
    if(NOT raylib_FOUND)
        message(STATUS "raylib nicht installiert - wird automatisch als ZIP von GitHub geladen (kein Git noetig)")
        include(FetchContent)
        set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
        set(BUILD_GAMES OFF CACHE BOOL "" FORCE)
        set(CUSTOMIZE_BUILD OFF CACHE BOOL "" FORCE)
        # CMake 4.x lehnt sehr alte cmake_minimum_required-Angaben in Fremdprojekten ab
        set(CMAKE_POLICY_VERSION_MINIMUM 3.5 CACHE STRING "" FORCE)
        FetchContent_Declare(raylib
            URL https://github.com/raysan5/raylib/archive/refs/tags/5.5.zip
            DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        )
        FetchContent_MakeAvailable(raylib)
    endif()
    target_sources(HunterPrey PRIVATE src/viz/Viewer.cpp)
    target_link_libraries(HunterPrey PRIVATE raylib)
    target_compile_definitions(HunterPrey PRIVATE HP_WITH_VIEWER=1)
endif()
