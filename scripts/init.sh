#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# init.sh -- LG C1 (webOS 6 / 4.4.84-229) HDMI-input DTS 5.1 passthrough manager.
# Runs on the TV as root. Always exits 0 on boot so webosbrew's failsafe is never tripped.
set -u

D=/var/lib/webosbrew/c1-hdmi-dts
HOOK=/var/lib/webosbrew/init.d/40-c1-hdmi-dts
RUN=/run/c1-hdmi-dts
LOG=/tmp/c1-hdmi-dts.log
WANT_KERNEL=4.4.84-229.kcl4tv.6

log() { echo "[$(date '+%F %T')] $*" >> "$LOG" 2>/dev/null; }

get_ports() {
    if [ -f "$D/ports" ]; then
        cat "$D/ports"
    else
        echo "4"
    fi
}

pick_python() {
    if command -v python3 >/dev/null 2>&1; then echo python3
    elif command -v python >/dev/null 2>&1; then echo python
    elif command -v python2 >/dev/null 2>&1; then echo python2
    else return 1; fi
}

ensure_edids() {
    py=$(pick_python) || { log "ERROR: python not found"; return 1; }
    for p in $(get_ports); do
        case "$p" in 1|2|3|4) ;; *) continue ;; esac
        idx=$((p - 1))
        proc="/proc/lg/hdmi20/port$idx/edid_file_rw"
        orig="$D/edid_port${idx}_orig.txt"
        dts="$D/edid_port${idx}_dts.txt"
        [ -e "$proc" ] || { log "WARN: $proc missing"; continue; }
        if [ ! -f "$orig" ]; then
            cat "$proc" > "$orig.tmp" && mv -f "$orig.tmp" "$orig" || { rm -f "$orig.tmp"; continue; }
            log "backed up stock EDID for HDMI $p (port$idx)"
        fi
        if [ ! -f "$dts" ]; then
            if out=$("$py" "$D/edid-dts.py" "$orig" "$dts.tmp" 2>&1); then
                mv -f "$dts.tmp" "$dts"
                log "built DTS EDID for HDMI $p (port$idx): $out"
            else
                rm -f "$dts.tmp"
                log "ERROR: edid-dts.py failed for HDMI $p: $out"
            fi
        fi
    done
}

edid_apply_all() {
    kind="$1"
    for p in $(get_ports); do
        case "$p" in 1|2|3|4) ;; *) continue ;; esac
        idx=$((p - 1))
        src="$D/edid_port${idx}_${kind}.txt"
        dst="/proc/lg/hdmi20/port$idx/edid_file_rw"
        [ -f "$src" ] && [ -e "$dst" ] || continue
        if ! cmp -s "$src" "$dst" 2>/dev/null; then
            if cat "$src" > "$dst" 2>/dev/null; then
                "$D/hpd64" "$p" 2 >/dev/null 2>&1 || true
                log "applied ${kind} EDID to HDMI $p (port$idx) + pulsed HPD"
            fi
        fi
    done
}

mod_enable() {
    [ -w /sys/module/c1_hdmi_dts/parameters/enabled ] && echo "$1" > /sys/module/c1_hdmi_dts/parameters/enabled 2>/dev/null
}

start_watchers() {
    mkdir -p "$RUN"
    dpid=$(cat "$RUN/daemon.pid" 2>/dev/null)
    if [ -z "$dpid" ] || ! kill -0 "$dpid" 2>/dev/null; then
        "$D/c1_hdmi_dts_d" </dev/null >/dev/null 2>&1 &
        echo "$!" > "$RUN/daemon.pid"
    fi

    wpid=$(cat "$RUN/watcher.pid" 2>/dev/null)
    if [ -z "$wpid" ] || ! kill -0 "$wpid" 2>/dev/null; then
        (
            read -r MY _ < /proc/self/stat
            echo "$MY" > "$RUN/watcher.pid"
            trap 'rm -f "$RUN/watcher.pid"' EXIT
            trap 'exit 0' INT TERM HUP
            while [ -f "$D/enabled" ]; do
                out="" digital=""
                luna-send -i luna://com.webos.settingsservice/getSystemSettings \
                    '{"category":"sound","keys":["soundOutput","soundOutputDigital"],"subscribe":true}' \
                    </dev/null 2>/dev/null | while read -r line; do
                        [ -f "$D/enabled" ] || break
                        v=$(echo "$line" | sed -n 's/.*"soundOutput" *: *"\([^"]*\)".*/\1/p'); [ -n "$v" ] && out=$v
                        v=$(echo "$line" | sed -n 's/.*"soundOutputDigital" *: *"\([^"]*\)".*/\1/p'); [ -n "$v" ] && digital=$v
                        [ -n "$out" ] && [ -n "$digital" ] || continue
                        case "$out:$digital" in
                            external_arc:passThrough|external_optical:passThrough)
                                mod_enable 1
                                edid_apply_all dts
                                ;;
                            *)
                                mod_enable 0
                                edid_apply_all orig
                                ;;
                        esac
                    done
                sleep 5
            done
        ) </dev/null >/dev/null 2>&1 &
    fi
}

do_start() {
    rel=$(uname -r)
    if [ "$rel" != "$WANT_KERNEL" ]; then
        log "REFUSED: kernel $rel != $WANT_KERNEL"
        return 1
    fi
    if [ "$(cat /sys/module/module/parameters/sig_enforce 2>/dev/null)" = "Y" ]; then
        log "REFUSED: kernel enforces module signatures"
        return 1
    fi
    ensure_edids || return 1
    : > "$D/enabled"
    if [ ! -e /sys/module/c1_hdmi_dts ]; then
        if ! insmod "$D/c1_hdmi_dts.ko" >> "$LOG" 2>&1; then
            log "REFUSED: insmod c1_hdmi_dts.ko failed (check dmesg)"
            return 1
        fi
    fi
    start_watchers
}

do_stop() {
    rm -f "$D/enabled"
    for f in "$RUN/watcher.pid" "$RUN/daemon.pid"; do
        p=$(cat "$f" 2>/dev/null)
        [ -n "$p" ] && kill "$p" 2>/dev/null || true
        rm -f "$f"
    done
    mod_enable 0
    edid_apply_all orig || true
    [ -e /sys/module/c1_hdmi_dts ] && rmmod c1_hdmi_dts 2>/dev/null || true
    log "stopped and restored stock EDID + kernel"
}

cmd="${1:-boot}"
case "$cmd" in
    boot)   do_start || true; exit 0 ;;
    start)  do_start ;;
    stop)   do_stop ;;
    remove) do_stop; rm -f "$HOOK"; rm -rf "$D" "$RUN"; echo "c1-hdmi-dts: removed" ;;
    status)
        echo "kernel=$(uname -r)"
        echo "hook=$([ -x "$HOOK" ] && echo 1 || echo 0)"
        echo "module=$([ -e /sys/module/c1_hdmi_dts ] && echo 1 || echo 0)"
        echo "enabled=$(cat /sys/module/c1_hdmi_dts/parameters/enabled 2>/dev/null || echo 0)"
        dp=$(cat "$RUN/daemon.pid" 2>/dev/null)
        wp=$(cat "$RUN/watcher.pid" 2>/dev/null)
        echo "daemon=$([ -n "$dp" ] && kill -0 "$dp" 2>/dev/null && echo "running($dp)" || echo stopped)"
        echo "watcher=$([ -n "$wp" ] && kill -0 "$wp" 2>/dev/null && echo "running($wp)" || echo stopped)"
        echo "ports=$(get_ports)"
        for p in $(get_ports); do
            case "$p" in 1|2|3|4) ;; *) continue ;; esac
            idx=$((p - 1))
            active=$(cmp -s "$D/edid_port${idx}_dts.txt" "/proc/lg/hdmi20/port$idx/edid_file_rw" 2>/dev/null && echo dts || echo stock)
            echo "hdmi${p}_edid=$active"
        done
        ;;
    *) echo "usage: $0 boot|start|stop|status|remove"; exit 2 ;;
esac
