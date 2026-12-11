echo "=== GUI SESSION ==="
ps aux | grep -i WindowServer | grep -v grep | head -2
printf "managername: "; launchctl managername 2>/dev/null || echo n/a
echo "=== cmake availability (not in PATH earlier) ==="
ls /opt/homebrew/bin/cmake /usr/local/bin/cmake /Applications/CMake.app/Contents/bin/cmake 2>/dev/null || echo "no cmake found in common spots"
echo "=== Tabby plugin sources ==="
ls "$HOME/Tabby/src/plugins" 2>/dev/null
find "$HOME/Tabby/src" -maxdepth 3 -name 'demo*' 2>/dev/null | head
echo "=== build_macos.sh: plugin/dylib/clang lines ==="
grep -nE 'dylib|dynamiclib|clang|framework|fobjc|plugin|cmake' "$HOME/Tabby/build_macos.sh" 2>/dev/null | head -50
echo "=== any CMakeLists for plugins ==="
find "$HOME/Tabby/src/plugins" -maxdepth 2 -name 'CMakeLists.txt' 2>/dev/null | head
echo "=== otool of demo.dylib (deps) ==="
otool -L "$HOME/Tabby/bin/plugins/demo.dylib" 2>/dev/null | head -15
echo "=== DONE ==="
