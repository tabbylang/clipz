# macclip plugin — the macOS backend of the platform-neutral clipz_* contract.
# Exports the SAME clipz_* symbols as plugins/winclip (winclip.c), so the front-end
# clip.tb is identical on both platforms; only the loaded binary differs.
#
# Build (macOS):
#   cmake -B build -DCMAKE_BUILD_TYPE=Release \
#         -DTABBY_INCLUDE=<tabby>/src/common/include
#   cmake --build build --config Release
# Output: macclip.dylib -> copy to <project>/plugins/ (plugin_load(`macclip`)).
#
# Mirrors src/plugins/gui/CMakeLists.txt's APPLE branch (enable OBJC, link Cocoa).

cmake_minimum_required(VERSION 3.16)
project(macclip C)

if(APPLE)
    enable_language(OBJC)
endif()

add_library(macclip SHARED macclip.m)

# Tabby plugin ABI header (tabby_plugin.h). Pass -DTABBY_INCLUDE=... explicitly;
# the fallback assumes the Tabby checkout sits beside the clipz project.
if(DEFINED TABBY_INCLUDE)
    target_include_directories(macclip PRIVATE ${TABBY_INCLUDE})
else()
    target_include_directories(macclip PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/../../../Tabby/src/common/include)
endif()

if(APPLE)
    # ARC for the Cocoa code; hidden visibility so only TABBY_EXPORT'd symbols
    # (tabby_plugin_init + the descriptor text block) are visible; empty PREFIX so
    # the output is macclip.dylib (not libmacclip.dylib) — plugin_load resolves
    # "<name><ext>" with no lib- prefix.
    set_target_properties(macclip PROPERTIES
        C_VISIBILITY_PRESET hidden
        OBJC_VISIBILITY_PRESET hidden
        PREFIX "")
    target_compile_options(macclip PRIVATE -fobjc-arc)

    # Cocoa: NSPasteboard/NSImage/NSWorkspace/NSStatusItem (AppKit + Foundation).
    # Carbon: kVK_ANSI_* virtual key codes. CoreGraphics: CGEventTap global hotkey.
    find_library(COCOA_FRAMEWORK Cocoa REQUIRED)
    find_library(CARBON_FRAMEWORK Carbon REQUIRED)
    find_library(COREGRAPHICS_FRAMEWORK CoreGraphics REQUIRED)
    target_link_libraries(macclip PRIVATE
        ${COCOA_FRAMEWORK} ${CARBON_FRAMEWORK} ${COREGRAPHICS_FRAMEWORK})
endif()
