#!/bin/bash
export PATH="$HOME/Tabby/bin:/opt/homebrew/bin:$PATH"
cd "$HOME/clipz" || exit 1
for t in test_store test_formats test_watcher test_m6 test_hotkey; do
  echo "########## $t ##########"
  timeout 90 tabby run $t.tb > /tmp/$t.out 2>&1
  echo "EXIT=$?"
  tail -20 /tmp/$t.out
  echo ""
done
echo "=== ALL DONE ==="
