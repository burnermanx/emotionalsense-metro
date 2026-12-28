/* net_msg.h -- what a received game packet may carry (CE-KR and BS-KR). The game indexes arrays with these bytes and never checks them. */
#ifndef METRO_NET_MSG_H
#define METRO_NET_MSG_H

#include <stddef.h>
#include <stdint.h>

#define NET_HELLO_LEN 15   /* the room's notice, sent through the matching */
#define NET_LEVEL_STRIDE 67u   /* bytes of one song in the game's table: +40 the level of NM, HD, MX for each key mode, +65 the mode of the RD, +66 its level */

enum { NET_OWNER = 0, NET_GUEST = 1 };   /* the sender's player index: the room's owner is 0 */

typedef struct {
    uint32_t list_count;   /* entries of the song list on screen (0: not built yet) */
    uint32_t song_count;   /* songs in the game's table */
    uint32_t mode_min;     /* lowest and highest key mode of the edition's rooms */
    uint32_t mode_max;
    const uint8_t *levels; /* the game's song table, song_count entries of NET_LEVEL_STRIDE; NULL: not checked */
} net_limits;

/* `mac` is the sender's address: messages 04/05 carry it and must not name another.
 * NULL when every message of the packet (channel u16, then messages) is acceptable, else why; *type: the message refused (-1: none). */
const char *metro_net_msg_check(const uint8_t *p, size_t n, int sender, const uint8_t mac[6], const net_limits *lim, int *type);
/* net_name in place of the profile's in what is sent: the hello data and the player info messages (04, 05). "" changes nothing. */
void metro_net_hello_name(uint8_t *opt, size_t n, const char *name);
void metro_net_msg_name(uint8_t *p, size_t n, const char *name);
const char *metro_net_hello_check(const uint8_t *opt, size_t n);

/* Response time, from the game's own clock exchange (channel 0: command 2 carries the asker's T, command 3 brings it back),
 * timed with the computer's clock. Nothing that is sent changes. Zero it for a new rival. */
typedef struct {
    struct { uint32_t t, at; int open; } ask[4];   /* the last ones sent */
    unsigned next;
    uint32_t ms, when;
    int have;
} net_rtt;

#define NET_RTT_STALE_MS 20000u
void metro_net_rtt_sent(net_rtt *r, const uint8_t *p, size_t n, uint32_t now);    /* every packet to the rival */
int  metro_net_rtt_got(net_rtt *r, const uint8_t *p, size_t n, uint32_t now);     /* every packet accepted from it; 1: measured */
int  metro_net_rtt_ms(const net_rtt *r, uint32_t now);                            /* -1: nothing measured in the last 20 s */

#endif
