#!/usr/bin/env bash
# noteofffix - starts the MIDI transform and keeps the keyboard -> Pianoteq
# chain wired through it. Idempotent: safe to run repeatedly (e.g. at login).
#
# Configuration (environment variables):
#   MIDI_SOURCE_PORT  capture port of your keyboard
#                     (default: "Midi-Bridge:CASIO USB-MIDI: MIDI 1 (capture)")
#   MIDI_TARGET_PORT  input port of the instrument
#                     (default: "Pianoteq:midi_in")
#
# Find your port names with:  pw-link -o | grep -i capture

set -u

MIDI_SOURCE_PORT="${MIDI_SOURCE_PORT:-Midi-Bridge:CASIO USB-MIDI: MIDI 1 (capture)}"
MIDI_TARGET_PORT="${MIDI_TARGET_PORT:-Pianoteq:midi_in}"

LOG="$HOME/.local/state/noteofffix.log"
mkdir -p "$(dirname "$LOG")"

log() { echo "$(date '+%F %T') $*" >>"$LOG"; }

# Locate the transform binary: prefer PATH, fall back to a per-user install.
if command -v noteofffix >/dev/null 2>&1; then
    BIN="$(command -v noteofffix)"
elif [ -x "$HOME/.local/bin/noteofffix" ]; then
    BIN="$HOME/.local/bin/noteofffix"
else
    log "ERROR: noteofffix binary not found (run 'make install' first)"
    exit 1
fi

# 1) start the transform if not already running
if ! pgrep -x noteofffix >/dev/null 2>&1; then
    nohup "$BIN" >>"$LOG" 2>&1 &
    log "started noteofffix (pid $!) from $BIN"
fi

# 2) wait (up to ~90 s) for the client to appear in the PipeWire graph
found=0
for _ in $(seq 1 180); do
    if pw-link -l 2>/dev/null | grep -q "noteofffix"; then
        found=1
        break
    fi
    sleep 0.5
done
if [ "$found" != 1 ]; then
    log "ERROR: noteofffix never appeared in the PipeWire graph; giving up"
    exit 1
fi

# Returns 0 if a link out-port -> in-port exists in the graph.
link_exists() {
    pw-link -l 2>/dev/null | awk -v o="$1" '
        index($0, o) == 1 { found = 1; next }
        found { if ($0 ~ /\|->/) { split($0, a, " "); print a[2]; exit } else exit }
    ' | grep -qx "$2"
}

# 3) make sure the chain is exactly:
#      $MIDI_SOURCE_PORT -> noteofffix:in -> noteofffix:out -> $MIDI_TARGET_PORT
# The direct source->target link must NOT also exist, or every note-off
# would reach the instrument twice (once raw with vel 0, once lifted).
pw-link -d "$MIDI_SOURCE_PORT" "$MIDI_TARGET_PORT" 2>>"$LOG" || true
pw-link    "$MIDI_SOURCE_PORT" "noteofffix:in"      2>>"$LOG" || true
pw-link    "noteofffix:out"     "$MIDI_TARGET_PORT" 2>>"$LOG" || true

# 4) verify the chain is actually complete (e.g. the keyboard may not be
# connected at login - in that case re-run this script once it is).
if link_exists "$MIDI_SOURCE_PORT" "noteofffix:in" &&
   link_exists "noteofffix:out" "$MIDI_TARGET_PORT"; then
    log "chain ensured: $MIDI_SOURCE_PORT -> noteofffix -> $MIDI_TARGET_PORT"
else
    log "ERROR: chain incomplete (keyboard or instrument not present?); re-run this script once both are connected"
    exit 1
fi
