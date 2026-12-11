#!/bin/bash
export PATH="$HOME/Tabby/bin:/opt/homebrew/bin:$PATH"
echo "=== which tabby ==="
which tabby
echo "=== tabby --help ==="
timeout 10 tabby --help 2>&1 | head -50
echo "=== tabby help ==="
timeout 10 tabby help 2>&1 | head -50
echo "=== Tabby top-level ==="
ls "$HOME/Tabby"
echo "=== any test-runner scripts ==="
ls "$HOME/Tabby"/*.sh 2>/dev/null
find "$HOME/Tabby" -maxdepth 2 -name '*test*.sh' 2>/dev/null | head
echo "=== DONE ==="
