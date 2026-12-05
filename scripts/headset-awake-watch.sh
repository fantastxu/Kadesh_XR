#!/bin/bash
# Mac side: whenever the Quest is plugged in over USB, push and start
# headset-awake-guard.sh on it (keeps it awake off-face). The guard itself
# restores auto-sleep on the headset when the cable is pulled.
#
#   scripts/headset-awake-watch.sh             # run in the foreground (Ctrl-C to quit)
#   scripts/headset-awake-watch.sh --install   # run as a launchd agent at login
#   scripts/headset-awake-watch.sh --uninstall
set -u
cd "$(dirname "$0")/.."
ROOT="$PWD"
source scripts/env.sh

LABEL=org.homeworldxr.headset-awake
PLIST="$HOME/Library/LaunchAgents/$LABEL.plist"
GUARD="$ROOT/scripts/headset-awake-guard.sh"

case "${1:-}" in
--install)
    mkdir -p "$HOME/Library/LaunchAgents"
    cat > "$PLIST" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>Label</key><string>$LABEL</string>
    <key>ProgramArguments</key>
    <array><string>/bin/bash</string><string>$ROOT/scripts/headset-awake-watch.sh</string></array>
    <key>RunAtLoad</key><true/>
    <key>KeepAlive</key><true/>
    <key>StandardOutPath</key><string>/tmp/$LABEL.log</string>
    <key>StandardErrorPath</key><string>/tmp/$LABEL.log</string>
</dict>
</plist>
EOF
    launchctl bootout "gui/$(id -u)/$LABEL" 2>/dev/null
    launchctl bootstrap "gui/$(id -u)" "$PLIST"
    echo "installed: $PLIST (log /tmp/$LABEL.log)"
    exit 0
    ;;
--uninstall)
    launchctl bootout "gui/$(id -u)/$LABEL" 2>/dev/null
    rm -f "$PLIST"
    echo "uninstalled"
    exit 0
    ;;
esac

# Poll the USB-attached adb devices. Only Meta/Oculus headsets get the guard;
# any other adb device (phones, other vendors' headsets) is left alone. Every
# command names its device with -s, so several devices at once are fine.
handled=" "   # serials seen while attached (guarded or skipped)
while true; do
    current=" "
    while read -r serial state rest; do
        [ "$state" = device ] || continue
        # USB only: Wi-Fi adb serials are ip:port or an mDNS name (adb-..._adb-tls-connect._tcp).
        # (Newer adb prints the USB port as a bare "0-2.3", without a "usb:" prefix.)
        case "$serial" in *:*|*._tcp*) continue ;; esac
        current="$current$serial "
        case "$handled" in *" $serial "*) continue ;; esac
        maker=$("$ADB" -s "$serial" shell getprop ro.product.manufacturer 2>/dev/null | tr -d '\r')
        [ -n "$maker" ] || continue   # adbd not ready yet: retry next round
        handled="$handled$serial "
        model=$("$ADB" -s "$serial" shell getprop ro.product.model 2>/dev/null | tr -d '\r')
        case "$maker" in
        Oculus|Meta*)
            echo "$(date '+%F %T') $serial ($maker $model) connected: starting guard"
            "$ADB" -s "$serial" push "$GUARD" /data/local/tmp/headset-awake-guard.sh >/dev/null \
                && "$ADB" -s "$serial" shell sh /data/local/tmp/headset-awake-guard.sh start
            ;;
        *)
            echo "$(date '+%F %T') $serial ($maker $model) connected: not a Quest, ignored"
            ;;
        esac
    done < <("$ADB" devices -l 2>/dev/null | tail -n +2)
    # Forget devices that went away, so a re-plug starts the guard again.
    for serial in $handled; do
        case "$current" in *" $serial "*) ;; *)
            handled="${handled/ $serial / }"
            echo "$(date '+%F %T') $serial disconnected"
            ;;
        esac
    done
    sleep 3
done
