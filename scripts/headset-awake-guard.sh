#!/system/bin/sh
# Runs ON THE HEADSET (pushed to /data/local/tmp by headset-awake-watch.sh).
# Keeps the Quest awake off-face (virtual proximity CLOSE) while a USB host is
# connected, and restores normal auto-sleep once the cable is pulled. The Mac
# cannot do the second half itself: after unplugging, adb no longer reaches the
# device, so this loop runs detached on the device and outlives the adb session.
#
#   sh headset-awake-guard.sh start   # prox_close + start the detached loop
#   sh headset-awake-guard.sh stop    # stop the loop + restore auto-sleep
#   sh headset-awake-guard.sh status

DIR=/data/local/tmp
PIDFILE=$DIR/hw-awake-guard.pid
LOG=$DIR/hw-awake-guard.log
SELF=$DIR/headset-awake-guard.sh

usb_host_connected() {
    # The device handler's own line; not host_connected= or audio_accessory_connected=.
    dumpsys usb | grep -qE '^ *connected=true'
}

running() {
    [ -f $PIDFILE ] && kill -0 "$(cat $PIDFILE)" 2>/dev/null
}

log() {
    echo "$(date '+%m-%d %H:%M:%S') $*" >> $LOG
}

case "$1" in
start)
    # A headset that was off (e.g. died) shows up on adb while still booting, and
    # "am broadcast" fails before boot_completed. Wait for it (at most ~2 min).
    tries=0
    while [ "$(getprop sys.boot_completed)" != 1 ] && [ $tries -lt 60 ]; do
        sleep 2
        tries=$((tries + 1))
    done
    am broadcast -a com.oculus.vrpowermanager.prox_close >/dev/null
    if running; then
        echo "guard already running (pid $(cat $PIDFILE)), prox_close re-sent"
        exit 0
    fi
    setsid nohup sh $SELF loop </dev/null >/dev/null 2>&1 &
    sleep 1
    echo "guard started (pid $(cat $PIDFILE 2>/dev/null))"
    ;;
loop)
    echo $$ > $PIDFILE
    log "start: prox_close on"
    misses=0
    while true; do
        sleep 5
        if usb_host_connected; then
            misses=0
        else
            misses=$((misses + 1))
            # Two misses in a row (~10 s) so a USB re-enumeration is not an unplug.
            if [ $misses -ge 2 ]; then
                am broadcast -a com.oculus.vrpowermanager.automation_disable >/dev/null
                log "usb gone: automation_disable, auto-sleep restored"
                rm -f $PIDFILE
                exit 0
            fi
        fi
    done
    ;;
stop)
    running && kill "$(cat $PIDFILE)"
    rm -f $PIDFILE
    am broadcast -a com.oculus.vrpowermanager.automation_disable >/dev/null
    log "stop: automation_disable"
    echo "guard stopped, auto-sleep restored"
    ;;
status)
    if running; then echo "guard running (pid $(cat $PIDFILE))"; else echo "guard not running"; fi
    dumpsys vrpowermanager | grep -E 'Virtual proximity state|^State:'
    ;;
*)
    echo "usage: $0 start|stop|status" >&2
    exit 1
    ;;
esac
