cmake_minimum_required(VERSION 3.16)
project(ron_lan_companion CXX)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_executable(RoN_LAN_Companion WIN32
    main_win32.cpp
    broker_client.cpp
    patch_manager.cpp
)

target_compile_definitions(RoN_LAN_Companion PRIVATE UNICODE _UNICODE _WIN32_WINNT=0x0600)
target_link_libraries(RoN_LAN_Companion PRIVATE
    ws2_32
    iphlpapi
    comctl32
    shell32
    ole32
    gdi32
    user32
)
target_link_options(RoN_LAN_Companion PRIVATE -municode -static)
