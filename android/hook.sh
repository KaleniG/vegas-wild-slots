# Android-x86 reads this while it starts, before Android itself: put our files into
# Android's (temporary) root folder and have its init start run.sh later.
mkdir -p btw/zeros
cp /btw/run.sh /btw/controls /btw/black.png /btw/fix.so btw/
chmod 755 btw btw/controls
chmod 644 btw/black.png btw/fix.so
cp /btw/init.btw.rc .
echo "import /init.btw.rc" >> init.rc
# No bar with back, home and recent apps at the bottom of the screen
echo "qemu.hw.mainkeys=1" >> default.prop
# Nothing to see when the game is closed
echo "ro.config.wallpaper=/btw/black.png" >> default.prop
# Every app is a copy of this process, so that the game gets fix.so (see fix.c)
sed -i '/^service zygote /a\    setenv LD_PRELOAD /btw/fix.so' init.zygote32.rc
