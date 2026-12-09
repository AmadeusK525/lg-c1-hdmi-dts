#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# install.sh -- install, inspect, or remove lg-c1-hdmi-dts on a rooted LG C1 over SSH.
#
# Usage:
#   ./install.sh [-i KEY] root@<tv-ip> [--ports 4 | 1,3,4]
#   ./install.sh [-i KEY] root@<tv-ip> --status
#   ./install.sh [-i KEY] root@<tv-ip> --remove
set -eu

HERE=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
DEST=/var/lib/webosbrew/c1-hdmi-dts
HOOK=/var/lib/webosbrew/init.d/40-c1-hdmi-dts
WANT_KERNEL=4.4.84-229.kcl4tv.6

ACTION=install
PORTS="4"
SSH_KEY=""
TARGET=""

usage() {
    cat <<'EOF'
Usage:
  ./install.sh [-i SSH_KEY] root@<tv-ip> [--ports 4 | 1,3,4]
  ./install.sh [-i SSH_KEY] root@<tv-ip> --status
  ./install.sh [-i SSH_KEY] root@<tv-ip> --remove

Options:
  -i KEY           SSH private key file (optional if configured in ~/.ssh/config)
  --ports LIST     Comma-separated 1-based HDMI ports to advertise DTS on (default: 4).
                   Avoid port 2 on LG C1 (that is the HDMI ARC port).
  --status         Show installation and runtime status on the TV
  --remove         Stop, restore stock EDID + kernel instructions, and delete all files
EOF
    exit 2
}

while [ $# -gt 0 ]; do
    case "$1" in
        -i)       [ $# -ge 2 ] || usage; SSH_KEY=$2; shift 2 ;;
        --ports)  [ $# -ge 2 ] || usage; PORTS=$2; shift 2 ;;
        --status) ACTION=status; shift ;;
        --remove) ACTION=remove; shift ;;
        -h|--help) usage ;;
        -*)       echo "Unknown option: $1" >&2; usage ;;
        *)        [ -z "$TARGET" ] || usage; TARGET=$1; shift ;;
    esac
done

[ -n "$TARGET" ] || usage

run_ssh() {
    if [ -n "$SSH_KEY" ]; then
        ssh -i "$SSH_KEY" -o ConnectTimeout=8 "$TARGET" "$@"
    else
        ssh -o ConnectTimeout=8 "$TARGET" "$@"
    fi
}

run_scp() {
    if [ -n "$SSH_KEY" ]; then
        scp -i "$SSH_KEY" -o ConnectTimeout=8 "$@"
    else
        scp -o ConnectTimeout=8 "$@"
    fi
}

if [ "$ACTION" = "status" ]; then
    run_ssh "[ -x $DEST/init.sh ] && sh $DEST/init.sh status || echo 'c1-hdmi-dts: not installed'"
    exit 0
fi

if [ "$ACTION" = "remove" ]; then
    run_ssh "[ -x $DEST/init.sh ] && sh $DEST/init.sh remove || echo 'c1-hdmi-dts: not installed'"
    exit 0
fi

NORM_PORTS=""
for p in $(printf '%s' "$PORTS" | tr ',' ' '); do
    case "$p" in
        1|3|4) NORM_PORTS="${NORM_PORTS:+$NORM_PORTS }$p" ;;
        2)
            echo "WARNING: HDMI 2 is the ARC/eARC port on LG C1; including it anyway as requested." >&2
            NORM_PORTS="${NORM_PORTS:+$NORM_PORTS }2"
            ;;
        *) echo "Invalid HDMI port '$p' (must be 1..4)" >&2; exit 2 ;;
    esac
done
[ -n "$NORM_PORTS" ] || { echo "No valid HDMI ports specified." >&2; exit 2; }

BIN_DIR=""
if [ -f "$HERE/out/c1_hdmi_dts.ko" ] && [ -f "$HERE/out/c1_hdmi_dts_d" ] && [ -f "$HERE/out/hpd64" ]; then
    BIN_DIR="$HERE/out"
elif [ -f "$HERE/c1_hdmi_dts.ko" ] && [ -f "$HERE/c1_hdmi_dts_d" ] && [ -f "$HERE/hpd64" ]; then
    BIN_DIR="$HERE"
elif [ -f "$HERE/Makefile" ] && command -v aarch64-linux-gnu-gcc >/dev/null 2>&1; then
    echo "Building aarch64 binaries locally..."
    make -C "$HERE"
    BIN_DIR="$HERE/out"
else
    echo "ERROR: prebuilt binaries not found and aarch64-linux-gnu-gcc is not installed." >&2
    echo "Download a release tarball or install gcc-aarch64-linux-gnu and run 'make'." >&2
    exit 1
fi

SCRIPT_DIR="$HERE/scripts"
[ -f "$SCRIPT_DIR/init.sh" ] || SCRIPT_DIR="$HERE"

echo "Checking TV at $TARGET..."
INFO=$(run_ssh 'printf "%s %s %s\n" "$(id -u)" "$(uname -r)" "$([ -d /var/lib/webosbrew ] && echo 1 || echo 0)"')
TV_UID=$(printf '%s' "$INFO" | awk '{print $1}')
TV_REL=$(printf '%s' "$INFO" | awk '{print $2}')
TV_BREW=$(printf '%s' "$INFO" | awk '{print $3}')

[ "$TV_UID" = "0" ] || { echo "ERROR: SSH user must be root (uid=$TV_UID)" >&2; exit 1; }
[ "$TV_REL" = "$WANT_KERNEL" ] || { echo "ERROR: unsupported kernel '$TV_REL' (this build is for $WANT_KERNEL only)" >&2; exit 1; }
[ "$TV_BREW" = "1" ] || { echo "ERROR: /var/lib/webosbrew not found (is the Homebrew Channel installed?)" >&2; exit 1; }

echo "Installing to $DEST (HDMI port(s): $NORM_PORTS)..."
run_ssh "[ -x $DEST/init.sh ] && sh $DEST/init.sh stop || true; mkdir -p $DEST /var/lib/webosbrew/init.d"
run_scp "$BIN_DIR/c1_hdmi_dts.ko" "$BIN_DIR/c1_hdmi_dts_d" "$BIN_DIR/hpd64" \
    "$SCRIPT_DIR/init.sh" "$SCRIPT_DIR/edid-dts.py" "$TARGET:$DEST/"

run_ssh "
set -e
printf '%s\n' '$NORM_PORTS' > '$DEST/ports'
chmod 755 '$DEST/c1_hdmi_dts_d' '$DEST/hpd64' '$DEST/init.sh' '$DEST/edid-dts.py'
printf '#!/bin/sh\nexec sh %s/init.sh boot\n' '$DEST' > '$HOOK'
chmod 755 '$HOOK'
sh '$DEST/init.sh' start
sleep 2
sh '$DEST/init.sh' status
"

echo ""
echo "Done! Make sure TV Digital Sound Output is set to Pass Through (ARC/Optical)."
echo "Live log on TV: /tmp/c1-hdmi-dts.log"
