#!/bin/bash
echo "=== FAIL / cross-mark lines ==="
grep -nE "\[FAIL\]|✗|失败" /tmp/test_formats.out
echo ""
echo "=== context around each FAIL (-B4 -A2) ==="
grep -E -B4 -A2 "\[FAIL\]" /tmp/test_formats.out
echo ""
echo "=== sandbox / permission messages ==="
grep -niE "sandbox|permitted|denied|operation not" /tmp/test_formats.out
echo "=== DONE ==="
