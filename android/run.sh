#!/system/bin/sh
# Runs inside Android as soon as it is up. With BTW=setup it installs the game, once.
# Otherwise it starts the game, and turns the machine off when the game is closed. With
# BTW=prepare the machine will be frozen in the game's menu and saved to a file.
PATH=/sbin:/system/bin:/system/xbin
game=$(sed "s/.*BTWGAME=\([^ ]*\).*/\1/" /proc/cmdline)

setup() {
  # Only the game, across the whole screen
  settings put global policy_control "immersive.full=*"
  settings put secure immersive_mode_confirmations confirmed
  settings put secure accessibility_large_pointer_icon 1
  settings put system screen_off_timeout 2147483647
  settings put global stay_on_while_plugged_in 7
  settings put global package_verifier_enable 0
  settings put global airplane_mode_on 1
  settings put global wifi_on 0
  # Nothing of this is needed, and all of it takes time and memory
  for p in com.android.vending com.google.android.gms com.google.android.gsf \
    com.google.android.gsf.login com.google.android.googlequicksearchbox com.google.android.gm \
    com.google.android.youtube com.google.android.setupwizard com.google.android.feedback \
    com.google.android.partnersetup com.google.android.backuptransport com.google.android.onetimeinitializer \
    com.google.android.syncadapters.calendar com.google.android.syncadapters.contacts \
    com.google.android.configupdater com.android.chrome com.farmerbb.taskbar.androidx86 \
    com.farmerbb.taskbar com.android.calendar com.android.deskclock com.android.email \
    com.android.dialer com.android.contacts com.android.gallery3d com.android.camera2 \
    com.android.bluetooth com.android.printspooler com.android.wallpaper.livepicker; do
    pm disable "$p" >/dev/null 2>&1
  done
  pm install -g /data/local/btw/game.apk 2>&1 | tail -n 1 > /dev/ttyS1
  sync
  reboot -p
}

off() {
  echo Q > /dev/ttyS1 # the window can go
  # Leaving the game is what makes it save
  input keyevent KEYCODE_HOME
  sleep 1.5
  sync
  sleep 0.2
  sync
  echo o > /proc/sysrq-trigger
  sleep 5
  reboot -p
}

# Fill most of the unused memory with zeros once: that way it takes no space in the file.
# Not all of it, or Android, which is still busy starting, comes to a standstill.
clear_memory() {
  mount -t tmpfs -o size=2g tmpfs /btw/zeros
  sync
  echo 3 > /proc/sys/vm/drop_caches
  free=$(sed -n 's/MemFree: *\([0-9]*\) kB/\1/p' /proc/meminfo)
  dd if=/dev/zero of=/btw/zeros/file bs=1048576 count=$((free / 1024 - 600)) 2>/dev/null &
  tries=0
  while [ -d /proc/$! ] && [ $tries -lt 30 ]; do sleep 0.1; tries=$((tries + 1)); done
  kill -9 $! 2>/dev/null
  rm /btw/zeros/file
  umount /btw/zeros
}

# Whether the game is still on the screen. When it is closed (Escape does that), Android may
# keep its process for later. But it tells Linux how well it could do without it: 0 is the
# app in front, 700 and more are apps that nobody sees any more.
is_open() {
  pid=$(pidof $game) || return 1
  read -r spare 2>/dev/null < /proc/${pid%% *}/oom_score_adj || return 1
  [ "$spare" -lt 700 ]
}

play() {
  # No home screen behind the game, just the black wallpaper
  pm disable com.android.launcher3 >/dev/null 2>&1
  size=$(sed "s/.*video=\([0-9x]*\).*/\1/" /proc/cmdline)
  /btw/controls ${size%x*} ${size#*x} &
  controls=$!
  # To look for problems: BTWLOG in the kernel's options sends Android's log to the first line
  case "$(cat /proc/cmdline)" in *BTWLOG*) logcat > /dev/ttyS0 & ;; esac
  am start -n $game/.Main
  sleep 4
  # The engine of these games adds its picture while Android arranges the window, and Android
  # 7 then forgets to show it until something changes the size of the window: do that, shortly.
  wm overscan 0,0,0,2
  sleep 1
  wm overscan reset
  echo "game is open" > /dev/ttyS1
  gone=0
  while [ -d /proc/$controls ] && [ $gone -lt 3 ]; do
    if is_open; then gone=0; else gone=$((gone + 1)); fi
    sleep 0.2
  done
  off
}

case "$(cat /proc/cmdline)" in
  *BTW=setup*) setup ;;
  *BTW=prepare*) clear_memory; play ;;
  *BTW=play*) play ;;
esac
