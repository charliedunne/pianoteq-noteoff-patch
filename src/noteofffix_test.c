/*
 * noteofffix_test - verifies noteofffix end-to-end.
 *
 * Sends known MIDI events into noteofffix:in and checks what comes back
 * out of noteofffix:out. Exits 0 if the transform behaves as expected.
 * Run while noteofffix is running, and BEFORE wiring it into the real
 * CASIO->Pianoteq chain (so live playing cannot interfere).
 *
 * All port-buffer access happens inside the process callback (the only
 * place PipeWire's JACK layer guarantees it is valid). Test messages are
 * queued before activation and sent one per cycle by the callback.
 *
 * Build: gcc -O2 -o noteofffix_test noteofffix_test.c $(pkg-config --cflags --libs jack)
 */

#include <jack/jack.h>
#include <jack/midiport.h> /* jack_midi_event_t + jack_midi_event_* API */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>

#define MAX_MIDI_MSG 16
#define MAX_CAPTURED 64
#define N_PENDING_MAX 16

static jack_port_t *tx_port = NULL; /* our output -> noteofffix:in */
static jack_port_t *rx_port = NULL; /* noteofffix:out -> our input */

/* messages queued by main() before activation; consumed one per cycle */
static const unsigned char *pending[N_PENDING_MAX];
static size_t               pending_len[N_PENDING_MAX];
static int                  n_pending  = 0;   /* set once, before activate */
static volatile int         next_send  = 0;   /* advanced by the callback  */

/* messages received in the process callback */
static unsigned char captured[MAX_CAPTURED][MAX_MIDI_MSG];
static size_t        captured_len[MAX_CAPTURED];
static volatile int  n_captured = 0;

static int process(jack_nframes_t nframes, void *arg)
{
    (void)arg;
    if (!tx_port || !rx_port)
        return 0;

    void *in_buf  = jack_port_get_buffer(rx_port, nframes);
    void *out_buf = jack_port_get_buffer(tx_port, nframes);
    if (!in_buf || !out_buf)
        return 0;

    /* capture everything that arrived from noteofffix:out */
    for (uint32_t i = 0; ; i++) {
        jack_midi_event_t ev;
        if (jack_midi_event_get(&ev, in_buf, i) != 0)
            break;
        if (n_captured < MAX_CAPTURED && ev.size <= MAX_MIDI_MSG) {
            memcpy(captured[n_captured], ev.buffer, ev.size);
            captured_len[n_captured] = ev.size;
            n_captured++;
        }
    }

    /* The output buffer persists across cycles and is committed to the
     * server every cycle - clear it unconditionally, otherwise the last
     * message would be re-sent forever. */
    jack_midi_clear_buffer(out_buf);
    if (next_send < n_pending) {
        /* send one queued test message per cycle (time 0 is fine here) */
        jack_midi_event_write(out_buf, 0, pending[next_send], pending_len[next_send]);
        next_send++;
    }
    return 0;
}

static void print_msg(const unsigned char *m, size_t n)
{
    for (size_t i = 0; i < n; i++)
        printf(" %02X", m[i]);
    printf("\n");
}

int main(void)
{
    jack_client_t *client = jack_client_open("noteofffix_test", JackNoStartServer, NULL, NULL);
    if (!client) {
        fprintf(stderr, "test: cannot open JACK client (is PipeWire running?)\n");
        return 2;
    }

    tx_port = jack_port_register(client, "tx", JACK_DEFAULT_MIDI_TYPE, JackPortIsOutput, 0);
    rx_port = jack_port_register(client, "rx", JACK_DEFAULT_MIDI_TYPE, JackPortIsInput,  0);
    if (!tx_port || !rx_port) {
        fprintf(stderr, "test: port registration failed\n");
        return 2;
    }

    if (jack_connect(client, jack_port_name(tx_port), "noteofffix:in") != 0) {
        fprintf(stderr, "test: cannot connect to noteofffix:in - is noteofffix running?\n");
        return 2;
    }
    if (jack_connect(client, "noteofffix:out", jack_port_name(rx_port)) != 0) {
        fprintf(stderr, "test: cannot connect from noteofffix:out\n");
        return 2;
    }

    struct vec {
        const unsigned char *in;  size_t in_n;
        const unsigned char *out; size_t out_n;
        const char *label;
    };
    static const unsigned char v00[] = {0x80, 60,   0};
    static const unsigned char v01[] = {0x80, 60,   1};
    static const unsigned char v05[] = {0x80, 60,   5};
    static const unsigned char v7f[] = {0x80, 60, 127};
    static const unsigned char cc[]  = {0xB0, 0x40, 127};
    static const unsigned char no[]  = {0x90, 60, 100};
    static const unsigned char pc[]  = {0xC0,   5};

    struct vec vec[] = {
        { v00, 3, v01, 3, "NoteOff vel 0   (expect lift to 01)" },
        { v05, 3, v05, 3, "NoteOff vel 5   (expect unchanged)"  },
        { v7f, 3, v7f, 3, "NoteOff vel 127 (expect unchanged)"  },
        { cc,  3, cc,  3, "CC sustain on   (expect unchanged)"  },
        { no,  3, no,  3, "NoteOn vel 100  (expect unchanged)"  },
        { pc,  2, pc,  2, "ProgChange      (expect unchanged)"  },
    };
    const size_t nvec = sizeof(vec) / sizeof(vec[0]);

    for (size_t i = 0; i < nvec; i++) {
        pending[i] = vec[i].in;
        pending_len[i] = vec[i].in_n;
    }
    n_pending = (int)nvec;

    jack_set_process_callback(client, process, NULL);
    jack_activate(client);
    usleep(1000 * 1000); /* one message per cycle: all arrive within ms */

    printf("received %d message(s):\n", n_captured);
    int failures = 0;
    for (int i = 0; i < n_captured && i < (int)nvec; i++) {
        printf("  %-38s", vec[i].label);
        print_msg(captured[i], captured_len[i]);
        if (captured_len[i] != vec[i].out_n ||
            memcmp(captured[i], vec[i].out, vec[i].out_n) != 0) {
            printf("    ^^ MISMATCH (expected:");
            print_msg(vec[i].out, vec[i].out_n);
            failures++;
        }
    }
    if (n_captured != (int)nvec) {
        printf("FAIL: expected %zu messages, got %d\n", nvec, n_captured);
        failures++;
    }

    jack_client_close(client);
    if (failures == 0) {
        printf("\nPASS: noteofffix behaves as expected.\n");
        return 0;
    }
    printf("\nFAIL: %d mismatch(es)\n", failures);
    return 1;
}
