cmake_minimum_required(VERSION 3.24)

project(GhReleaseBoostWin
    VERSION 1.0.0
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Widgets Network)

set(SOURCES
    src/main.cpp
    src/Models.cpp
    src/ReleaseRepository.cpp
    src/DownloadEngine.cpp
    src/MainWindow.cpp
)
set(HEADERS
    src/Models.h
    src/ReleaseRepository.h
    src/DownloadEngine.h
    src/MainWindow.h
)

qt_add_executable(GhReleaseBoostWin ${SOURCES} ${HEADERS})

target_link_libraries(GhReleaseBoostWin PRIVATE
    Qt6::Core Qt6::Widgets Qt6::Network
)

target_compile_definitions(GhReleaseBoostWin PRIVATE
    APP_VERSION="${PROJECT_VERSION}"
    APP_NAME="GhReleaseBoost"
)

if(WIN32)
    set_target_properties(GhReleaseBoostWin PROPERTIES WIN32_EXECUTABLE TRUE)
    target_sources(GhReleaseBoostWin PRIVATE resources/app.rc)
    target_include_directories(GhReleaseBoostWin PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/resources")
endif()

if(MSVC)
    target_compile_options(GhReleaseBoostWin PRIVATE /utf-8 /W3)
endif()
