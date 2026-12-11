#!/bin/bash
echo "=== TOOLCHAIN ==="
for c in clang gcc cmake make git xcode-select pkg-config; do
  printf "%s: " "$c"; command -v "$c" || echo MISSING
done
echo "=== TABBY BIN ==="
for c in tabby cl mk vm; do
  printf "%s: " "$c"; command -v "$c" || echo MISSING
done
echo "=== XCODE / CLANG / CMAKE ==="
xcode-select -p 2>/dev/null
clang --version 2>/dev/null | head -2
cmake --version 2>/dev/null | head -1
echo "=== HOME LS ==="
ls -la "$HOME"
echo "=== tabby_plugin.h search ==="
find "$HOME" -maxdepth 6 -name tabby_plugin.h 2>/dev/null | head
echo "=== Tabby dirs ==="
ls -d "$HOME"/*[Tt]abby* 2>/dev/null
ls -d "$HOME"/*/*[Tt]abby* 2>/dev/null
echo "=== winclip.c / clipz search ==="
find "$HOME" -maxdepth 6 -name winclip.c 2>/dev/null | head
find "$HOME" -maxdepth 6 -iname 'clipz*' 2>/dev/null | head
echo "=== dev dirs ==="
ls -d "$HOME/Desktop" "$HOME/Documents" "$HOME/Downloads" "$HOME/Projects" "$HOME/dev" "$HOME/src" 2>/dev/null
echo "=== frameworks ==="
ls -d /System/Library/Frameworks/AppKit.framework /System/Library/Frameworks/Cocoa.framework /System/Library/Frameworks/Carbon.framework 2>/dev/null
echo "=== DONE ==="
