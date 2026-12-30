/* The packet reader of the network mode: pure, no side effects. Sizes, directions and ranges come from the CE-KR code's readers,
 * the same in the BS-KR but for the key mode (docs/diagnostics.md): a field the game uses as an index, a count or a string is refused outside its range. */
#include "net_msg.h"

#include <string.h>

enum { BOTH, OWNER, GUEST };
enum { P_NONE, P_SENDER, P_OTHER, P_EITHER, P_WINNER };   /* byte 2: not a player, the sender, always 1, 0..1, 0..2 */

static const struct { uint8_t size, from, player; } k_msg[] = {
    [0x01] = { 4, BOTH, P_SENDER },   [0x02] = { 4, OWNER, P_OTHER },   [0x03] = { 2, BOTH, P_NONE },
    [0x04] = { 56, GUEST, P_SENDER }, [0x05] = { 56, OWNER, P_SENDER }, [0x06] = { 12, OWNER, P_NONE },
    [0x07] = { 10, BOTH, P_SENDER },  [0x08] = { 4, GUEST, P_SENDER },  [0x09] = { 4, OWNER, P_OTHER },
    [0x0A] = { 4, BOTH, P_EITHER },   [0x0B] = { 4, BOTH, P_EITHER },   [0x0C] = { 12, OWNER, P_NONE },
    [0x0D] = { 4, GUEST, P_SENDER },  [0x0E] = { 8, OWNER, P_NONE },    [0x0F] = { 8, BOTH, P_SENDER },
    [0x10] = { 8, BOTH, P_SENDER },   [0x11] = { 4, BOTH, P_SENDER },   [0x12] = { 4, BOTH, P_EITHER },
    [0x13] = { 4, BOTH, P_SENDER },   [0x14] = { 4, BOTH, P_WINNER },   [0x15] = { 4, BOTH, P_WINNER },
    [0x16] = { 20, GUEST, P_SENDER }, [0x17] = { 20, OWNER, P_SENDER }, [0x18] = { 4, GUEST, P_SENDER },
    [0x19] = { 4, OWNER, P_SENDER },
};

static uint32_t u32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

#define ICONS 30u   /* texture ids of the rival's icon, 1 to 30, in both editions */

/* a name of at most `max` bytes with its end, all of them in the game's font: it indexes the glyphs with a signed byte */
static int name_ok(const uint8_t *s, size_t max) {
    for (size_t i = 0; i < max; i++) {
        if (!s[i]) return 1;
        if (s[i] < 0x20 || s[i] > 0x7E) return 0;
    }
    return 0;
}

/* the game's own reading of a chart's level: 0 is no chart */
static int has_chart(const uint8_t *levels, uint32_t song, uint32_t mode, uint32_t col) {
    const uint8_t *e = levels + song * NET_LEVEL_STRIDE;
    return col < 3 ? e[40 + 3 * mode + col] : e[65] == mode && e[66];
}

/* one message whose size is already known to fit */
static const char *fields(const uint8_t *m, int type, const uint8_t *mac, const net_limits *lim) {
    switch (type) {
    case 0x04: case 0x05:
        if (memcmp(m + 4, mac, 6)) return "not the sender's address";   /* info: MAC, port, then the name */
        if (!name_ok(m + 12, 12)) return "bad name";
        if (m[47] > 8) return "info 43 out of range";
        if (m[45] > ICONS) return "info 41 out of range";
        break;
    case 0x06:
        if (u32(m + 4) >= lim->list_count) return "song list cursor out of range";
        if (m[8] > 3) return "column out of range";
        if (m[9] < lim->mode_min || m[9] > lim->mode_max) return "mode out of range";
        break;
    case 0x0C:
        if (m[2] < lim->mode_min || m[2] > lim->mode_max) return "mode out of range";
        if (m[3] > 3) return "pattern out of range";
        if (m[4] >= lim->song_count) return "song out of range";
        if (lim->levels && !has_chart(lim->levels, m[4], m[2], m[3])) return "no such chart";
        break;
    /* the game takes max(0, 2500 - rtt/2 - v): a slow owner sends more than 2500; only a huge v overflows */
    case 0x0E: if (u32(m + 4) > 60000) return "elapsed time out of range"; break;
    case 0x12: if (m[3] > 10) return "goal out of range"; break;
    }
    return NULL;
}

const char *metro_net_msg_check(const uint8_t *p, size_t n, int sender, const uint8_t mac[6], const net_limits *lim, int *type) {
    *type = -1;
    if (n < 4) return "too short";
    if (!p[0] && !p[1]) {   /* channel 0, control and clock: one command (u32) and one or two u32 */
        if (n < 6) return "bad size";
        uint32_t cmd = u32(p + 2);
        if (cmd > 3) return "unknown command";
        return n - 2 == (cmd == 3 ? 12u : 8u) ? NULL : "bad size";
    }
    for (size_t at = 2; at < n; ) {
        if (n - at < 2) return "leftover byte";
        int t = p[at] | p[at + 1] << 8;
        *type = t;
        if (t >= (int)(sizeof k_msg / sizeof *k_msg) || !k_msg[t].size) return "unknown type";
        if (n - at < k_msg[t].size) return "truncated";
        const uint8_t *m = p + at;
        if (k_msg[t].from != BOTH && k_msg[t].from != (sender == NET_OWNER ? OWNER : GUEST)) return "wrong direction";
        switch (k_msg[t].player) {
        case P_SENDER: if (m[2] != sender) return "wrong player"; break;
        case P_OTHER:  if (m[2] != 1) return "wrong player"; break;
        case P_EITHER: if (m[2] > 1) return "wrong player"; break;
        case P_WINNER: if (m[2] > 2) return "winner out of range"; break;
        }
        const char *why = fields(m, t, mac, lim);
        if (why) return why;
        at += k_msg[t].size;
    }
    *type = -1;
    return NULL;
}

const char *metro_net_hello_check(const uint8_t *opt, size_t n) {
    if (n != NET_HELLO_LEN) return "bad size";
    /* a name of 11 letters fills its field and ends in the bytes after it; the game copies it with strcpy, so a zero must be inside */
    if (!memchr(opt, 0, n)) return "name without end";
    for (size_t i = 0; i < 11 && opt[i]; i++)
        if (opt[i] < 0x20 || opt[i] > 0x7E) return "bad name";
    return NULL;
}

/* the name, to its end, with zeros in the rest of the field */
static void put_name(uint8_t *field, size_t size, const char *name) {
    memset(field, 0, size);
    for (size_t i = 0; i < size && name[i]; i++) field[i] = (uint8_t)name[i];
}

void metro_net_hello_name(uint8_t *opt, size_t n, const char *name) {
    if (*name && n == NET_HELLO_LEN) put_name(opt, 11, name);
}

void metro_net_msg_name(uint8_t *p, size_t n, const char *name) {
    if (!*name || n < 4 || (!p[0] && !p[1])) return;   /* channel 0 carries no name */
    for (size_t at = 2; n - at >= 2;) {
        const int t = p[at] | p[at + 1] << 8;
        if (t >= (int)(sizeof k_msg / sizeof *k_msg) || !k_msg[t].size || n - at < k_msg[t].size) return;
        if (t == 0x04 || t == 0x05) put_name(p + at + 12, 12, name);   /* the profile's: 11 and the end */
        at += k_msg[t].size;
    }
}

/* T of a clock message of this command; 0: not one */
static int clock_t_of(const uint8_t *p, size_t n, uint32_t cmd, uint32_t *t) {
    if (n != (cmd == 3 ? 14u : 10u) || p[0] || p[1] || u32(p + 2) != cmd) return 0;
    *t = u32(p + 6);
    return 1;
}

void metro_net_rtt_sent(net_rtt *r, const uint8_t *p, size_t n, uint32_t now) {
    uint32_t t;
    if (!clock_t_of(p, n, 2, &t)) return;
    const unsigned i = r->next++ % 4u;
    r->ask[i].t = t;
    r->ask[i].at = now;
    r->ask[i].open = 1;
}

int metro_net_rtt_got(net_rtt *r, const uint8_t *p, size_t n, uint32_t now) {
    uint32_t t;
    if (!clock_t_of(p, n, 3, &t)) return 0;
    for (int i = 0; i < 4; i++)
        if (r->ask[i].open && r->ask[i].t == t) {
            r->ask[i].open = 0;
            r->ms = now - r->ask[i].at;
            r->when = now;
            r->have = 1;
            return 1;
        }
    return 0;
}

int metro_net_rtt_ms(const net_rtt *r, uint32_t now) {
    return r->have && now - r->when <= NET_RTT_STALE_MS ? (int)r->ms : -1;
}
