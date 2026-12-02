/*
 * midi_send - diagnostic: sends a fixed set of MIDI events on its output
 * port once per second, forever. Used to feed noteofffix manually.
 *
 * Build: gcc -O2 -o midi_send midi_send.c $(pkg-config --cflags --libs jack)
 */

#include <jack/jack.h>
#include <jack/midiport.h> /* jack_midi_event_* API */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <unistd.h>

static jack_port_t *out_port = NULL;
static long cycle_count = 0;

/* one per second: NoteOff vel 0 (the case under test), NoteOn, CC */
static const unsigned char m1[] = {0x80, 60,   0};
static const unsigned char m2[] = {0x90, 60, 100};
static const unsigned char m3[] = {0xB0, 64,   7};

static int process(jack_nframes_t nframes, void *arg)
{
    (void)arg;
    if (!out_port)
        return 0;

    cycle_count++;

    /* The output buffer persists across cycles and is committed to the
     * server every cycle - clear it unconditionally, otherwise the last
     * batch would be re-sent every cycle instead of once per second. */
    void *out_buf = jack_port_get_buffer(out_port, nframes);
    if (!out_buf)
        return 0;
    jack_midi_clear_buffer(out_buf);

    /* ~48000 Hz / 128 frames per cycle = 375 cycles/s -> send every 375 */
    if (cycle_count % 375 == 1) {
        jack_midi_event_write(out_buf, 0, m1, sizeof(m1));
        jack_midi_event_write(out_buf, 0, m2, sizeof(m2));
        jack_midi_event_write(out_buf, 0, m3, sizeof(m3));
    }
    return 0;
}

int main(void)
{
    jack_client_t *client = jack_client_open("midi_send", JackNoStartServer, NULL, NULL);
    if (!client) {
        fprintf(stderr, "send: cannot open JACK client (is PipeWire running?)\n");
        return 2;
    }

    out_port = jack_port_register(client, "out", JACK_DEFAULT_MIDI_TYPE, JackPortIsOutput, 0);
    if (!out_port) {
        fprintf(stderr, "send: port registration failed\n");
        return 2;
    }

    jack_set_process_callback(client, process, NULL);
    jack_activate(client);
    printf("midi_send: sending on %s every ~1 s (Ctrl-C to stop)\n", jack_port_name(out_port));

    for (;;)
        sleep(3600);
    return 0;
}
