/*
 * midi_probe - diagnostic: dumps every MIDI event arriving on its input port.
 *
 * Usage: run it, then link a source to "midi_probe:in", e.g.
 *     pw-link -i "midi_probe:in" "noteofffix:out"   (check syntax with pw-link --help)
 * and watch the output. This shows exactly what an instrument downstream
 * would receive. Ctrl-C to stop.
 *
 * Build: gcc -O2 -o midi_probe midi_probe.c $(pkg-config --cflags --libs jack)
 */

#include <jack/jack.h>
#include <jack/midiport.h> /* jack_midi_event_t + jack_midi_event_* API */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <signal.h>

static jack_port_t *in_port = NULL;

static const char *status_name(uint8_t s)
{
    switch (s & 0xF0) {
    case 0x80: return "NoteOff";
    case 0x90: return "NoteOn ";
    case 0xA0: return "PolyAT ";
    case 0xB0: return "CC     ";
    case 0xC0: return "ProgChg";
    case 0xD0: return "ChanPrs";
    case 0xE0: return "PitchBn";
    default:   return "?      ";
    }
}

static int process(jack_nframes_t nframes, void *arg)
{
    (void)arg;
    if (!in_port)
        return 0;

    void *in_buf = jack_port_get_buffer(in_port, nframes);
    if (!in_buf)
        return 0;

    for (uint32_t i = 0; ; i++) {
        jack_midi_event_t ev;
        if (jack_midi_event_get(&ev, in_buf, i) != 0)
            break;

        printf("t=%-5u ", ev.time);
        for (size_t b = 0; b < ev.size && b < 32; b++)
            printf("%02X%s", ev.buffer[b], b + 1 < ev.size ? " " : "");
        if (ev.size > 32)
            printf("...(%zu bytes)", ev.size);
        if (ev.size >= 1)
            printf("   %s ch%u", status_name(ev.buffer[0]), ev.buffer[0] & 0x0F);
        if (ev.size >= 3 && ((ev.buffer[0] & 0xF0) == 0x80 || (ev.buffer[0] & 0xF0) == 0x90))
            printf(" note=%u vel=%u", ev.buffer[1], ev.buffer[2]);
        printf("\n");
    }
    fflush(stdout);
    return 0;
}

static void on_sigint(int sig)
{
    (void)sig;
    _exit(0);
}

int main(void)
{
    signal(SIGINT, on_sigint);

    jack_client_t *client = jack_client_open("midi_probe", JackNoStartServer, NULL, NULL);
    if (!client) {
        fprintf(stderr, "probe: cannot open JACK client (is PipeWire running?)\n");
        return 2;
    }

    in_port = jack_port_register(client, "in", JACK_DEFAULT_MIDI_TYPE, JackPortIsInput, 0);
    if (!in_port) {
        fprintf(stderr, "probe: port registration failed\n");
        return 2;
    }

    jack_set_process_callback(client, process, NULL);
    jack_activate(client);
    printf("midi_probe: listening on %s (Ctrl-C to stop)\n", jack_port_name(in_port));
    fflush(stdout);

    for (;;)
        sleep(3600);
    return 0;
}
