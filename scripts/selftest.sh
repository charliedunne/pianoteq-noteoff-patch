#!/usr/bin/env bash
# selftest - end-to-end test for noteofffix.
#
# Starts a throwaway noteofffix instance if none is running, waits for it to
# appear in the PipeWire graph, then runs noteofffix_test (which sends six
# known events through the transform and checks the output byte-for-byte).
#
# If an instance is already running (e.g. wired into your live keyboard
# chain), the test runs against it - keep your hands off the keyboard while
# it runs, or stray MIDI will break the expected message order.

set -u

DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

if [ ! -x "$DIR/noteofffix" ] || [ ! -x "$DIR/noteofffix_test" ]; then
    echo "selftest: run 'make' first (binaries not found in $DIR)" >&2
    exit 2
fi

started=0
if ! pgrep -x noteofffix >/dev/null 2>&1; then
    "$DIR/noteofffix" &
    started=$!
    echo "selftest: started throwaway noteofffix (pid $started)"
else
    echo "selftest: using already-running noteofffix instance"
fi

# wait up to ~30 s for the client to appear in the graph
found=0
for _ in $(seq 1 60); do
    if pw-link -l 2>/dev/null | grep -q "noteofffix"; then
        found=1
        break
    fi
    sleep 0.5
done
if [ "$found" != 1 ]; then
    echo "selftest: noteofffix never appeared in the PipeWire graph" >&2
    [ "$started" != 0 ] && kill "$started" 2>/dev/null
    exit 2
fi

"$DIR/noteofffix_test"
rc=$?

if [ "$started" != 0 ]; then
    kill "$started" 2>/dev/null
    wait "$started" 2>/dev/null
    echo "selftest: stopped throwaway noteofffix (pid $started)"
fi

exit $rc
