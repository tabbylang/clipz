#!/bin/bash
SDK=$(xcrun --show-sdk-path)
echo "SDK=$SDK"
echo "=== CoreGraphics Headers matching Event ==="
ls "$SDK/System/Library/Frameworks/CoreGraphics.framework/Headers/" 2>/dev/null | grep -i event
echo "=== files declaring CGEventTapCreate ==="
grep -rl "CGEventTapCreate" "$SDK/System/Library/Frameworks/" 2>/dev/null | head
echo "=== files declaring CGEventTapRef ==="
grep -rl "CGEventTapRef" "$SDK/System/Library/Frameworks/" 2>/dev/null | head
echo "=== CoreGraphics umbrella includes ==="
grep -i "event" "$SDK/System/Library/Frameworks/CoreGraphics.framework/Headers/CoreGraphics.h" 2>/dev/null
echo "=== DONE ==="
