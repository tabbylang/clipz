echo "=== ~/Tabby top ==="
ls -la "$HOME/Tabby" | head -60
echo "=== ~/Tabby/bin ==="
ls -la "$HOME/Tabby/bin" 2>/dev/null
echo "=== tabby/cl/mk/vm executables ==="
find "$HOME/Tabby" -maxdepth 3 -type f \( -name tabby -o -name cl -o -name mk -o -name vm \) 2>/dev/null
echo "=== dylib plugins ==="
find "$HOME/Tabby" -maxdepth 4 -name '*.dylib' 2>/dev/null | head -40
echo "=== stdlib ==="
ls "$HOME/Tabby/bin/stdlib" 2>/dev/null | head -30
echo "=== plugins dir ==="
ls -la "$HOME/Tabby/bin/plugins" 2>/dev/null | head -30
echo "=== mac-tests.log tail ==="
tail -25 "$HOME/mac-tests.log" 2>/dev/null
echo "=== macbuild.log tail ==="
tail -15 "$HOME/macbuild.log" 2>/dev/null
echo "=== DONE ==="
