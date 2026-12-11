#!/bin/bash
export PATH="/opt/homebrew/bin:$PATH"
cd "$HOME/clipz/plugins/macclip" || exit 1
echo "=== CMAKE CONFIGURE ==="
cmake -B build -DCMAKE_BUILD_TYPE=Release -DTABBY_INCLUDE="$HOME/Tabby/src/common/include" 2>&1
echo "=== CMAKE BUILD ==="
cmake --build build --config Release 2>&1
echo "=== ARTIFACTS ==="
find "$HOME/clipz/plugins/macclip/build" -name '*.dylib' 2>/dev/null
echo "=== DONE ==="
