#!/bin/bash
export PATH="$HOME/Tabby/bin:/opt/homebrew/bin:$PATH"
cd "$HOME/clipz" || exit 1
echo "=== tabby build main.manifest (incremental compile + pack) ==="
timeout 150 tabby build main.manifest > /tmp/build.out 2>&1
echo "EXIT=$?"
tail -40 /tmp/build.out
echo "=== .t package artifacts ==="
ls -la "$HOME/clipz"/*.t 2>/dev/null
find "$HOME/clipz" -maxdepth 2 -name '*.t' 2>/dev/null
echo "=== compiled .tbc modules ==="
find "$HOME/clipz" -maxdepth 2 -name '*.tbc' 2>/dev/null | sort
echo "=== DONE ==="
