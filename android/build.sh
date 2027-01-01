#!/usr/bin/env bash
# Builds the three small programs and adds ours to Android's initrd.
#   build.sh FOLDER      with initrd-android.img in it; makes initrd.img, gamepad and window.so there
# CC is the compiler; TIME, for Nix, the date all files get.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
out="$1"
cc="${CC:-gcc}"

"$cc" -O2 -Wall -Wextra -o "$out/gamepad" "$here/gamepad.c" -lm
"$cc" -O2 -Wall -Wextra -shared -fPIC -o "$out/window.so" "$here/window.c" -ldl

# Debian keeps some of the kernel's headers in a folder that gcc doesn't look in for 32-bit
# programs.
headers="/usr/include/$("$cc" -print-multiarch 2>/dev/null || true)"

mkdir -p "$out/extra/btw" "$out/extra/scripts"
"$cc" -m32 -march=i686 -msse2 -mfpmath=sse -O2 -Wall -Wextra -static -nostdlib -ffreestanding \
  -fno-stack-protector -fno-pic -no-pie -fno-asynchronous-unwind-tables -fcf-protection=none -s \
  -idirafter "$headers" \
  -o "$out/extra/btw/controls" "$here/controls.c"
# fix.so is loaded into the game, so it has to fit Android's libraries. These two stand in for them.
for lib in dl:dlsym log:__android_log_print; do
  echo "__attribute__((visibility(\"default\"))) void ${lib#*:}(void) {}" > "$out/stub.c"
  "$cc" -m32 -shared -fPIC -nostdlib -ffreestanding -fcf-protection=none -Wl,-soname,"lib${lib%:*}.so" \
    -o "$out/lib${lib%:*}.so" "$out/stub.c"
done
"$cc" -m32 -march=i686 -msse2 -mstackrealign -O2 -Wall -Wextra -shared -fPIC -nostdlib -ffreestanding \
  -fno-stack-protector -fno-asynchronous-unwind-tables -fcf-protection=none -fvisibility=hidden -s \
  -Wl,--hash-style=both -Wl,-soname,fix.so -o "$out/extra/btw/fix.so" "$here/fix.c" -L"$out" -llog -ldl
rm "$out/stub.c" "$out/libdl.so" "$out/liblog.so"
cp "$here/run.sh" "$here/init.btw.rc" "$here/black.png" "$out/extra/btw/"
cp "$here/hook.sh" "$out/extra/scripts/9-btw"
if [ -n "${TIME:-}" ]; then find "$out/extra" -exec touch -h -d "@$TIME" {} +; fi

# Linux unpacks several archives one after the other
{
  cat "$out/initrd-android.img"
  (cd "$out/extra" && find . | LC_ALL=C sort | cpio --quiet --reproducible -o -H newc -R 0:0) | gzip -9n
} > "$out/initrd.img"
