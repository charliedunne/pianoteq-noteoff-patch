# noteofffix

A tiny JACK/PipeWire MIDI passthrough that fixes how **Pianoteq** handles
MIDI Note Off velocity `0` — the case where a very slow key release sounds
medium-hard instead of soft.

```
keyboard ──► noteofffix:in ──► noteofffix:out ──► Pianoteq:midi_in
              (vel 0 → 1)
```

## The problem

The MIDI 1.0 spec defines the Note Off message as `0x8n nn vv`, but allows
implementations to ignore the velocity byte — so it is perfectly legal for a
keyboard to send `0` there. The **CASIO PX-850** does exactly that when a key
is released very slowly: it reports the release as Note Off with velocity `0`.

Pianoteq (standalone) does not follow the spec here: an incoming velocity of
`0` is treated as *"no data"* and silently replaced by a default value
(≈ 64). The result is that the softest possible key release — the one that
should decay almost inaudibly — decays at **medium-hard** volume.

Workarounds inside Pianoteq do not help: the built-in *Note-off velocity
curve* is applied to the velocity value, but the `0 → 64` substitution happens
independently of it, so no curve setting can recover the soft release.

## How noteofffix addresses it

`noteofffix` is a ~100-line C JACK client that sits in the MIDI path between
the keyboard and the instrument and rewrites **exactly one case**:

| Input event | Output event |
|---|---|
| Note Off (`0x8n`) with velocity `0` | same, with velocity `1` (softest real value) |
| everything else | byte-for-byte unchanged, in order, original timestamps |

Because it only touches the `vel 0` case, it is **idempotent** (a `vel 1`
stays a `vel 1`) and minimally invasive. The transform adds one extra
PipeWire client hop to the MIDI path — roughly 1–3 ms on note-off events,
which is inaudible.

### Why a system-level passthrough?

The alternatives were considered and rejected:

- **Pianoteq's built-in Note-off velocity curve** — does not work; the
  `0 → 64` substitution happens independently of the curve (verified).
- **Keyboard-side settings** — the CASIO PX-850 offers no option to change
  its note-off velocity reporting.
- **Binary-patching Pianoteq** — fragile, breaks on every update, and
  non-reproducible across platforms.

A passthrough client at the system MIDI level (PipeWire's JACK layer or
classic JACK) is portable, survives Pianoteq updates, and can be verified
with a self-test.

## Requirements

- Linux with **PipeWire** (default on modern distros, incl. Ubuntu Studio) or
  classic JACK2 running
- `gcc` and the JACK development headers:
  - Debian/Ubuntu: `sudo apt install libjack-jackd2-dev pkg-config`
- `pw-link` for wiring (part of `pipewire-bin`) — or QJackCtl

## Build

```sh
make            # builds noteofffix, noteofffix_test, midi_probe, midi_send
make test       # end-to-end self-test (expect: PASS)
```

`make test` sends six known events through a running transform and checks the
output byte-for-byte. Keep your hands off the keyboard while it runs.

## Install

Per-user install (no sudo needed):

```sh
make install              # → ~/.local/bin/noteofffix (+ midi_probe, midi_send)
make install-autostart    # → ~/.config/autostart/noteofffix.desktop
```

System-wide: `make install PREFIX=/usr/local` (needs sudo). Make sure the
install `bin` directory is in your `PATH`.

## Deploy / wire the chain

1. Find your keyboard's capture port name:

   ```sh
   pw-link -o | grep -i capture
   # e.g. Midi-Bridge:CASIO USB-MIDI: MIDI 1 (capture)
   ```

2. Wire it through noteofffix. Either run the provided idempotent script
   (with your port names):

   ```sh
   export MIDI_SOURCE_PORT="Midi-Bridge:CASIO USB-MIDI: MIDI 1 (capture)"
   export MIDI_TARGET_PORT="Pianoteq:midi_in"
   ~/.local/lib/noteofffix/noteofffix.sh
   ```

   or do it by hand:

   ```sh
   pw-link -d "$MIDI_SOURCE_PORT" "$MIDI_TARGET_PORT"  # remove direct link!
   pw-link    "$MIDI_SOURCE_PORT" noteofffix:in
   pw-link    noteofffix:out       "$MIDI_TARGET_PORT"
   ```

   **Important:** the direct keyboard → instrument link must be removed, or
   every note-off reaches the instrument twice (once raw with `vel 0`, once
   lifted).

3. Verify:

   ```sh
   pw-link -l | grep -B1 -A1 noteofffix
   ```

4. Play very slow key releases — they should now decay softly.

### Autostart

`make install-autostart` installs a desktop entry that starts the transform at
login and re-asserts the wiring (idempotent, so it is safe if Pianoteq or the
keyboard was not connected yet). To change the default ports for autostart,
edit `~/.config/autostart/noteofffix.desktop` and add an `Environment=` line,
or wrap the script call.

## Diagnostics

- **`midi_probe`** — prints every MIDI event arriving on its input port with
  timestamps. Link it next to the transform to see exactly what the
  instrument receives:

  ```sh
  midi_probe &                     # registers "midi_probe:in"
  pw-link noteofffix:out midi_probe:in
  ```

- **`midi_send`** — sends a fixed pattern once per second (including a
  Note Off with velocity `0`) into its output port. Useful to test the chain
  without a keyboard:

  ```sh
  midi_send &
  pw-link midi_send:out noteofffix:in
  ```

- **`noteofffix_debug`** — a debug build (`make noteofffix_debug`) that logs
  every lifted event to stderr.

## Project layout

```
├── Makefile                  # build, test, install targets
├── src/
│   ├── noteofffix.c          # the transform (JACK client)
│   ├── noteofffix_test.c     # end-to-end self-test client
│   ├── midi_probe.c          # diagnostic: prints incoming MIDI events
│   └── midi_send.c           # diagnostic: sends a fixed test pattern
└── scripts/
    ├── noteofffix.sh         # idempotent start + wiring (used by autostart)
    ├── selftest.sh           # runner for 'make test'
    └── noteofffix.desktop.in # autostart template (@SCRIPT@ is substituted)
```

## Development notes

- All port-buffer access happens inside the JACK process callback, using the
  portable `jack_midi_event_*` API from `<jack/midiport.h>` (works on both
  PipeWire's JACK emulation and classic JACK 1.x). Under PipeWire, a MIDI
  port buffer is **not** a classic `jack_ringbuffer_t` — do not use the
  ringbuffer API on MIDI ports.
- Under PipeWire the client's *output* MIDI buffer **persists across cycles**
  and is committed to the graph every cycle. A well-behaved client must
  therefore call `jack_midi_clear_buffer()` on its output **every cycle**,
  even when it has nothing to send — otherwise the last event is re-sent
  forever. (The self-test caught exactly this bug.)
- PipeWire's `fix_midi_event` (on by default) rewrites *Note On* with velocity
  `0` into a Note Off with velocity `64`, but it does **not** touch Note Off
  events — which is why this transform is still required.

## License

MIT — see [LICENSE](LICENSE).
