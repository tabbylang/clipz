# winclip plugin — Windows clipboard & hotkey native plugin for Tabby.
# 
# Build:
#   cmake -B build -DTABBY_INCLUDE=<path-to-tabby>/src/common/include
#   cmake --build build --config Release
#
# Output: winclip.dll -> copy to <project>/plugins/

cmake_minimum_required(VERSION 3.8)
project(winclip C)

if(MSVC)
    add_definitions(-D_CRT_SECURE_NO_WARNINGS)
endif()

add_library(winclip SHARED winclip.c)

# Tabby plugin ABI header
if(DEFINED TABBY_INCLUDE)
    target_include_directories(winclip PRIVATE ${TABBY_INCLUDE})
else()
    # Default: assume Tabby is at D:/GitHub/Tabby
    target_include_directories(winclip PRIVATE 
        ${CMAKE_CURRENT_SOURCE_DIR}/../../../Tabby/src/common/include)
endif()

# Windows libraries (gdi32: GetDIBits/CreateDIBitmap for clipboard image I/O)
if(WIN32)
    target_link_libraries(winclip PRIVATE user32 kernel32 shell32 gdi32)
endif()

# On POSIX, keep output lean (though this plugin is Windows-only)
if(NOT WIN32)
    set_target_properties(winclip PROPERTIES 
        C_VISIBILITY_PRESET hidden 
        PREFIX "")
endif()
