#!/bin/bash
export PATH="/opt/homebrew/bin:$PATH"
mkdir -p "$HOME/clipz/plugins/macclip"
echo "CMAKE: $(cmake --version | head -1)"
echo "CLANG: $(clang --version | head -1)"
echo "PREPARED: $HOME/clipz"
ls -la "$HOME/clipz"
