#!/bin/bash
export PATH="$HOME/Tabby/bin:/opt/homebrew/bin:$PATH"
cd "$HOME/clipz" || exit 1
echo "=== run test_clip.tb (macOS backend acceptance) ==="
timeout 90 tabby run test_clip.tb 2>&1
echo "=== EXIT=$? ==="
echo "=== DONE ==="
