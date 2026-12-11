#!/bin/bash
export PATH="$HOME/Tabby/bin:/opt/homebrew/bin:$PATH"
cd "$HOME/clipz" || exit 1
echo "=== run test_formats ==="
timeout 90 tabby run test_formats.tb > /tmp/test_formats.out 2>&1
echo "EXIT=$?"
echo "=== FAIL lines (should be none) ==="
grep -n "\[FAIL\]" /tmp/test_formats.out
echo "=== tail 8 ==="
tail -8 /tmp/test_formats.out
echo "=== DONE ==="
