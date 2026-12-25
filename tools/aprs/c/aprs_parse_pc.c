/* The firmware's APRS parser (src/services/aprs_parse.c) on the PC: one frame as hex per line on stdin, one result
   line each: "call|lat_e6|lon_e6|symbol|text" or "-" (not kept). Run by tools/aprs/aprs_parse_check.py.
   With -m: the messages (aprs_parse_message()), "from|to|kind|id|text" (kind 0 text, 1 ack, 2 rej) or "-". */
#include <stdio.h>
#include <string.h>

#include "aprs_parse.h"

int main(int argc, char **argv)
{
    int messages = (argc > 1) && !strcmp(argv[1], "-m");

    char line[2048];

    while (fgets(line, sizeof(line), stdin)) {
        uint8_t frame[1024];
        int n = 0;
        unsigned v;

        for (char *p = line; (sscanf(p, "%2x", &v) == 1) && (n < (int)sizeof(frame)); p += 2) {
            frame[n++] = (uint8_t)v;
        }
        if (messages) {
            aprs_message_t m;

            if (aprs_parse_message(frame, n, &m)) {
                printf("%s|%s|%d|%s|%s\n", m.from, m.to, m.kind, m.id, m.text);
            } else {
                printf("-\n");
            }
            fflush(stdout);
            continue;
        }
        aprs_packet_t a;

        if (aprs_parse(frame, n, &a)) {
            printf("%s|%d|%d|%c%c|%s\n", a.call, a.has_position ? (int)a.lat_e6 : 0, a.has_position ? (int)a.lon_e6 : 0,
                   a.symbol[0] ? a.symbol[0] : '.', a.symbol[1] ? a.symbol[1] : '.', a.text);
        } else {
            printf("-\n");
        }
        fflush(stdout);
    }
    return 0;
}
