#!/bin/bash
export PATH="$HOME/Tabby/bin:/opt/homebrew/bin:$PATH"
cd "$HOME/clipz" || exit 1
echo "=== sanity: test_clip (after clip.tb comment re-sync) ==="
timeout 60 tabby run test_clip.tb > /tmp/tc.out 2>&1
echo "EXIT=$?"
tail -24 /tmp/tc.out
echo "=== rebuild package (recompiles updated clip.tb) ==="
timeout 150 tabby build main.manifest > /tmp/build2.out 2>&1
echo "BUILD_EXIT=$?"
tail -4 /tmp/build2.out
echo "=== artifacts ==="
ls -la "$HOME/clipz"/*.t
echo "=== DONE ==="
