#!/bin/bash
export PATH="$HOME/Tabby/bin:/opt/homebrew/bin:$PATH"
cd "$HOME/clipz" || exit 1
for t in test_panel test_tray; do
  echo "########## $t ##########"
  timeout 60 tabby run $t.tb > /tmp/$t.out 2>&1
  echo "EXIT=$? (124=timeout/headless-hang)"
  echo "--- FAIL lines ---"
  grep -n "\[FAIL\]" /tmp/$t.out | head
  echo "--- tail 14 ---"
  tail -14 /tmp/$t.out
  echo ""
done
echo "=== ALL DONE ==="
