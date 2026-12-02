/*
 * noteofffix - JACK MIDI passthrough that lifts Note Off velocity 0 -> 1.
 *
 * Some keyboards (e.g. CASIO PX-850) report a very slow key release as
 * Note Off velocity 0. Pianoteq treats an incoming 0 as "no data" and
 * substitutes a default (~64), so a soft release sounds medium-hard.
 * This client sits between the keyboard and the instrument and rewrites
 * exactly one case: Note Off (status 0x8n) with velocity 0 becomes 1
 * (the softest real value). Every other MIDI event passes through
 * untouched, in order, with its original timestamp.
 *
 * Buffer API note: under PipeWire's JACK layer, jack_port_get_buffer()
 * for a MIDI port does NOT return a classic jack_ringbuffer_t - it is a
 * custom event container. The portable way to read/write it (works on
 * both PipeWire and real JACK 1.x) is the jack_midi_event_* API from
 * <jack/midiport.h>. NOTE: jack_midi_event_t.size is size_t, so the
 * struct layout is {u32 time; pad; u64 size; ptr buffer} - do not use a
 * uint16_t size here.
 *
 * Build:  gcc -O2 -o noteofffix noteofffix.c $(pkg-config --cflags --libs jack)
 * Debug:  make noteofffix_debug   (logs every lifted event to stderr)
 */

#include <jack/jack.h>
#include <jack/midiport.h> /* jack_midi_event_t + jack_midi_event_* API */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>

#define CLIENT_NAME "noteofffix"

static jack_port_t *in_port  = NULL;
static jack_port_t *out_port = NULL;

#ifdef DEBUG
static long lifted_total = 0;
static long write_failures = 0;
#endif

/* Runs on the JACK/PipeWire real-time thread. */
static int process(jack_nframes_t nframes, void *arg)
{
    (void)arg;

    void *in_buf  = jack_port_get_buffer(in_port,  nframes);
    void *out_buf = jack_port_get_buffer(out_port, nframes);
    if (!in_buf || !out_buf)
        return 0;

    /* On PipeWire the output MIDI buffer persists across cycles and is
     * not reset by the server - start from a clean slate every cycle. */
    jack_midi_clear_buffer(out_buf);

    static unsigned char scratch[1024];

    for (uint32_t i = 0; ; i++) {
        jack_midi_event_t ev;
        if (jack_midi_event_get(&ev, in_buf, i) != 0)
            break;

        /* Note Off with velocity 0 -> lift to 1 (softest real value). */
        if (ev.size >= 3 && (ev.buffer[0] & 0xF0) == 0x80 && ev.buffer[2] == 0 &&
            ev.size <= sizeof(scratch)) {
            memcpy(scratch, ev.buffer, ev.size);
            scratch[2] = 1;
#ifdef DEBUG
            fprintf(stderr, "noteofffix: lifted Note Off ch%u note %u vel 0 -> 1 (total %ld)\n",
                    ev.buffer[0] & 0x0F, ev.buffer[1], ++lifted_total);
#endif
            if (jack_midi_event_write(out_buf, ev.time, scratch, ev.size) != 0) {
#ifdef DEBUG
                if (++write_failures <= 5)
                    fprintf(stderr, "noteofffix: WARNING: output write failed\n");
#endif
            }
        } else {
            /* Everything else passes through unchanged. */
            if (jack_midi_event_write(out_buf, ev.time, ev.buffer, ev.size) != 0) {
#ifdef DEBUG
                if (++write_failures <= 5)
                    fprintf(stderr, "noteofffix: WARNING: output write failed\n");
#endif
            }
        }
    }
    return 0;
}

static void on_shutdown(void *arg)
{
    (void)arg;
    fprintf(stderr, "noteofffix: JACK server shut down, exiting.\n");
    exit(0);
}

int main(void)
{
    jack_options_t options = JackNoStartServer;
    jack_status_t  status;
    jack_client_t *client;

    /* Retry until a JACK/PipeWire server is available (e.g. at login). */
    for (;;) {
        client = jack_client_open(CLIENT_NAME, options, &status, NULL);
        if (client)
            break;
        if (status & JackNameNotUnique) {
            fprintf(stderr, "noteofffix: another instance is already running.\n");
            return 1;
        }
        fprintf(stderr, "noteofffix: no JACK server yet (status=%d), retrying in 1s...\n", status);
        sleep(1);
    }

    in_port  = jack_port_register(client, "in",  JACK_DEFAULT_MIDI_TYPE, JackPortIsInput,  0);
    out_port = jack_port_register(client, "out", JACK_DEFAULT_MIDI_TYPE, JackPortIsOutput, 0);
    if (!in_port || !out_port) {
        fprintf(stderr, "noteofffix: failed to register MIDI ports.\n");
        return 1;
    }

    jack_set_process_callback(client, process, NULL);
    jack_on_shutdown(client, on_shutdown, NULL);
    jack_activate(client);

    fprintf(stderr, "noteofffix: ready (lifting Note Off velocity 0 -> 1).\n");
    for (;;)
        sleep(3600); /* the JACK callback does the real work */

    return 0;
}
