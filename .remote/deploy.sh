#!/bin/bash
export PATH="/opt/homebrew/bin:$PATH"
cd "$HOME/clipz" || exit 1
echo "=== built dylib ==="
ls -la plugins/macclip/build/macclip.dylib
echo "=== exported symbols (tabby_plugin_init + descriptor) ==="
nm -gU plugins/macclip/build/macclip.dylib 2>/dev/null | grep -i tabby
echo "=== deploy to project plugins/ (mirrors Windows plugins/winclip.dll) ==="
cp -f plugins/macclip/build/macclip.dylib plugins/macclip.dylib
ls -la plugins/*.dylib 2>/dev/null
echo "=== clipz project files present ==="
ls "$HOME/clipz"/*.tb 2>/dev/null | wc -l
ls "$HOME/clipz"/main.manifest 2>/dev/null
ls "$HOME/clipz"
echo "=== Tabby runtime + bin/plugins ==="
ls "$HOME/Tabby/bin/"
echo "--- plugins ---"
ls "$HOME/Tabby/bin/plugins/"
echo "=== DONE ==="
