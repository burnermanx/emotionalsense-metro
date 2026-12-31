/* libFuzzer targets for what the network mode reads from others. One target per build, chosen by FUZZ_PACOTE, FUZZ_SESSAO, FUZZ_LISTA or
 * FUZZ_ADHOC
 * (CMake: -DMETRO_FUZZ=ON, clang). No socket, a made-up clock. The headers are filled in most of the time: without that the fuzzer
 * stops at the magic, the size and the key. */
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct { const uint8_t *p; size_t n; } in_t;

static unsigned u8(in_t *in) {
    if (!in->n) return 0;
    in->n--;
    return *in->p++;
}
static unsigned u16(in_t *in) { const unsigned a = u8(in); return a | u8(in) << 8; }
static uint32_t u32(in_t *in) { const uint32_t a = u16(in); return a | (uint32_t)u16(in) << 16; }

static const uint8_t *take(in_t *in, size_t *n) {
    if (*n > in->n) *n = in->n;
    const uint8_t *p = in->p;
    in->p += *n;
    in->n -= *n;
    return p;
}

/* a heap copy of exactly n bytes, so that reading one more is seen */
static uint8_t *exact(const void *p, size_t n) {
    uint8_t *q = malloc(n ? n : 1);
    if (n) memcpy(q, p, n);
    return q;
}

#define EDITION 1

#if defined(FUZZ_PACOTE) || defined(FUZZ_SESSAO)
#include "../game/net_link.h"
#include "../game/net_msg.h"

/* magic, version, edition and length; kind stays */
static void mtrn_fix(uint8_t *p, size_t n) {
    if (n < NET_HEADER) return;
    memcpy(p, "MTRN", 4);
    p[4] = NET_VERSION;
    p[5] = EDITION;
    p[7] = (uint8_t)(n - NET_HEADER);
    p[8] = (uint8_t)((n - NET_HEADER) >> 8);
}
#endif

#ifdef FUZZ_PACOTE
#include "../game/net_fair.h"
#include "../game/net_lane.h"
#include "../game/net_rel.h"

static net_rel g_rel;
static net_live g_live;
static net_fair g_fair;
static net_lane_mine g_mine;
static net_lane_his g_his;
static net_rtt g_rtt;

/* what net_adhoc.c's from_pair does with a game packet, in its order, then what hands it to the game */
static void pdp(const net_msg *m, in_t *in, uint32_t now) {
    const unsigned how = u8(in);
    const uint16_t seq = (uint16_t)(m->data[0] | m->data[1] << 8);
    const int len = m->len - NET_PDP_HEAD, room = how & 1, sender = how >> 1 & 1;
    const uint8_t *game = m->data + NET_PDP_HEAD;
    if (m->kind == NL_PDP && metro_net_rel_presence(game, len) ? !room : !metro_net_rel_take(&g_rel, m->kind == NL_PDPR, seq, room)) return;
    if (m->kind == NL_PDP && metro_net_live_late(&g_live, m->data + 2, len + 4)) return;
    const uint32_t list = u16(in), songs = u8(in), min = u8(in) & 1u, max = min + 4u;
    uint8_t *levels = malloc(songs ? songs * NET_LEVEL_STRIDE : 1u);
    for (uint32_t i = 0, fill = u8(in); i < songs * NET_LEVEL_STRIDE; i++) levels[i] = (uint8_t)(fill & (1u << (i % 8u)));
    const net_limits lim = { list, songs, min, max, levels };
    const uint8_t mac[6] = { 2, 1, 1, 1, 1, 1 };
    uint8_t *seen = exact(game, (size_t)len);
    int type;
    const int good = !metro_net_msg_check(seen, (size_t)len, sender, mac, &lim, &type);
    free(seen);
    if (good) metro_net_live_note(&g_live, m->data + 2, len + 4, how >> 2 & 1, now);
    if (good && len >= 4 && (game[0] | game[1]) && game[2] == 0x0C && !game[3]) {
        memset(&g_fair, 0, sizeof g_fair);
        memset(&g_mine, 0, sizeof g_mine);
        memset(&g_his, 0, sizeof g_his);
    }
    if (len >= 4 && (game[0] | game[1]) && game[2] == 0x1A && !game[3]) {
        (void)metro_net_fair_hear(&g_fair, m->data + 2, len + 4, sender, now);
        free(levels);
        return;
    }
    if (len >= 4 && (game[0] | game[1]) && game[2] == 0x1B && !game[3]) {
        const uint32_t tick = u32(in);
        if (metro_net_lane_hear(&g_his, m->data + 2, len + 4, sender, tick, now / 16u)) {
            char text[12];
            metro_net_lane_text(g_his.grade, text);
            (void)metro_net_lane_time(&g_his, (int32_t)tick, u16(in));
        }
        free(levels);
        return;
    }
    uint8_t *q = malloc(NET_DATA_MAX);   /* the queue entry */
    memcpy(q, game, (size_t)len);
    uint8_t *head = exact(q, (size_t)len);
    (void)metro_net_rtt_got(&g_rtt, head, (size_t)len, now);
    metro_net_rtt_sent(&g_rtt, head, (size_t)len, now);   /* and as if it were ours: what we send */
    metro_net_msg_name(head, (size_t)len, "NAME");
    free(head);
    free(levels);
    free(q);
}

/* our side of the same structures, so that what he sends meets something */
static void ours(in_t *in, uint32_t now) {
    static const uint8_t head[7] = { 0, 0, 0, 0, 1, 0, 0 };
    (void)metro_net_rtt_ms(&g_rtt, now);
    switch (u8(in) % 6) {
    case 0: {
        size_t n = u8(in) % (NREL_DATA + 2);
        const uint8_t *d = take(in, &n);
        uint16_t seq = metro_net_rel_loose(&g_rel);
        uint8_t *q = exact(d, n);
        (void)metro_net_rel_guaranteed(q, (int)n);
        free(q);
        (void)metro_net_rel_push(&g_rel, d, (int)n, now, &seq);
        break;
    }
    case 1: {
        const int due = metro_net_rel_due(&g_rel, now);
        for (int i = 0; i < due; i++) {
            uint16_t seq;
            int len;
            const uint8_t *p = metro_net_rel_pending(&g_rel, i, &seq, &len);
            free(exact(p, (size_t)len));
        }
        uint16_t expected;
        (void)metro_net_rel_ack_due(&g_rel, &expected);
        break;
    }
    case 2: {
        uint8_t out[2][NLIVE_LEN];
        (void)metro_net_live_make(&g_live, u32(in), u32(in), now, out);
        break;
    }
    case 3: {
        uint32_t goal[NFAIR_GOALS];
        for (int i = 0; i < NFAIR_GOALS; i++) goal[i] = u8(in) * 8u;
        const int k = metro_net_fair_claim(&g_fair, u16(in), goal, u32(in));
        const int pass = metro_net_fair_pass(&g_fair, u32(in), now);
        uint8_t out[NFAIR_LEN];
        if (k >= 0) { metro_net_fair_make(head, k, g_fair.mine[k], out); (void)metro_net_fair_won(&g_fair, k, 0); }
        if (pass >= 0) (void)metro_net_fair_won(&g_fair, pass, 1);
        break;
    }
    case 4: {
        const uint32_t i = u16(in);
        metro_net_lane_mine(&g_mine, i, (uint8_t)u8(in), (uint8_t)u8(in), u8(in) & 1);
        break;
    }
    default: {
        uint8_t out[NLANE_MAX];
        (void)metro_net_lane_make(&g_mine, head, u32(in), (uint16_t)u16(in), (uint8_t)u8(in), now, now / 16u, out);
        break;
    }
    }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    in_t in = { data, size };
    uint32_t now = 1000;
    memset(&g_rel, 0, sizeof g_rel);
    metro_net_rel_reset(&g_rel);
    memset(&g_live, 0, sizeof g_live);
    memset(&g_fair, 0, sizeof g_fair);
    memset(&g_mine, 0, sizeof g_mine);
    memset(&g_his, 0, sizeof g_his);
    memset(&g_rtt, 0, sizeof g_rtt);
    for (int ops = 0; in.n && ops < 256; ops++) {
        const unsigned how = u8(&in);
        now += u8(&in) * 4u;
        if ((how & 3) == 3) { ours(&in, now); continue; }
        uint8_t buf[NET_PKT_MAX + 8];
        size_t n = u8(&in), at = 0;
        if (how & 3) {   /* a header of ours in front of the input's payload */
            memset(buf, 0, NET_HEADER);
            buf[6] = (uint8_t)(how >> 4);
            memcpy(buf + 9, "\2\1\1\1\1\1", 6);
            at = NET_HEADER;
        }
        if (n > sizeof buf - at) n = sizeof buf - at;
        const uint8_t *src = take(&in, &n);
        if (n) memcpy(buf + at, src, n);
        n += at;
        if (at) mtrn_fix(buf, n);
        uint8_t *p = exact(buf, n);
        net_msg m;
        (void)metro_net_other_version(p, n, EDITION);
        if (metro_net_parse(p, n, EDITION, &m)) {
            if (m.kind == NL_HELLO && !metro_net_hello_check(m.data + 1, m.len - 1u)) {
                uint8_t *opt = exact(m.data + 1, m.len - 1u);
                metro_net_hello_name(opt, m.len - 1u, "NAME");
                free(opt);
            }
            uint8_t out[NET_PKT_MAX];
            (void)metro_net_build(out, EDITION, m.kind, m.mac, m.secret, m.data, m.len);
            if (m.kind == NL_PDP || m.kind == NL_PDPR) pdp(&m, &in, now);
            else if (m.kind == NL_ACK) metro_net_rel_ack(&g_rel, (uint16_t)(m.data[0] | m.data[1] << 8), now);
        }
        free(p);
    }
    return 0;
}
#endif

#ifdef FUZZ_SESSAO
/* net_link.c itself, its sockets and its random numbers replaced */
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdio.h>
#include <sys/socket.h>

#include "../game/net_servers.h"

static const uint8_t *g_dgram;
static size_t g_dgram_n;
static int g_dgram_fd;
static struct sockaddr_in g_dgram_from;
static unsigned g_random;
static uint8_t g_sink[2048];

static long fake_recvfrom(int fd, void *buf, size_t cap, struct sockaddr *a, socklen_t *al) {
    if (!g_dgram || fd != g_dgram_fd) { errno = EAGAIN; return -1; }
    const size_t n = g_dgram_n < cap ? g_dgram_n : cap;
    memcpy(buf, g_dgram, n);
    if (a) { memcpy(a, &g_dgram_from, sizeof g_dgram_from); *al = sizeof g_dgram_from; }
    g_dgram = NULL;
    return (long)n;
}
static long fake_sendto(const void *p, size_t n) {
    if (n > sizeof g_sink) abort();
    memcpy(g_sink, p, n);
    return (long)n;
}

#define recvfrom(fd, buf, cap, flags, a, al) fake_recvfrom(fd, buf, cap, a, al)
#define sendto(fd, p, n, flags, a, al) fake_sendto(p, n)
#undef fopen
#undef fread
#undef fclose
#define fopen(path, mode) stdin
#define fread(p, size, n, f) (memset((p), (int)++g_random, (size) * (n)), (size_t)(n))
#define fclose(f) 0
#include "../game/net_link.c"
#undef recvfrom
#undef sendto

#define SERVERS 3
static metro_server_list g_list;

static void reset(void) {
    g_data = 100;   /* never used: recvfrom and sendto are ours */
    g_find = BAD_SOCK;
    g_edition = EDITION;
    memcpy(g_mac, "\2\2\2\2\2\2", 6);
    memset(g_if, 0, sizeof g_if);
    g_if[0].ip = 0x0A000001u;
    g_if[0].mask = 0xFFFFFF00u;
    g_ifs = 0;
    g_port = NET_DATA_FIRST;
    g_turn = 0;
    memset(&g_srv, 0, sizeof g_srv);
    memset(&g_far, 0, sizeof g_far);
    memset(g_race, 0, sizeof g_race);
    memset(&g_srv_at, 0, sizeof g_srv_at);
    memset(&g_far_at, 0, sizeof g_far_at);
    memset(&g_home, 0, sizeof g_home);
    memset(g_set, 0, sizeof g_set);
    g_online = g_full = g_private = 0;
    g_nset = g_nrace = g_far_on = g_won = g_won_index = g_up = 0;
    memset(g_find_code, 0, sizeof g_find_code);
    g_now = g_far_num = g_due_meet = g_raced_at = g_won_ms = g_next_num = 0;
    memset(g_entry, 0, sizeof g_entry);
    g_nentry = g_moving = 0;
    g_ticket_until = g_move_until = 0;
    memset(g_ticket, 0, sizeof g_ticket);
    g_blocks = NULL;
    g_dgram = NULL;
    g_random = 0;
}

static net_addr server_at(unsigned i) {
    const net_addr a = { 0x01010101u + i % SERVERS, 5000 };
    return a;
}

/* every message the link has: read it all, as the caller would */
static void drain(void) {
    for (int k = 0; k < 40; k++) {
        net_msg m;
        net_addr from;
        uint8_t pkt[NET_PKT_MAX + 1];
        const char *why;
        const int r = metro_net_link_recv(&m, &from, pkt, &why);
        if (!r) return;
        if (r != 1) continue;
        free(exact(m.mac, 6));
        free(exact(m.secret, NET_SECRET));
        free(exact(m.data, m.len));
        if (m.kind == NL_HELLO) (void)metro_net_hello_check(m.data + 1, m.len - 1u);
    }
}

static void deliver(const uint8_t *p, size_t n, net_addr from, int fd) {
    uint8_t *q = exact(p, n);
    g_dgram = q;
    g_dgram_n = n;
    g_dgram_fd = fd;
    memset(&g_dgram_from, 0, sizeof g_dgram_from);
    g_dgram_from.sin_family = AF_INET;
    g_dgram_from.sin_addr.s_addr = htonl(from.ip);
    g_dgram_from.sin_port = htons(from.port);
    drain();
    g_dgram = NULL;
    free(q);
}

static net_mtrs *session_of(net_addr from) {
    if (g_nrace) {
        for (int i = 0; i < g_nrace; i++)
            if (same_at(from, g_set[i])) return &g_race[i];
        return &g_race[0];
    }
    return g_far_on && same_at(from, g_far_at) ? &g_far : &g_srv;
}

/* a packet from a server: mark, size and (flags) the key, the STATE's number, our room's id and the notices inside */
static void from_server(in_t *in) {
    static const uint8_t kinds[] = { 0x81, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x10 };
    const unsigned src = u8(in), flags = u8(in), k = u8(in);
    size_t len = u16(in) % (MTRS_PKT_MAX - MTRS_HEADER + 8);
    const uint8_t *body = take(in, &len);
    uint8_t p[MTRS_PKT_MAX + 16], *b = p + MTRS_HEADER;
    net_addr from = server_at(src);
    if (src & 0x80) from = g_far_on && (src & 0x40) ? g_far_at : g_srv_at;
    const net_mtrs *s = session_of(from);
    memcpy(p, "MTRS", 4);
    p[4] = 1;
    p[5] = k < sizeof kinds ? kinds[k] : (uint8_t)k;
    p[6] = (uint8_t)len;
    p[7] = (uint8_t)(len >> 8);
    memcpy(p + 8, s->status == MTRS_CONNECTING ? s->nonce : s->token, MTRS_KEY);
    if (p[5] == 0x83) memset(p + 8, 0, MTRS_KEY);
    if (len) memcpy(b, body, len);
    if (p[5] == 0x85 && len >= 16) {
        if (flags & 1) { b[0] = (uint8_t)(s->number + 1); b[1] = (uint8_t)((s->number + 1) >> 8); }
        if (flags & 2) {
            const mtrs_room *r = &s->room[0];
            for (int i = 0; i < MTRS_ROOMS; i++)
                if (s->room[i].num && s->room[i].num == s->want_room) r = &s->room[i];
            memcpy(b + 6, r->id, 8);
        }
        if ((flags & 4) && len > 16u + b[14]) mtrn_fix(b + 16 + b[14], len - 16u - b[14]);
    } else if (p[5] == 0x84 && len >= 4 && (flags & 4)) {
        size_t at = 4;
        for (int i = 0; i < b[3] && len - at >= 15 && len - at - 15 >= b[at + 14]; i++) {
            mtrn_fix(b + at + 15, b[at + 14]);
            at += 15u + b[at + 14];
        }
    } else if (p[5] == 0x10 && (flags & 4)) mtrn_fix(b, len);
    size_t n = MTRS_HEADER + len;
    if (flags & 8) p[8] ^= 1;          /* a wrong key */
    if ((flags & 16) && n > 4) n -= 1 + (flags >> 5);   /* cut */
    net_mtrs copy = *s;   /* the reader alone, on a buffer of the exact size */
    uint8_t *q = exact(p, n);
    const uint8_t *data;
    int dlen;
    if (metro_mtrs_input(&copy, q, n, g_now, &data, &dlen) == MTRS_IN_DATA || (p[5] == 0x87 && n == MTRS_HEADER + len)) free(exact(b, len));
    free(q);
    deliver(p, n, from, 100);
}

/* CHALLENGE and WELCOME to every session still connecting */
static void welcome(void) {
    for (int turn = 0; turn < 2; turn++)
        for (unsigned i = 0; i < SERVERS + 1; i++) {
            if (i == SERVERS && !g_far_on) continue;
            const net_addr from = i < SERVERS ? server_at(i) : g_far_at;
            const net_mtrs *s = session_of(from);
            if (s->status != MTRS_CONNECTING) continue;
            uint8_t p[MTRS_HEADER + MTRS_KEY] = { 'M', 'T', 'R', 'S', 1, 0, MTRS_KEY, 0 };
            p[5] = turn ? 0x82 : 0x81;
            memcpy(p + 8, s->nonce, MTRS_KEY);
            memset(p + MTRS_HEADER, 0x50 + (int)i, MTRS_KEY);
            deliver(p, sizeof p, from, 100);
        }
}

static net_addr target(in_t *in) {
    const unsigned how = u8(in);
    net_addr a = { 0, (uint16_t)(how >> 1) };
    if (how & 1) {
        const net_mtrs *s = &g_srv;
        a.ip = g_far_on && (how & 2) ? g_far_num : s->room[(how >> 2) % MTRS_ROOMS].num;
        a.port = 1;
    } else if (g_srv.slot && (how & 2)) a.port = g_srv.slot;
    return a;
}

static void online(unsigned how) {
    net_addr a[SERVERS];
    const int n = 1 + (int)(how % SERVERS);
    for (int i = 0; i < n; i++) a[i] = server_at((unsigned)i);
    (void)metro_net_link_online(a, n, g_now);
}

/* a notice of ours or a JOIN, with the header already right */
static void send_game(in_t *in, const net_addr *to, uint8_t kind) {
    static const uint8_t secret[NET_SECRET] = { 1 };
    size_t n = u8(in) % (NET_PDP_HEAD + NET_DATA_MAX + 1);
    const uint8_t *d = take(in, &n);
    uint8_t *q = exact(d, n);
    metro_net_link_send(to, kind, secret, q, (int)n);
    free(q);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    in_t in = { data, size };
    static int listed;
    if (!listed) {
        static const char json[] = "{\"format\":1,\"servers\":[],\"blocked\":[\"1.2.3.0/24\",\"9.9.9.9\"]}";
        listed = metro_servers_parse((const uint8_t *)json, sizeof json - 1, &g_list);
        if (!listed) abort();
    }
    reset();
    online(u8(&in));
    for (int ops = 0; in.n && ops < 200; ops++) {
        switch (u8(&in) % 16) {
        case 0: g_now += u8(&in) * 20u; metro_net_link_tick(g_now); drain(); break;
        case 1: case 2: case 3: from_server(&in); break;
        case 4: welcome(); break;
        case 5: send_game(&in, NULL, NL_HELLO); break;
        case 6: {
            const net_addr to = target(&in);
            const unsigned k = u8(&in);
            send_game(&in, &to, k & 1 ? NL_JOIN : (uint8_t)(k >> 1));
            (void)metro_net_link_alive(&to);
            break;
        }
        case 7: {
            char code[MTRS_CODE_MAX + 3];
            const unsigned how = u8(&in), n = how % sizeof code;
            for (unsigned i = 0; i < n; i++) code[i] = how & 0x80 ? (char)u8(&in) : "ABCDEF2345"[i % 10];
            code[n < sizeof code ? n : sizeof code - 1] = 0;
            metro_net_link_search(n ? code : NULL);
            break;
        }
        case 8: metro_net_link_leave(); break;
        case 9: { const net_addr a = target(&in); metro_net_link_drop(&a); break; }
        case 10: metro_net_link_private((int)u8(&in) & 1); break;
        case 11: {
            const unsigned how = u8(&in);
            if (how & 0x80) metro_net_link_offline(g_now);
            else online(how);
            break;
        }
        case 12: {
            net_addr e[SERVERS];
            for (int i = 0; i < SERVERS; i++) e[i] = server_at((unsigned)i);
            metro_net_link_entries(e, (int)(u8(&in) % (SERVERS + 1)));
            metro_net_link_blocks(u8(&in) & 1 ? &g_list : NULL);
            break;
        }
        case 13: {
            int n, total;
            uint32_t ms;
            (void)metro_net_link_winner(&n, &total, &ms);
            (void)metro_net_link_server();
            (void)metro_net_link_found();
            (void)strlen(metro_net_link_code());
            (void)metro_net_link_state();
            (void)metro_net_link_full();
            (void)metro_net_link_by_code();
            break;
        }
        case 14: {   /* a datagram of the local network, on either socket */
            const unsigned how = u8(&in);
            uint8_t buf[NET_PKT_MAX + 4];
            size_t n = u8(&in) % (sizeof buf + 1);
            const uint8_t *src = take(&in, &n);
            if (n) memcpy(buf, src, n);
            if (how & 1) mtrn_fix(buf, n);
            metro_net_link_offline(g_now);
            g_find = 101;
            g_ifs = 1;
            const net_addr from = { how & 2 ? 0x0A000002u : 0xC0A80002u, 47301 };
            deliver(buf, n, from, how & 4 ? 101 : 100);
            break;
        }
        default: {   /* time, up to the session's timeouts */
            const unsigned t = u8(&in);
            for (unsigned i = 0; i < t; i++) { g_now += 100; metro_net_link_tick(g_now); drain(); }
            break;
        }
        }
    }
    return 0;
}
#endif

#ifdef FUZZ_LISTA
#include "../game/net_mtrs.h"
#include "../game/net_servers.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    in_t in = { data, size };
    const unsigned flags = u8(&in);
    const uint32_t now = u32(&in);
    metro_server_list *l = malloc(sizeof *l);
    uint8_t *json = exact(in.p, in.n);
    const int ok = metro_servers_parse(json, in.n, l);
    metro_candidates c = { 0 };
    if (ok) {
        for (int i = 0; i < l->nservers; i++) {
            const net_addr a = { u32(&in) ^ (uint32_t)i, l->server[i].port };
            free(exact(l->server[i].host, strlen(l->server[i].host) + 1));
            metro_candidates_add(&c, a);
        }
    }
    free(json);
    /* the addresses a server sends us, and text ones */
    for (int k = 0; k < 64 && in.n; k++) {
        const unsigned how = u8(&in);
        net_addr a = { u32(&in), (uint16_t)u16(&in) };
        (void)metro_servers_usable(how & 1 ? l : NULL, a.ip, a.port, (int)(flags & 1));
        if (how & 2) metro_candidates_add(&c, a);
        if (how & 8) metro_candidates_failed(&c, a, now + how);
        if ((how & 16) && c.n) metro_candidates_failed(&c, c.c[how % (unsigned)c.n].a, now);
    }
    net_addr *out = malloc(METRO_SERVERS_MAX * sizeof *out);
    (void)metro_candidates_get(&c, now + (flags & 4 ? 70000u : 0u), out);
    free(out);
    size_t n = size;
    char *text = malloc(n + 1);
    if (n) memcpy(text, data, n);
    text[n] = 0;
    uint32_t ip;
    uint16_t port;
    (void)metro_mtrs_address(text, &ip, &port);
    (void)metro_mtrs_address(text + (n < 5 ? n : 5), &ip, &port);
    free(text);
    free(l);
    return 0;
}
#endif

#ifdef FUZZ_ADHOC
/* net_adhoc.c itself in the made-up world of test_net_adhoc.c: what the rival and strangers send goes through receive(), from_stranger()
 * and from_pair(), between what the game asks and the frame's tick */
#include "test_net_adhoc.c"

static uint8_t *g_in;   /* the packet on the wire, a heap copy of its exact size */
static size_t g_in_n;
static net_addr g_in_from;
int metro_net_link_recv(net_msg *o, net_addr *f, uint8_t p[NET_PKT_MAX + 1], const char **why) {
    static uint8_t *last;
    (void)p;
    *why = NULL;
    free(last);
    last = g_in;
    g_in = NULL;
    if (!last) return 0;
    *f = g_in_from;
    return metro_net_parse(last, g_in_n, NET_EDITION, o) ? 1 : -1;
}

#define GUEST_RAM 0x300000u   /* where the game's arguments and the song's objects are made up */

static void args(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4) {
    const uint32_t a[5] = { a0, a1, a2, a3, a4 };
    for (int i = 0; i < 5; i++) psp_cpu.r[PSP_REG_A0 + i] = a[i];
}

static void packet(in_t *in) {
    static const uint8_t macs[3][6] = { { 2, 1, 1, 1, 1, 1 }, { 2, 2, 2, 2, 2, 2 }, { 2, 3, 3, 3, 3, 3 } };
    const unsigned how = u8(in), who = u8(in);
    uint8_t kind = (uint8_t)(1 + how % 9);
    size_t n = u8(in) % (NET_PDP_HEAD + NET_DATA_MAX + 1);
    if (!(how & 0x80)) switch (kind) {   /* a size the parser takes */
        case NL_HELLO: n = 1 + n % (1 + NET_OPT_MAX); break;
        case NL_JOIN: n = NET_SECRET + 1; break;
        case NL_ACCEPT: n = NET_SECRET; break;
        case NL_PDP: case NL_PDPR: if (n <= NET_PDP_HEAD) n += NET_PDP_HEAD + 1; break;
        case NL_ACK: n = 2; break;
        default: n = 0; break;
    }
    uint8_t body[NET_PDP_HEAD + NET_DATA_MAX] = { 0 }, pkt[NET_PKT_MAX];
    size_t got = n;
    const uint8_t *d = take(in, &got);
    if (got) memcpy(body, d, got);
    if ((kind == NL_PDP || kind == NL_PDPR) && !(how & 0x40)) {   /* the next number, our port */
        const uint16_t seq = kind == NL_PDPR ? g_rel.rx : g_rel.urx;
        body[0] = (uint8_t)seq; body[1] = (uint8_t)(seq >> 8);
        body[4] = (uint8_t)g_pdp_port; body[5] = (uint8_t)(g_pdp_port >> 8);
    }
    const int paired = g_pair.state && !(who & 0x40);
    const uint8_t *mac = paired ? g_pair.mac : macs[who % 3];
    const uint8_t *key = who & 0x80 ? body : paired ? g_pair.rx : g_match.room;
    const int len = metro_net_build(pkt, NET_EDITION, kind, mac, key, body, (int)n);
    if (!len) return;
    g_in = exact(pkt, (size_t)len);
    g_in_n = (size_t)len;
    g_in_from = paired ? g_pair.addr : (net_addr){ 0x0A000002u + (who >> 2 & 3), 47301 };
    receive();
}

/* what no packet may break */
static void invariants(int was_online) {
    assert(g_pdp_count >= 0 && g_pdp_count <= PDP_QUEUE && g_ev_count >= 0 && g_ev_count <= EV_QUEUE);
    for (int i = 0; i < g_pdp_count; i++) assert(g_pdp[(g_pdp_head + i) % PDP_QUEUE].len <= NET_DATA_MAX);
    for (int i = 0; i < g_ev_count; i++) assert(g_ev[(g_ev_head + i) % EV_QUEUE].optlen <= NET_OPT_MAX);
    if (was_online) return;   /* a room gone stale with the server may come back at any address */
    const uint32_t t = now_ms();
    for (int i = 0; i < KNOWN; i++) {
        int same = 0;
        for (int k = 0; k < KNOWN; k++) same += live(&g_known[i], t) && live(&g_known[k], t) && g_known[k].addr.ip == g_known[i].addr.ip;
        assert(same <= PER_ADDRESS);
    }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    in_t in = { data, size };
    const unsigned setup = u8(&in);
    reset(setup & 1 ? 1 : 2);
    memset(&g_rtt, 0, sizeof g_rtt);
    memset(&g_fair, 0, sizeof g_fair);
    lane_forget();
    memset(&g_lane_mine, 0, sizeof g_lane_mine);
    memset(g_pdp, 0, sizeof g_pdp);
    memset(g_ev, 0, sizeof g_ev);
    g_clock = 1000000u;
    g_asking = g_private = g_warned = g_waiting = g_lost = 0;
    g_match.created = 1;
    g_pdp_port = 1;
    g_live_on = 1;
    g_trace = setup >> 1 & 1;
    g_rules = setup >> 2 & (NET_RULE_LINK_CHARTS | NET_RULE_SEASON2);
    int was_online = g_online = setup >> 4 & 1;
    memset(g_ram + GUEST_RAM, 0, 0x20000);
    psp_write32(METRO_APP_PTR, GUEST_RAM + 0x1000);
    psp_write32(METRO_SCENE_WORD, METRO_SCENE_NETWORK_ROOM);
    psp_write32(METRO_NET_SONG_COUNT, 30);
    psp_write32(METRO_NET_LIST_COUNT, 20);
    for (uint32_t i = 0; i < 30 * METRO_NET_LEVELS_STRIDE; i++) psp_write8(METRO_NET_LEVELS + i, 1);

    for (int ops = 0; in.n && ops < 600; ops++) {
        switch (u8(&in) % 12) {
        case 0: case 1: case 2: case 3: packet(&in); break;
        case 4: {   /* the same packet many times over, for the queues and the rate limit */
            const in_t from = in;
            for (unsigned i = u8(&in); i; i--) { in_t again = from; (void)u8(&again); packet(&again); }
            break;
        }
        case 5: g_clock += u16(&in) % 20000u; break;
        case 6: metro_net_tick(); break;
        case 7: {   /* the game picks, or gives up on, someone it has heard */
            const unsigned how = u8(&in);
            const struct known *k = &g_known[how % KNOWN];
            put_mac(how & 0x80 ? g_pair.mac : k->mac, GUEST_RAM);
            args(1, GUEST_RAM, 0, 0, 0);
            if (how & 0x40) hle_MatchingCancelTarget();
            else hle_MatchingSelectTarget();
            break;
        }
        case 8: {   /* the game reads and lists */
            psp_write32(GUEST_RAM, u16(&in) % 4096u);
            args(1, GUEST_RAM + 8, GUEST_RAM + 16, GUEST_RAM + 0x100, GUEST_RAM);
            hle_PdpRecv();
            args(GUEST_RAM, GUEST_RAM + 0x2000, 0, 0, 0);
            psp_write32(GUEST_RAM, 16u * 152u);
            hle_GetPeerList();
            args(1, GUEST_RAM, GUEST_RAM + 0x3000, 0, 0);
            psp_write32(GUEST_RAM, 24);
            hle_MatchingGetMembers();
            break;
        }
        case 9: {   /* the game sends */
            size_t n = u8(&in) % (NET_DATA_MAX + 1);
            const uint32_t len = (uint32_t)n;
            const uint8_t *d = take(&in, &n);
            for (size_t i = 0; i < n; i++) psp_write8(GUEST_RAM + 0x100 + (uint32_t)i, d[i]);
            put_mac(g_pair.mac, GUEST_RAM);
            args(1, GUEST_RAM, 1, GUEST_RAM + 0x100, len);
            hle_PdpSend();
            break;
        }
        case 10: {   /* where the game is, its song and the server */
            const unsigned how = u8(&in);
            psp_write32(METRO_SCENE_WORD, how & 1 ? METRO_SCENE_MAINGAME : METRO_SCENE_NETWORK_ROOM);
            psp_write32(GUEST_RAM + 0x1000 + METRO_MG_OFF_SP + METRO_SP_OFF_TICK, u16(&in));
            g_link_state = how & 2 ? MTRS_NO_ANSWER : 0;
            if (how & 4) was_online = g_online = 1;
            break;
        }
        default: {
#ifdef METRO_FN_NET_BONUS
            const uint32_t obj = GUEST_RAM + 0x10000;
            psp_write8(obj + METRO_NET_OFF_GOAL, (uint8_t)u8(&in));
            psp_write8(obj + METRO_NET_OFF_PLAYER, (uint8_t)u8(&in));
            for (uint32_t i = 0; i < NFAIR_GOALS; i++) psp_write32(METRO_NET_GOALS + 8u * i, 100u * (i + 1));
            args(obj, u16(&in), 0, 0, 0);
            METRO_WRAP(METRO_FN_NET_BONUS)();
#endif
            break;
        }
        }
        invariants(was_online);
    }
    free(g_in);
    g_in = NULL;
    return 0;
}
#endif
