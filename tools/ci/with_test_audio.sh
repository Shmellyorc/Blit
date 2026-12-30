#!/usr/bin/env bash
# Keep device tests on a private PulseAudio server with only null sinks.
set -euo pipefail
test "$#" -gt 0
work=$(mktemp -d)
cleanup() {
    if [[ -n "${pump:-}" ]]; then
        kill "$pump" 2>/dev/null || true
        wait "$pump" || true
    fi
    if [[ -n "${daemon:-}" ]]; then
        kill "$daemon" 2>/dev/null || true
        wait "$daemon" || true
    fi
    rm -rf -- "$work"
}
trap cleanup EXIT
export HOME="$work" XDG_CONFIG_HOME="$work" XDG_RUNTIME_DIR="$work" PULSE_RUNTIME_PATH="$work"
export PULSE_SERVER="unix:$work/monitor" PULSE_COOKIE="$work/cookie"
unset DISPLAY WAYLAND_DISPLAY DBUS_SESSION_BUS_ADDRESS
cat >"$work/server.pa" <<EOF
load-module module-native-protocol-unix socket=$work/monitor auth-anonymous=1
load-module module-null-sink sink_name=blit_qualification rate=48000
set-default-sink blit_qualification
EOF
pulseaudio -n --daemonize=no --disallow-exit --exit-idle-time=-1 --use-pid-file=no --file="$work/server.pa" &
daemon=$!
for _ in {1..50}; do
    if pactl info >/dev/null 2>&1; then break; fi
    sleep 0.1
done
pactl list sinks short
test "$(pactl list sinks short | wc -l)" = 1
# Keep the server clock active between recordings.
pacat --device=blit_qualification --playback --raw --rate=48000 --channels=2 --format=s16le \
    --latency-msec=20 </dev/zero &
pump=$!
"$@"
test "$(pactl list sinks short | wc -l)" = 1
