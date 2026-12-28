/* The network only fills two fixed queues; the game's code is called from metro_net_tick() alone, on the guest thread that is waiting for
 * the vblank, so it never runs beside itself. */
#include "net_opts.h"
#include "opt_json.h"
#include "net_adhoc.h"
#include "dialog.h"
#include "linkcharts.h"
#include "net_fair.h"
#include "net_fetch.h"
#include "net_lane.h"
#include "rival_lane.h"
#include "net_link.h"
#include "net_msg.h"
#include "net_mtrs.h"
#include "net_rel.h"
#include "edition.h"

#include <psprecomp/dispatch.h>
#include <psprecomp/hle.h>
#include <psprecomp/log.h>
#include <psprecomp/mem.h>

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define ERR_PDP_WOULD_BLOCK 0x80410709u
#define ERR_PDP_NO_SPACE    0x80410400u
#define ERR_ADHOC_ARG       0x80410711u
#define ERR_NOT_READY       0x80410712u

#define HELLO_MS     1000u
#define PING_MS      1000u
#define TIMEOUT_MS   15000u
#define ROOM_MS      11000u   /* a room not heard of is forgotten, only after the game's own list (10 s) does: a 17th room there writes at address 0 */
#define REQUEST_MS   60000u   /* a request waits for the owner's answer, and JOIN is repeated for that long */
#define JOIN_MS      500u
#define LEAVE_TIMES  3        /* CANCEL and BYE are not confirmed; if all are lost, TIMEOUT_MS does it */
#define KNOWN        16
#define PER_ADDRESS  2
/* A member sending more is dropped. A match peaks near 135 a second plus at most 60 of the rival's lane, and a game stopped for almost TIMEOUT_MS
 * reads all of it at once: 195 * 15 = 2925. */
#define RATE_PER_S   3000u
#define PDP_QUEUE    64
#define EV_QUEUE     32
#ifdef METRO_NET_EDITION
#define NET_EDITION  METRO_NET_EDITION
#else
#define NET_EDITION  0
#endif

/* the PSP's matching events */
enum { EV_HELLO = 1, EV_REQUEST, EV_LEAVE, EV_DENY, EV_CANCEL, EV_ACCEPT, EV_ESTABLISHED, EV_TIMEOUT, EV_ERROR, EV_BYE };
enum { P_NONE, P_ASKED, P_MEMBER };

static int g_mode, g_open, g_trace;            /* g_mode: NET_LINK_* */
static uint32_t g_server_ip;                   /* EMOTIONALSENSE_METRO_SERVER or net_server; port 0: none */
static uint16_t g_server_port;
static int g_online, g_lost;                   /* online was chosen; g_lost: the loss has been told */
static int g_waiting;                          /* online, the server list not in yet */
static uint32_t g_listed_at;                   /* when it arrived; 0: not yet */
static metro_server_list g_blocks;             /* our copy of the list in use: the fetch thread rewrites its own */
static metro_candidates g_cand;                /* the list's servers and those learned from a server */
static net_addr g_raced[2 * METRO_SERVERS_MAX];
static int g_nraced, g_answered;              /* the last race, and whether anyone won it */
#define NAMES_MS 3000u                         /* what the names get after the list itself */
static int g_asking, g_private;                /* online owner: the box is open, the room is not made yet; what was answered */
static unsigned g_rules;                       /* NET_RULE_* of this game */
static int g_warned;                           /* shortcut: one incompatibility box per search, the first room found says why */
static atomic_int g_left;                      /* metro_net_left(), from any thread */
static uint32_t g_pdp_port;                    /* 0: no PDP socket */
static struct { uint8_t mac[6], len; uint16_t sport; uint8_t data[NET_DATA_MAX]; } g_pdp[PDP_QUEUE];
static int g_pdp_head, g_pdp_count;

static struct { uint32_t mode, handler, last_hello, last_ping; int created, running, optlen; uint8_t opt[NET_OPT_MAX], room[NET_SECRET]; } g_match;
/* who has been heard: the rooms (guest) or the requests to join ours (owner). secret: the room's, or the requester's */
static struct known { int used; uint8_t mac[6], secret[NET_SECRET]; net_addr addr; uint32_t seen, told; uint8_t rules, stale, gave_up; } g_known[KNOWN];   /* stale: the server went, may come back elsewhere; gave_up: cancelled, kept only to limit repeats */
/* the one on the other side. tx goes in our packets, rx must come in theirs */
static struct { int state; uint8_t mac[6], tx[NET_SECRET], rx[NET_SECRET]; net_addr addr; uint32_t seen, window, count, asked, joined, score; uint8_t rules; } g_pair;   /* rules: the other side's NET_RULE_* */
static net_rel g_rel;
static net_rtt g_rtt;
static net_live g_live;                        /* our score and combo, repeated every vblank of a match */
static int g_live_on;                          /* EMOTIONALSENSE_METRO_RIVAL=original turns it off with the tall panel */
#ifdef METRO_FN_NET_BONUS
static net_fair g_fair;                        /* who got to each combo goal of this song first */
#endif
#ifdef METRO_JUDGE_OFF_KEYS
static net_lane_mine g_lane_mine;              /* this song's keys and results, mine and the rival's */
static net_lane_his g_lane_his;
net_lane_his *metro_net_lane_theirs(void) { return g_live_on && g_pair.state == P_MEMBER ? &g_lane_his : NULL; }
#else
net_lane_his *metro_net_lane_theirs(void) { return NULL; }
#endif

static void lane_forget(void) {
#ifdef METRO_JUDGE_OFF_KEYS
    memset(&g_lane_mine, 0, sizeof g_lane_mine);
    memset(&g_lane_his, 0, sizeof g_lane_his);
#endif
}
static struct { uint8_t event, optlen, mac[6], opt[NET_OPT_MAX]; } g_ev[EV_QUEUE];
static int g_ev_head, g_ev_count;

static uint32_t now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)((uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u);
}

/* the trace names a peer by the last byte of its address */
static void trace(const char *what, int peer, const uint8_t *data, int len) {
    if (!g_trace) return;
    char hex[NET_DATA_MAX * 2 + 1] = "";
    for (int i = 0; i < len && i < NET_DATA_MAX; i++) snprintf(hex + i * 2, 3, "%02x", data[i]);
    psp_log("net: t=%u %s peer=%d len=%d %s\n", now_ms(), what, peer, len, hex);
}

static void refused(const char *why) {
    static int lines;   /* a hostile network must not fill the log */
    if (lines >= 20) return;
    psp_log("net: refused: %s%s\n", why, ++lines == 20 ? " (no more lines)" : "");
}

static void put_mac(const uint8_t *mac, uint32_t dst) {
    for (uint32_t i = 0; i < 6; i++) psp_write8(dst + i, mac[i]);
}

static void get_mac(uint32_t src, uint8_t *mac) {
    for (uint32_t i = 0; i < 6; i++) mac[i] = (uint8_t)psp_read8(src + i);
}

static void push_event(int event, const uint8_t *mac, const uint8_t *opt, int optlen) {
    static const char *const name[] = { "", "HELLO", "REQUEST", "LEAVE", "DENY", "CANCEL", "ACCEPT", "ESTABLISHED", "TIMEOUT", "ERROR", "BYE" };
    trace(name[event], mac[5], opt, optlen);
    if (g_ev_count == EV_QUEUE) { refused("event queue full"); return; }
    int i = (g_ev_head + g_ev_count++) % EV_QUEUE;
    g_ev[i].event = (uint8_t)event;
    memcpy(g_ev[i].mac, mac, 6);
    g_ev[i].optlen = (uint8_t)optlen;
    if (optlen) memcpy(g_ev[i].opt, opt, (size_t)optlen);
}

static int same_addr(const net_addr *a, const net_addr *b) { return a->ip == b->ip && a->port == b->port; }

static int live(const struct known *k, uint32_t t) { return k->used && t - k->seen <= (k->gave_up ? HELLO_MS : g_match.mode == 1 ? REQUEST_MS : ROOM_MS); }

static struct known *known_of(const uint8_t *mac) {
    uint32_t t = now_ms();
    for (int i = 0; i < KNOWN; i++)
        if (live(&g_known[i], t) && !memcmp(g_known[i].mac, mac, 6)) return &g_known[i];
    return NULL;
}

/* the entry of this sender, a new one when there is room for it; NULL: refused */
static struct known *remember(const net_msg *m, const net_addr *from, const uint8_t *secret) {
    uint32_t t = now_ms();
    struct known *k = known_of(m->mac), *slot = NULL;
    if (k && !k->stale && !same_addr(&k->addr, from)) { refused("an address already used from somewhere else"); return NULL; }
    if (!k) {
        int same = 0;
        for (int i = 0; i < KNOWN; i++) {
            if (!live(&g_known[i], t)) { if (!slot) slot = &g_known[i]; }
            else if (g_known[i].addr.ip == from->ip) same++;
        }
        if (!slot || same >= PER_ADDRESS) { refused("too many rooms or requests"); return NULL; }
        k = slot;
        memset(k, 0, sizeof *k);
        k->used = 1;
        k->told = t - HELLO_MS;
        k->addr = *from;
        memcpy(k->mac, m->mac, 6);
    }
    memcpy(k->secret, secret, NET_SECRET);
    k->addr = *from;
    k->stale = k->gave_up = 0;
    k->seen = t;
    return k;
}

static void pair_send(uint8_t kind, const void *data, int len) { metro_net_link_send(&g_pair.addr, kind, g_pair.tx, data, len); }

/* the request to join carries our secret and our rules */
static void join_send(void) {
    uint8_t b[NET_SECRET + 1];
    memcpy(b, g_pair.rx, NET_SECRET);
    b[NET_SECRET] = (uint8_t)g_rules;
    pair_send(NL_JOIN, b, sizeof b);
}

/* CANCEL or BYE */
static void send_leave(const net_addr *to, uint8_t kind, const uint8_t *secret) {
    for (int i = 0; i < LEAVE_TIMES; i++) metro_net_link_send(to, kind, secret, NULL, 0);
}

/* one message of the game, as NL_PDP or NL_PDPR: the number, then the ports and the bytes */
static void send_pdp(uint8_t kind, uint16_t seq, const uint8_t *body, int len) {
    uint8_t buf[NET_PDP_HEAD + NET_DATA_MAX] = { (uint8_t)seq, (uint8_t)(seq >> 8) };
    memcpy(buf + 2, body, (size_t)len);
    pair_send(kind, buf, len + 2);
}

static void pair_drop(int event) {
    struct known *k = g_online ? known_of(g_pair.mac) : NULL;
    if (k) k->used = 0;   /* or the slot it empties reads as one more cancel */
    metro_net_link_drop(&g_pair.addr);
    g_pair.state = P_NONE;
    memset(&g_rtt, 0, sizeof g_rtt);
    if (event) push_event(event, g_pair.mac, NULL, 0);
}

/* what must arrive: kept until confirmed; a rival that confirms nothing is dropped */
static void send_sure(const uint8_t *body, int len) {
    uint16_t seq;
    if (metro_net_rel_push(&g_rel, body, len, now_ms(), &seq)) {
        send_pdp(NL_PDPR, seq, body, len);
        return;
    }
    refused("the rival confirms nothing, dropped");
    send_leave(&g_pair.addr, NL_BYE, g_pair.tx);
    pair_drop(EV_TIMEOUT);
}

/* the play object of the frame loop (not METRO_NET_OBJ_PTR): combo of player p at +848 + 4 * p. Only while the loop runs: after a song
 * its memory is reused. */
static uint32_t g_play;
static uint64_t g_play_vb;
uint32_t metro_net_play_obj(void) { return psp_display_vblanks() - g_play_vb <= 4u ? g_play : 0u; }

#ifdef METRO_FN_NET_BONUS
/* the game's 0C starts a song: nothing of the last one counts */
static void fair_song(const uint8_t *game, int len) {
    if (len >= 4 && (game[0] | game[1]) && game[2] == 0x0C && !game[3]) {
        memset(&g_fair, 0, sizeof g_fair);
        g_pair.score = 0;
        lane_forget();
    }
}

/* the song's position, the same scale on both sides; 0: not in a song */
static uint32_t song_tick(void) {
    if (psp_read32(METRO_SCENE_WORD) != METRO_SCENE_MAINGAME) return 0;
    const uint32_t tick = psp_read32(METRO_APP_PTR) + METRO_MG_OFF_SP + METRO_SP_OFF_TICK;
    return psp_mem_ptr(tick, 4u) ? psp_read32(tick) : 0;
}

static void fair_send(int goal, uint32_t tick) {
    uint8_t out[NFAIR_LEN];
    metro_net_fair_make(g_live.head, goal, tick, out);
    trace("live", g_pair.mac[5], out + 4, NFAIR_LEN - 4);
    send_sure(out, NFAIR_LEN);
}

/* The game gives each side its own bonus as soon as its combo reaches the goal, so both could take it. Here the song time of each one
 * travels first and only the earlier side's game is shown the combo of that goal.
 * shortcut: a bonus still without both answers when the 14 goes out is given to nobody; hold the 14 only if a chart ends on a goal. */
void METRO_REAL(METRO_FN_NET_BONUS)(void);
void METRO_WRAP(METRO_FN_NET_BONUS)(void) {
    g_play = psp_cpu.r[PSP_REG_A0];
    g_play_vb = psp_display_vblanks();
    if (g_pair.state != P_MEMBER) {
        METRO_REAL(METRO_FN_NET_BONUS)();
        return;
    }
    const uint32_t obj = psp_cpu.r[PSP_REG_A0];
    uint32_t goal[NFAIR_GOALS];
    for (uint32_t i = 0; i < NFAIR_GOALS; i++) goal[i] = psp_read32(METRO_NET_GOALS + 8u * i);
    const uint32_t tick = song_tick();
    if (g_live.on && !g_live.over && tick) {
        const int k = metro_net_fair_claim(&g_fair, psp_cpu.r[PSP_REG_A1], goal, tick);
        if (k >= 0) fair_send(k, g_fair.mine[k]);
    }
    uint32_t combo = 0;   /* the goal's combo, not the current one: it may have broken while waiting */
    const uint32_t k = psp_read8(obj + METRO_NET_OFF_GOAL);
    if (k < NFAIR_GOALS && !g_live.over && metro_net_fair_won(&g_fair, (int)k, (int)psp_read8(obj + METRO_NET_OFF_PLAYER))) combo = goal[k];
    psp_cpu.r[PSP_REG_A1] = combo;
    METRO_REAL(METRO_FN_NET_BONUS)();
}
#endif

/* NULL when the game may read this message of the rival's, with the limits of this moment */
static const char *check(const uint8_t *data, size_t len, const uint8_t *mac, int *type) {
    *type = -1;
#ifdef METRO_NET_LIST_COUNT
    const uint32_t songs = psp_read32(METRO_NET_SONG_COUNT);
    const uint8_t *levels = songs <= 256u ? psp_mem_ptr(METRO_NET_LEVELS, songs * METRO_NET_LEVELS_STRIDE) : NULL;   /* read live: Link Charts add some */
    const net_limits lim = { psp_read32(METRO_NET_LIST_COUNT), levels ? songs : 0, METRO_NET_MODE_MIN, METRO_NET_MODE_MAX, levels };
    return metro_net_msg_check(data, len, g_match.mode == 1 ? NET_GUEST : NET_OWNER, mac, &lim, type);
#else
    (void)data; (void)len; (void)mac;
    return "no table";
#endif
}

static const char *check_head(int *type) { return check(g_pdp[g_pdp_head].data, g_pdp[g_pdp_head].len, g_pdp[g_pdp_head].mac, type); }

static void pdp_pop(void) {
    g_pdp_head = (g_pdp_head + 1) % PDP_QUEUE;
    g_pdp_count--;
}

/* a room this game cannot play in: log it and say why. diff: the NET_RULE_* that differ, 0 for another protocol version */
static void incompatible(unsigned diff) {
    static const char *const why[] = { "another version", "different songs (Link Charts)", "different songs (" METRO_MS_TPA_NAME ")",
                                       "different songs (Link Charts, " METRO_MS_TPA_NAME ")" };
    const int version = !diff || (diff & ~(NET_RULE_LINK_CHARTS | NET_RULE_SEASON2)) != 0;   /* a rule we do not know is a newer game */
    if (g_online && !metro_net_link_by_code()) {   /* a public room is skipped in silence; one asked for by code is told */
        if (!g_warned) psp_log("net: room refused: %s\n", why[version ? 0 : diff]);
        g_warned = 1;
        return;
    }
    if (g_warned || !metro_dialog_net_note(version ? METRO_NOTE_VERSION : METRO_NOTE_SONGS - 1 + (int)diff)) return;
    g_warned = 1;
    psp_log("net: room refused: %s\n", why[version ? 0 : diff]);
}

static void from_stranger(const net_msg *m, const net_addr *from) {
    if (m->kind == NL_HELLO && g_match.mode == 2) {
        const char *why = metro_net_hello_check(m->data + 1, m->len - 1);   /* the game's part: the rules byte is ours */
        if (why) { refused(why); return; }
        const unsigned diff = (m->data[0] ^ g_rules) & ~NET_RULE_LINK_CHARTS;   /* the Link Disc's charts: a mixed room */
        if (diff) { incompatible(diff); return; }
        struct known *k = remember(m, from, m->secret);
        if (k) k->rules = m->data[0];
        if (k && k->seen - k->told >= HELLO_MS / 2u) {   /* a flood of notices must not fill the event queue */
            k->told = k->seen;
            push_event(EV_HELLO, k->mac, m->data + 1, m->len - 1);
        }
    } else if (m->kind == NL_JOIN && g_match.mode == 1 && !memcmp(m->secret, g_match.room, NET_SECRET)) {
        if (g_pair.state == P_MEMBER) {
            /* the member asking again: the ACCEPT was lost, the same one goes again */
            if (!memcmp(g_pair.mac, m->mac, 6) && same_addr(&g_pair.addr, from) && !memcmp(g_pair.tx, m->data, NET_SECRET))
                pair_send(NL_ACCEPT, g_pair.rx, NET_SECRET);
            else refused("the room is full");
            return;
        }
        /* one event per request: a repeat only keeps it alive; a new secret is a new request, at most once a second */
        struct known *old = known_of(m->mac);
        if (old && old->gave_up && !memcmp(old->secret, m->data, NET_SECRET)) return;   /* a late repeat of the request given up */
        int asked = old && !memcmp(old->secret, m->data, NET_SECRET);
        if (old && !asked && now_ms() - old->told < HELLO_MS) return;   /* the next repeat brings it */
        struct known *k = remember(m, from, m->data);
        if (k) k->rules = m->data[NET_SECRET];
        if (k && !asked) {
            k->told = k->seen;
            push_event(EV_REQUEST, k->mac, NULL, 0);
        }
    } else if (m->kind == NL_CANCEL && g_match.mode == 1 && g_pair.state != P_MEMBER && !memcmp(m->secret, g_match.room, NET_SECRET)) {
        /* a guest that gives up before being accepted only knows the room's secret */
        struct known *k = known_of(m->mac);
        if (k && !k->gave_up && same_addr(&k->addr, from)) {
            k->gave_up = 1;   /* not freed: JOIN and CANCEL taking turns would fill the event queue */
            k->seen = now_ms();
            push_event(EV_CANCEL, k->mac, NULL, 0);
        }
    } else if ((m->kind == NL_BYE || m->kind == NL_CANCEL) && !memcmp(g_pair.mac, m->mac, 6) && same_addr(&g_pair.addr, from)) {
        return;   /* the other copies of a goodbye already heard */
    } else if (m->kind != NL_HELLO) refused("not from the rival");   /* another owner's notice is just ignored */
}

static void from_pair(const net_msg *m) {
    uint32_t t = now_ms();
    g_pair.seen = t;
    if (t - g_pair.window >= 1000u) { g_pair.window = t; g_pair.count = 0; }
    if (g_pair.state == P_MEMBER && ++g_pair.count > RATE_PER_S) {
        refused("too many packets from the rival, dropped");
        send_leave(&g_pair.addr, NL_BYE, g_pair.tx);
        pair_drop(EV_BYE);
        return;
    }
    switch (m->kind) {
    case NL_ACCEPT:
        if (g_pair.state != P_ASKED || g_match.mode != 2) break;
        g_pair.state = P_MEMBER;
        memcpy(g_pair.tx, m->data, NET_SECRET);
        push_event(EV_ACCEPT, g_pair.mac, NULL, 0);
        push_event(EV_ESTABLISHED, g_pair.mac, NULL, 0);
        break;
    case NL_CANCEL: pair_drop(g_match.mode == 2 ? EV_DENY : EV_CANCEL); break;
    case NL_BYE: if (g_pair.state == P_MEMBER) pair_drop(EV_BYE); break;
    case NL_PDP: case NL_PDPR: {
        uint16_t seq = (uint16_t)(m->data[0] | m->data[1] << 8);
        uint32_t sport = m->data[2] | (uint32_t)m->data[3] << 8, dport = m->data[4] | (uint32_t)m->data[5] << 8;
        int len = m->len - NET_PDP_HEAD;
        if (g_pair.state != P_MEMBER) break;
        int open = g_pdp_port && dport == g_pdp_port, room = open && g_pdp_count < PDP_QUEUE;
        if (open && !room) refused("PDP queue full");
        /* the game gives up after 10 s without a 01 (15 s in the BS), and our own packets of every vblank overtake most of them */
        if (m->kind == NL_PDP && metro_net_rel_presence(m->data + NET_PDP_HEAD, len) ? !room : !metro_net_rel_take(&g_rel, m->kind == NL_PDPR, seq, room)) break;
        if (m->kind == NL_PDP && metro_net_live_late(&g_live, m->data + 2, len + 4)) break;   /* it would change who won */
        const uint8_t *game = m->data + NET_PDP_HEAD;
        int type;
        const int good = !check(game, (size_t)len, g_pair.mac, &type);   /* one the game will refuse changes nothing of ours */
        if (good) metro_net_live_note(&g_live, m->data + 2, len + 4, 0, t);
        trace("recv", g_pair.mac[5], game, len);
#ifdef METRO_FN_NET_BONUS
        if (good) fair_song(game, len);
        if (good && len == 10 && game[2] == 0x0F && !game[3]) {
            /* a score sent before a goal bonus and arriving after it would show the rival's total going back */
            const uint32_t score = game[6] | (uint32_t)game[7] << 8 | (uint32_t)game[8] << 16 | (uint32_t)game[9] << 24;
            if (score < g_pair.score) break;
            g_pair.score = score;
        }
        if (len >= 4 && (game[0] | game[1]) && game[2] == 0x1A && !game[3]) {   /* ours: the game never sees it */
            if (!metro_net_fair_hear(&g_fair, m->data + 2, len + 4, g_match.mode == 1, t)) refused("bonus message");
            break;
        }
#ifdef METRO_JUDGE_OFF_KEYS
        if (len >= 4 && (game[0] | game[1]) && game[2] == 0x1B && !game[3]) {
            if (g_live_on && !metro_net_lane_hear(&g_lane_his, m->data + 2, len + 4, g_match.mode == 1, song_tick(), (uint32_t)psp_display_vblanks()))
                refused("lane message");
            break;
        }
#endif
#endif
        int i = (g_pdp_head + g_pdp_count++) % PDP_QUEUE;
        memcpy(g_pdp[i].mac, g_pair.mac, 6);
        g_pdp[i].sport = (uint16_t)sport;
        g_pdp[i].len = (uint8_t)len;
        memcpy(g_pdp[i].data, m->data + NET_PDP_HEAD, (size_t)len);
        break;
    }
    case NL_ACK:
        if (g_pair.state == P_MEMBER) metro_net_rel_ack(&g_rel, (uint16_t)(m->data[0] | m->data[1] << 8), t);
        break;
    default: break;   /* NL_PING only refreshes `seen` */
    }
}

static void receive(void) {
    uint8_t pkt[NET_PKT_MAX + 1];
    net_msg m;
    net_addr from;
    const char *why;
    /* more than a frame of a flood brings; what stays waits for the next call */
    for (int budget = 2048, r; budget > 0 && (r = metro_net_link_recv(&m, &from, pkt, &why)) != 0; budget--) {
        if (r < 0) {
            if (r == -2 && g_match.running && g_match.mode == 2) incompatible(0);
            if (why) refused(why);
            continue;
        }
        if (!g_match.running) continue;
        if (g_pair.state && same_addr(&g_pair.addr, &from) && !memcmp(g_pair.mac, m.mac, 6) && !memcmp(g_pair.rx, m.secret, NET_SECRET))
            from_pair(&m);
        else
            from_stranger(&m, &from);
    }
    uint16_t expected;   /* one confirmation for all that just arrived */
    if (g_pair.state == P_MEMBER && metro_net_rel_ack_due(&g_rel, &expected)) {
        const uint8_t ack[2] = { (uint8_t)expected, (uint8_t)(expected >> 8) };
        pair_send(NL_ACK, ack, 2);
    }
}

/* handler(matchingId, event, mac*, optLen, opt*), the two buffers below the caller's stack */
static void call_handler(int event, const uint8_t *peer, const uint8_t *opt, int optlen) {
    if (!g_match.handler || !psp_lookup(g_match.handler)) return;
    psp_cpu_state saved = psp_cpu;
    uint32_t mac = (psp_cpu.r[PSP_REG_SP] - 256u) & ~15u, data = mac + 16u;
    put_mac(peer, mac);
    if (g_trace) psp_log("net: handler(%d) peer=%d\n", event, peer[5]);
    for (int i = 0; i < optlen; i++) psp_write8(data + (uint32_t)i, opt[i]);
    psp_cpu.r[PSP_REG_A0] = 1;
    psp_cpu.r[PSP_REG_A1] = (uint32_t)event;
    psp_cpu.r[PSP_REG_A2] = mac;
    psp_cpu.r[PSP_REG_A3] = (uint32_t)optlen;
    psp_cpu.r[PSP_REG_T0] = optlen ? data : 0;
    psp_cpu.r[PSP_REG_SP] = mac - 64u;
    psp_cpu.r[PSP_REG_RA] = 0;
    psp_call_from_host(g_match.handler);
    psp_cpu = saved;
}

#ifdef METRO_JUDGE_OFF_COMBO
/* the game's own 0F and 10 take turns with 11, one each 100 ms: the rival would see the score move three times a second */
static void live_send(uint32_t t) {
    if (g_pair.state != P_MEMBER || !g_live_on || psp_read32(METRO_SCENE_WORD) != METRO_SCENE_MAINGAME) return;
    const uint32_t judge = psp_read32(METRO_APP_PTR) + METRO_MG_OFF_JUDGE;
    if (!psp_mem_ptr(judge + METRO_JUDGE_OFF_COMBO, METRO_JUDGE_OFF_SCORE - METRO_JUDGE_OFF_COMBO + 4u)) return;
    uint8_t out[2][NLIVE_LEN];
    if (metro_net_live_make(&g_live, psp_read32(judge + METRO_JUDGE_OFF_SCORE), psp_read32(judge + METRO_JUDGE_OFF_COMBO), t, out)) {
        for (int i = 0; i < 2; i++) {
            trace("live", g_pair.mac[5], out[i] + 4, NLIVE_LEN - 4);
            send_pdp(NL_PDP, metro_net_rel_loose(&g_rel), out[i], NLIVE_LEN);
        }
    }
#ifdef METRO_JUDGE_OFF_KEYS
    /* the keys and the last results, for the rival's small lane: under the same conditions as the score */
    uint8_t keys, lane[NLANE_MAX];
    uint16_t total;
    if (!g_live.on || g_live.over || t - g_live.game >= NLIVE_IDLE || !metro_rival_lane_mine(&g_lane_mine, &keys, &total)) return;
    const int len = metro_net_lane_make(&g_lane_mine, g_live.head, song_tick(), total, keys, t, (uint32_t)psp_display_vblanks(), lane);
    if (len) {
        trace("live", g_pair.mac[5], lane + 4, len - 4);
        send_pdp(NL_PDP, metro_net_rel_loose(&g_rel), lane, len);
    }
#endif
}
#endif

/* the answer of "who can join?", and the code of our private room while nobody is there */
static void room_check(void) {
    if (g_asking) {
        const int a = metro_dialog_net_answer();
        if (a == METRO_ANSWER_PUBLIC || a == METRO_ANSWER_PRIVATE) {
            g_asking = 0;
            g_private = a == METRO_ANSWER_PRIVATE;
            metro_net_link_private(g_private);
            metro_dialog_net_menu(METRO_MENU_CLOSED);
            psp_log("net: %s room\n", g_private ? "private" : "public");
        }
    }
    static char told[16];
    const char *code = g_online ? metro_net_link_code() : "";
    if (g_trace && strcmp(code, told)) {
        snprintf(told, sizeof told, "%s", code);
        if (*code) psp_log("net: room code %s\n", code);
    }
    const int alone = g_match.running && g_match.mode == 1 && g_private && g_pair.state == P_NONE &&
                      psp_read32(METRO_SCENE_WORD) == METRO_SCENE_NETWORK_ROOM;
    metro_dialog_net_code(alone ? code : NULL);
}

/* the server list: asked for once the player chooses to go online, never before */
static const char *g_servers;   /* the source; "" = none */
static int g_list_said;         /* 0: nothing to tell, 1: the list, 2: the names */

static void list_start(void) {
    if (metro_netlist_start(g_servers, metro_dialog_root())) g_list_said = 1;
}

static void list_check(void) {
    static const char *const k_from[] = { "nowhere", "download", "saved", "package", "file" };
    const metro_netlist *n = g_list_said ? metro_netlist_get() : NULL;
    if (!n || !atomic_load(&n->listed)) return;
    if (g_list_said == 1) {
        if (n->why_source[0]) psp_log("net: server list not loaded from its source: %s\n", n->why_source);
        if (n->bad_saved) psp_log("net: saved server list ignored: not a server list\n");
        psp_log("net: server list from %s, %d servers\n", k_from[n->from], n->list.nservers);
        for (int i = 0; g_trace && i < n->list.nservers; i++)
            psp_log("net: server list: %s:%u\n", n->list.server[i].host, n->list.server[i].port);
        g_list_said = 2;
    }
    if (!atomic_load(&n->done)) return;
    const int k = atomic_load(&n->resolved);
    if (n->list.nservers) psp_log("net: %d of %d servers usable\n", k, n->list.nservers);
    for (int i = 0; g_trace && i < k; i++)
        psp_log("net: server at %u.%u.%u.%u:%u\n", n->addr[i].ip >> 24, n->addr[i].ip >> 16 & 255, n->addr[i].ip >> 8 & 255,
                n->addr[i].ip & 255, n->addr[i].port);
    metro_net_link_entries(n->addr, k);   /* our room may be moved to these, also with a server of our own */
    g_list_said = 0;
}

static uint32_t g_netconf;          /* 0 none, 2 running, 3 finished, 4 shutting down */
static int g_window;                /* METRO_MENU_* */

/* our own server: it alone. A downloaded list: its servers, and the reserve when they fail */
static int connect_servers(uint32_t t) {
    net_addr a[2 * METRO_SERVERS_MAX];
    if (g_server_port) {
        a[0].ip = g_server_ip;
        a[0].port = g_server_port;
        return metro_net_link_online(a, 1, 0, t);
    }
    int n = 0;
    const int all = metro_candidates_get(&g_cand, t, a);
    for (int i = 0; i < all; i++)   /* the list's blocks count for the learned ones too; home ranges were judged on the way in */
        if (metro_servers_usable(&g_blocks, a[i].ip, a[i].port, 1)) a[n++] = a[i];
    memcpy(g_raced, a, (size_t)n * sizeof *a);
    g_nraced = n;
    g_answered = 0;
    return n && metro_net_link_online(a, n, strstr(g_servers, "://") != NULL, t);
}

/* out for a minute: the server that was lost, or every one of a race nobody won. 1: there is still another to try */
static int drop_servers(uint32_t t) {
    if (g_server_port) return 0;
    if (g_answered) metro_candidates_failed(&g_cand, metro_net_link_server(), t);
    else for (int i = 0; i < g_nraced; i++) metro_candidates_failed(&g_cand, g_raced[i], t);
    for (int l = 0; l < 2; l++)
        for (int i = 0; i < g_cand.n[l]; i++)
            if (!g_cand.c[l][i].failed || t - g_cand.c[l][i].at >= METRO_FAILED_MS) return 1;
    return 0;
}

static int known_path(char *path, size_t max) {
    const char *root = metro_dialog_root();
    return *root && (size_t)snprintf(path, max, "%s/servers_known.txt", root) < max;
}

/* the servers a server told us about, last time or now: one "a.b.c.d:port" per line */
static void known_read(void) {
    char path[1200], line[64];
    FILE *f = known_path(path, sizeof path) ? fopen(path, "r") : NULL;
    if (!f) return;
    for (int i = 0; i < 64 && fgets(line, sizeof line, f); i++) {
        net_addr a;
        line[strcspn(line, "\r\n")] = 0;
        if (metro_mtrs_address(line, &a.ip, &a.port) && metro_servers_usable(&g_blocks, a.ip, a.port, 0)) metro_candidates_add(&g_cand, 1, a);
    }
    fclose(f);
}

static void known_learn(const net_addr *a, int n) {
    const net_addr from = metro_net_link_server();
    const int home = !metro_servers_usable(NULL, from.ip, from.port, 0);
    char path[1200], tmp[1210];
    FILE *f = NULL;
    g_cand.n[1] = 0;
    for (int i = 0; i < n; i++)
        if (metro_servers_usable(&g_blocks, a[i].ip, a[i].port, home)) metro_candidates_add(&g_cand, 1, a[i]);
    psp_log("net: %d more servers known\n", g_cand.n[1]);
    if (!g_cand.n[1] || !known_path(path, sizeof path)) return;   /* nothing new: the old file stays */
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    if (!(f = fopen(tmp, "w"))) return;
    int ok = 1;
    for (int i = 0; i < g_cand.n[1]; i++) {
        const net_addr e = g_cand.c[1][i].a;
        ok = fprintf(f, "%u.%u.%u.%u:%u\n", e.ip >> 24, e.ip >> 16 & 255, e.ip >> 8 & 255, e.ip & 255, e.port) > 0 && ok;
    }
    ok = !fclose(f) && ok;
#ifdef _WIN32
    if (ok) remove(path);   /* rename() does not replace there */
#endif
    if (!ok || rename(tmp, path)) remove(tmp);
}

static void window_back(int state);

/* "Connecting to the server..." until the list is in and its names have had their time */
static void list_wait(uint32_t t) {
    const metro_netlist *l = metro_netlist_get();
    if (l && !atomic_load(&l->listed)) return;
    if (l) {
        if (!g_listed_at) g_listed_at = t | 1;
        if (!atomic_load(&l->done) && t - g_listed_at < NAMES_MS) return;
        g_blocks = l->list;
        metro_net_link_blocks(&g_blocks);
        g_cand.n[0] = 0;
        for (int i = 0, n = atomic_load(&l->resolved); i < n; i++) metro_candidates_add(&g_cand, 0, l->addr[i]);
        if (strstr(g_servers, "://")) known_read();
    }
    g_waiting = 0;
    if (l && connect_servers(t)) return;
    psp_log("net: no server to try\n");
    (void)metro_dialog_net_note(l && l->list.nservers ? METRO_NOTE_NO_ANSWER : METRO_NOTE_NO_SERVER);
    window_back(g_window == METRO_MENU_SEARCH ? METRO_MENU_CODE : METRO_MENU_CHOICE);
}

/* online: forget what the server no longer vouches for, and come back by itself after losing it */
static void online_check(uint32_t t) {
    if (!g_online) return;
    const int state = metro_net_link_state();
    if (state == MTRS_UP) g_lost = 0;
    if (g_pair.state != P_NONE && !metro_net_link_alive(&g_pair.addr))
        pair_drop(state >= MTRS_NO_ANSWER ? EV_TIMEOUT : g_pair.state == P_MEMBER ? EV_BYE : EV_DENY);
    for (int i = 0; g_match.mode == 1 && i < KNOWN; i++)   /* a request whose slot is gone: the same player comes back in another */
        if (g_known[i].used && !g_known[i].gave_up && !g_known[i].addr.ip && !metro_net_link_alive(&g_known[i].addr)) {
            g_known[i].used = 0;
            push_event(EV_CANCEL, g_known[i].mac, NULL, 0);
        }
    if (state >= MTRS_NO_ANSWER && g_match.running) {
        if (!g_lost && metro_dialog_net_note(state == MTRS_FULL ? METRO_NOTE_FULL : state == MTRS_OTHER_VERSION ? METRO_NOTE_SERVER_VERSION : METRO_NOTE_LOST)) {
            g_lost = 1;
            psp_log("net: the server is gone (%d)\n", state);
        }
        for (int i = 0; i < KNOWN; i++) g_known[i].stale = 1;   /* the game still lists them: forgetting now lets new ones in above 16 */
        (void)drop_servers(t);
        (void)connect_servers(t);
    }
    int index, total, n;
    uint32_t ms;
    if (metro_net_link_winner(&index, &total, &ms)) {
        g_answered = 1;
        psp_log("net: server %d of %d answered first in %u ms\n", index + 1, total, (unsigned)ms);
    }
    net_addr learned[64];
    if (metro_net_link_reserve(learned, &n)) known_learn(learned, n);
    if (g_match.running && metro_net_link_full() && !g_warned && metro_dialog_net_note(METRO_NOTE_FULL)) {
        g_warned = 1;
        psp_log("net: the server is full\n");
    }
}

/* A room with and without the Black Square: whoever has the Link Disc's charts leaves them aside while the two are together. */
#ifdef METRO_NET_SELECT
/* a guest function, called from the host between two of the guest's frames */
static uint32_t room_call(uint32_t fn, uint32_t a0, uint32_t a1, uint32_t a2) {
    if (!psp_lookup(fn)) return 0;
    const psp_cpu_state saved = psp_cpu;
    psp_cpu.r[PSP_REG_A0] = a0;
    psp_cpu.r[PSP_REG_A1] = a1;
    psp_cpu.r[PSP_REG_A2] = a2;
    psp_cpu.r[PSP_REG_SP] = (psp_cpu.r[PSP_REG_SP] - 64u) & ~15u;
    psp_cpu.r[PSP_REG_RA] = 0;
    psp_call_from_host(fn);
    const uint32_t v0 = psp_cpu.r[PSP_REG_V0];
    psp_cpu = saved;
    return v0;
}
#endif

static void mixed_room(void) {   /* only CE has Link Disc charts to close */
#ifdef METRO_NET_SELECT
    const int differ = g_pair.state == P_MEMBER && ((g_pair.rules ^ g_rules) & NET_RULE_LINK_CHARTS);
    const uint32_t scene = psp_read32(METRO_SCENE_WORD);
    metro_link_charts_room(differ && (g_rules & NET_RULE_LINK_CHARTS));
    metro_dialog_net_disc(differ && scene == METRO_SCENE_NETWORK_ROOM);
    if (!differ || g_match.mode != 1 || scene != METRO_SCENE_NETWORK_ROOM || psp_read32(METRO_SCENE_NEXT_WORD) != 0x1Eu) return;
    const uint32_t obj = psp_read32(METRO_SCENE_TABLE + 4u * METRO_SCENE_NETWORK_ROOM), sel = METRO_NET_SELECT;
    if (!obj || psp_read8(obj + 2497u)) return;   /* not while the key mode is being picked */
    const uint32_t slot = psp_read32(sel + 1032u), mode = psp_read8(sel + 1028u), col = psp_read32(sel + 1036u);
    if (slot >= 51u || mode > 4u || !col || col > 3u) return;
    const uint32_t song = psp_read32(sel + 20u * slot);
    if (song >= psp_read32(METRO_NET_SONG_COUNT)) return;
    const uint32_t entry = METRO_NET_LEVELS + song * METRO_NET_LEVELS_STRIDE;
    if (psp_read8(entry + (col == 3u ? 66u : 40u + 3u * mode + col))) return;
    /* the owner is on a chart the rival does not have: back to NM, then what a press does */
    psp_log("net: song %u column %u closed, back to NM\n", (unsigned)song, (unsigned)col);
    const uint32_t before = room_call(METRO_NET_ROOM_TAG, sel, 0, 0);
    psp_write32(sel + 1036u, 0);
    room_call(METRO_NET_ROOM_ANIM, obj, before, room_call(METRO_NET_ROOM_TAG, sel, 0, 0));
    room_call(METRO_NET_ROOM_SEND, obj, 0, 0);
    room_call(METRO_NET_ROOM_DRAW, obj, 0, 0);
#endif
}

void metro_net_tick(void) {
    static int busy;
    if (!g_open || busy) return;
    busy = 1;
    metro_net_link_tick(now_ms());
    /* before receive(): an app that was away long would otherwise report a timeout */
    if (atomic_exchange(&g_left, 0) && g_pair.state != P_NONE) {
        psp_log("net: left the app, match ended\n");
        send_leave(&g_pair.addr, g_pair.state == P_ASKED ? NL_CANCEL : NL_BYE, g_pair.tx);   /* the owner ignores a BYE from a guest not yet accepted */
        pair_drop(EV_BYE);
        (void)metro_dialog_net_note(METRO_NOTE_LEFT);
    }
    receive();
    uint32_t t = now_ms();
    online_check(t);
    list_check();
    if (g_waiting) list_wait(t);
    room_check();
    if (g_match.running) {
        if (g_match.mode == 1 && !g_asking && t - g_match.last_hello >= HELLO_MS) {
            g_match.last_hello = t;
            uint8_t notice[1 + NET_OPT_MAX] = { (uint8_t)g_rules };
            memcpy(notice + 1, g_match.opt, (size_t)g_match.optlen);
            metro_net_link_send(NULL, NL_HELLO, g_match.room, notice, 1 + g_match.optlen);
        }
        if (g_pair.state == P_ASKED && t - g_pair.joined >= JOIN_MS && t - g_pair.asked < REQUEST_MS) {
            g_pair.joined = t;
            join_send();
        }
        if (g_pair.state == P_MEMBER) {
            if (t - g_match.last_ping >= PING_MS) { g_match.last_ping = t; pair_send(NL_PING, NULL, 0); }
            for (int i = 0, n = metro_net_rel_due(&g_rel, t); i < n; i++) {
                uint16_t seq;
                int len;
                const uint8_t *body = metro_net_rel_pending(&g_rel, i, &seq, &len);
                send_pdp(NL_PDPR, seq, body, len);
            }
            if (t - g_pair.seen > TIMEOUT_MS) pair_drop(EV_TIMEOUT);
#ifdef METRO_JUDGE_OFF_COMBO
            live_send(t);
#endif
#ifdef METRO_FN_NET_BONUS
            /* "I did not get there first", once my song is past the rival's claim */
            if (g_live.on && !g_live.over) {
                const uint32_t tick = song_tick();
                for (int k; tick && g_pair.state == P_MEMBER && (k = metro_net_fair_pass(&g_fair, tick, t)) >= 0;) fair_send(k, NFAIR_PASS);
            }
#endif
        }
    }
    metro_net_link_tick(now_ms());   /* what this tick asked of the server */
    /* what was queued when we started; anything a handler causes waits for the next vblank */
    for (int n = g_ev_count; n > 0 && g_ev_count; n--) {
        int i = g_ev_head;
        uint8_t opt[NET_OPT_MAX], mac[6];
        int event = g_ev[i].event, optlen = g_ev[i].optlen;
        memcpy(opt, g_ev[i].opt, sizeof opt);
        memcpy(mac, g_ev[i].mac, sizeof mac);
        g_ev_head = (g_ev_head + 1) % EV_QUEUE;
        g_ev_count--;
        call_handler(event, mac, opt, optlen);
    }
    mixed_room();
    const uint32_t scene = psp_read32(METRO_SCENE_WORD);
    /* the game asks for the clock only in the room: during the song the last value stays */
    metro_dialog_net_rtt(metro_net_opts()->rtt && g_pair.state == P_MEMBER && (scene == METRO_SCENE_NETWORK_ROOM || scene == METRO_SCENE_MAINGAME)
                             ? metro_net_rtt_ms(&g_rtt, scene == METRO_SCENE_MAINGAME ? g_rtt.when : now_ms()) : METRO_RTT_HIDDEN);
    busy = 0;
}

/* ---- sceNet, sceNetAdhoc, sceNetAdhocctl --------------------------------- */

static void hle_ok(void) { psp_ret(0); }

static void match_stop(void);

static void net_close(void) {
    if (!g_open) return;
    match_stop();
    metro_net_link_search(NULL);
    metro_dialog_net_menu(METRO_MENU_CLOSED);
    metro_net_link_close();
    g_open = 0;
    g_online = g_waiting = 0;
    g_pdp_port = 0;
    g_pdp_head = g_pdp_count = 0;
    psp_log("net: closed, %u messages sent again, %u discarded on arrival\n", (unsigned)g_rel.resent, (unsigned)g_rel.dropped);
}

/* the game gives up on the mode when sceNetInit fails */
static void hle_NetInit(void) {
    if (!g_open) {
        if (!metro_net_link_open(g_mode, NET_EDITION)) {
            psp_log("net: no usable network or no free UDP port (%d, %d to %d)\n", NET_FIND_PORT, NET_DATA_FIRST, NET_DATA_LAST);
            psp_ret(ERR_NOT_READY);
            return;
        }
        g_open = 1;
        g_rules = metro_link_charts_rules() | NET_RULE_ALL_SONGS;
        memset(&g_match, 0, sizeof g_match);
        memset(&g_pair, 0, sizeof g_pair);
        memset(g_known, 0, sizeof g_known);
        memset(&g_rel, 0, sizeof g_rel);
        memset(&g_live, 0, sizeof g_live);
#ifdef METRO_FN_NET_BONUS
        memset(&g_fair, 0, sizeof g_fair);
#endif
        lane_forget();
        g_live_on = !metro_net_opts()->rival_original;
        g_ev_head = g_ev_count = 0;
        g_online = g_lost = 0;
        const uint8_t *m = metro_net_link_mac();
        if (g_mode == NET_LINK_MENU) psp_log("net: open (menu), UDP %d, address %02x:%02x:%02x:%02x:%02x:%02x\n",
                metro_net_link_port(), m[0], m[1], m[2], m[3], m[4], m[5]);
        else psp_log("net: open (%s), UDP %d and %d, address %02x:%02x:%02x:%02x:%02x:%02x\n", g_mode == NET_LINK_LOCAL ? "local" : "lan",
                NET_FIND_PORT, metro_net_link_port(), m[0], m[1], m[2], m[3], m[4], m[5]);
    }
    atomic_store(&g_left, 0);   /* leaving the app outside the Network ends nothing */
    psp_ret(0);
}

static void hle_NetTerm(void) { net_close(); metro_link_charts_room(0); metro_dialog_net_disc(0); psp_ret(0); }

void metro_net_shutdown(void) { net_close(); }

int metro_net_active(void) { return g_open; }

void metro_net_left(void) { atomic_store(&g_left, 1); }

static void hle_GetLocalEtherAddr(void) {
    if (!g_open) { psp_ret(ERR_NOT_READY); return; }
    if (psp_arg(0)) put_mac(metro_net_link_mac(), psp_arg(0));
    psp_ret(0);
}

static void hle_EtherNtostr(void) {
    uint32_t src = psp_arg(0), dst = psp_arg(1);
    if (src && dst) {
        char s[18];
        snprintf(s, sizeof s, "%02x:%02x:%02x:%02x:%02x:%02x", (unsigned)psp_read8(src), (unsigned)psp_read8(src + 1),
                 (unsigned)psp_read8(src + 2), (unsigned)psp_read8(src + 3), (unsigned)psp_read8(src + 4), (unsigned)psp_read8(src + 5));
        for (uint32_t i = 0; i < sizeof s; i++) psp_write8(dst + i, (uint8_t)s[i]);
    }
    psp_ret(0);
}

static void hle_EtherStrton(void) {
    char s[18];
    unsigned m[6];
    uint32_t dst = psp_arg(1);
    psp_str(psp_arg(0), s, sizeof s);
    if (dst && sscanf(s, "%x:%x:%x:%x:%x:%x", &m[0], &m[1], &m[2], &m[3], &m[4], &m[5]) == 6)
        for (uint32_t i = 0; i < 6; i++) psp_write8(dst + i, (uint8_t)m[i]);
    psp_ret(0);
}

static void hle_PdpCreate(void) {       /* (mac, port, bufsize, flag) -> id */
    uint32_t port = psp_arg(1) & 0xFFFFu;
    if (!port) { psp_ret(ERR_ADHOC_ARG); return; }
    g_pdp_port = port;
    g_pdp_head = g_pdp_count = 0;
    psp_ret(1);
}

static void hle_PdpDelete(void) {
    g_pdp_port = 0;
    g_pdp_head = g_pdp_count = 0;
    psp_ret(0);
}

static void hle_PdpSend(void) {         /* (id, mac, port, data, len, timeout, nonblock) */
    uint32_t src = psp_arg(3), len = psp_arg(4), dport = psp_arg(2) & 0xFFFFu;
    if (!g_pdp_port) { psp_ret(ERR_NOT_READY); return; }
    if (!psp_arg(1) || !src || len < 1 || len > NET_DATA_MAX) {
        psp_log("net: PdpSend refused (len %u)\n", (unsigned)len);
        psp_ret(ERR_ADHOC_ARG);
        return;
    }
    uint8_t mac[6];
    get_mac(psp_arg(1), mac);
    /* only the rival is ever sent anything; like UDP, the rest is lost without an error */
    if (g_pair.state == P_MEMBER && (!memcmp(mac, g_pair.mac, 6) || !memcmp(mac, "\xff\xff\xff\xff\xff\xff", 6))) {
        uint8_t buf[4 + NET_DATA_MAX] = { (uint8_t)g_pdp_port, (uint8_t)(g_pdp_port >> 8), (uint8_t)dport, (uint8_t)(dport >> 8) };
        for (uint32_t i = 0; i < len; i++) buf[4 + i] = (uint8_t)psp_read8(src + i);
        metro_net_msg_name(buf + 4, len, metro_net_opts()->name);
        trace("send", g_pair.mac[5], buf + 4, (int)len);
        metro_net_rtt_sent(&g_rtt, buf + 4, len, now_ms());
        metro_net_live_note(&g_live, buf, (int)len + 4, 1, now_ms());
#ifdef METRO_FN_NET_BONUS
        fair_song(buf + 4, (int)len);
#endif
        if (!metro_net_rel_guaranteed(buf + 4, (int)len))
            send_pdp(NL_PDP, metro_net_rel_loose(&g_rel), buf, (int)len + 4);
        else
            send_sure(buf, (int)len + 4);
    }
    psp_ret(0);
}

static void hle_PdpRecv(void) {         /* (id, mac*, port*, buf, len*, timeout, nonblock): the game always asks without blocking */
    uint32_t mac = psp_arg(1), port = psp_arg(2), dst = psp_arg(3), plen = psp_arg(4);
    if (!g_pdp_port) { psp_ret(ERR_NOT_READY); return; }
    receive();
    for (const char *why; g_pdp_count; pdp_pop()) {
        int type;
        if (!(why = check_head(&type))) break;
        char line[96];
        snprintf(line, sizeof line, "packet, type %02x: %s", type & 0xFFFF, why);
        refused(line);
    }
    if (!g_pdp_count) { psp_ret(ERR_PDP_WOULD_BLOCK); return; }
    if (!dst || !plen) { psp_ret(ERR_ADHOC_ARG); return; }
    uint32_t len = g_pdp[g_pdp_head].len;
    if (psp_read32(plen) < len) { psp_write32(plen, len); psp_ret(ERR_PDP_NO_SPACE); return; }
    for (uint32_t i = 0; i < len; i++) psp_write8(dst + i, g_pdp[g_pdp_head].data[i]);
    psp_write32(plen, len);
    if (mac) put_mac(g_pdp[g_pdp_head].mac, mac);
    if (port) psp_write16(port, g_pdp[g_pdp_head].sport);
    if (metro_net_rtt_got(&g_rtt, g_pdp[g_pdp_head].data, len, now_ms()) && g_trace) psp_log("net: response time %u ms\n", (unsigned)g_rtt.ms);
    pdp_pop();
    psp_ret(0);
}

/* SceNetAdhocctlPeerInfo: next, nickname[128], mac[6], padding, ip, last_recv(u64): 152 bytes */
static void hle_GetPeerList(void) {     /* (int *buflen, buf) */
    uint32_t plen = psp_arg(0), dst = psp_arg(1), t, n = 0, cap;
    if (!plen) { psp_ret(ERR_ADHOC_ARG); return; }
    if (g_open) receive();
    t = now_ms();
    cap = dst ? psp_read32(plen) / 152u : KNOWN;
    for (int i = 0; i < KNOWN && n < cap; i++) {
        if (!live(&g_known[i], t) || g_known[i].gave_up) continue;
        if (dst) {
            uint32_t e = dst + n * 152u;
            for (uint32_t k = 0; k < 152; k++) psp_write8(e + k, 0);
            put_mac(g_known[i].mac, e + 132);
            if (n) psp_write32(e - 152u, e);
        }
        n++;
    }
    psp_write32(plen, n * 152u);
    psp_ret(0);
}

/* ---- sceNetAdhocMatching ------------------------------------------------- */
int metro_net_room_owner(void) { return g_match.mode == 1; }

static void match_stop(void) {
    if (g_match.running) trace("matching stop", 0, NULL, 0);
    if (g_match.running && g_pair.state == P_MEMBER) send_leave(&g_pair.addr, NL_BYE, g_pair.tx);
    g_pair.state = P_NONE;
    metro_net_link_leave();   /* after the BYE */
    memset(g_known, 0, sizeof g_known);
    g_match.running = 0;
    g_ev_head = g_ev_count = 0;
    if (g_asking) metro_dialog_net_menu(METRO_MENU_CLOSED);
    g_asking = g_private = 0;
    metro_net_link_private(0);
    metro_dialog_net_code(NULL);
    memset(&g_rtt, 0, sizeof g_rtt);
    metro_dialog_net_rtt(METRO_RTT_HIDDEN);
}

static void set_opt(uint32_t len, uint32_t src) {
    if (len > NET_OPT_MAX || (len && !src)) len = 0;
    for (uint32_t i = 0; i < len; i++) g_match.opt[i] = (uint8_t)psp_read8(src + i);
    g_match.optlen = (int)len;
    metro_net_hello_name(g_match.opt, len, metro_net_opts()->name);
}

/* (mode, maxPeers, port, bufSize, helloDelay, pingDelay, keepAlive, resend, handler): the ninth argument is at 0($sp) */
static void hle_MatchingCreate(void) {
    g_match.mode = psp_arg(0);
    g_match.handler = psp_read32(psp_cpu.r[PSP_REG_SP]);
    g_match.created = 1;
    g_match.running = 0;
    psp_log("net: matching mode %u, handler 0x%08X\n", (unsigned)g_match.mode, (unsigned)g_match.handler);
    psp_ret(1);
}

static void hle_MatchingStart(void) {   /* (id, evPri, evStack, inPri, inStack, optLen, opt) */
    if (!g_open || !g_match.created || !metro_net_link_random(g_match.room, NET_SECRET)) { psp_ret(ERR_NOT_READY); return; }
    set_opt(psp_arg(5), psp_arg(6));
    g_match.running = 1;
    g_warned = 0;
    trace("matching start", 0, g_match.opt, g_match.optlen);
    if (g_match.mode == 1) metro_net_link_search(NULL);   /* our own room: the friend's code is done with */
    g_match.last_hello = g_match.last_ping = 0;
    if (g_online && g_match.mode == 1 && !g_asking) {   /* before the room exists on the server */
        g_asking = 1;
        metro_dialog_net_menu(METRO_MENU_ROOM);
    }
    psp_ret(0);
}

static void hle_MatchingStop(void) { match_stop(); psp_ret(0); }
static void hle_MatchingDelete(void) { match_stop(); g_match.created = 0; g_match.handler = 0; psp_ret(0); }

static void hle_MatchingSetHelloOpt(void) { set_opt(psp_arg(1), psp_arg(2)); psp_ret(0); }

static void hle_MatchingSelectTarget(void) {   /* (id, mac, optLen, opt): a child asks to join, a parent accepts */
    uint8_t mac[6], fresh[NET_SECRET];
    if (!g_match.running || !psp_arg(1)) { psp_ret(ERR_ADHOC_ARG); return; }
    get_mac(psp_arg(1), mac);
    struct known *k = known_of(mac);
    if (!k || k->gave_up || (g_pair.state == P_MEMBER && memcmp(g_pair.mac, mac, 6)) || !metro_net_link_random(fresh, NET_SECRET)) {
        psp_ret(ERR_ADHOC_ARG);
        return;
    }
    memcpy(g_pair.mac, k->mac, 6);
    g_pair.addr = k->addr;
    g_pair.rules = k->rules;
    g_pair.seen = g_pair.window = now_ms();
    g_pair.count = 0;
    g_pdp_head = g_pdp_count = 0;
    metro_net_rel_reset(&g_rel);
    memset(&g_live, 0, sizeof g_live);
#ifdef METRO_FN_NET_BONUS
    memset(&g_fair, 0, sizeof g_fair);
#endif
    lane_forget();
    if (g_match.mode == 1) {   /* ACCEPT: under the guest's secret, carrying ours for it */
        g_pair.state = P_MEMBER;
        memcpy(g_pair.tx, k->secret, NET_SECRET);
        memcpy(g_pair.rx, fresh, NET_SECRET);
        pair_send(NL_ACCEPT, fresh, NET_SECRET);
        push_event(EV_ESTABLISHED, g_pair.mac, NULL, 0);
    } else {                   /* JOIN: under the room's secret, carrying ours; until ACCEPT, the room's is what we have */
        g_pair.state = P_ASKED;
        memcpy(g_pair.tx, k->secret, NET_SECRET);
        memcpy(g_pair.rx, fresh, NET_SECRET);
        g_pair.asked = g_pair.joined = g_pair.seen;
        join_send();
    }
    psp_ret(0);
}

static void hle_MatchingCancelTarget(void) {
    uint8_t mac[6];
    if (!psp_arg(1)) { psp_ret(ERR_ADHOC_ARG); return; }
    get_mac(psp_arg(1), mac);
    struct known *k = known_of(mac);
    if (g_pair.state && !memcmp(g_pair.mac, mac, 6)) {
        send_leave(&g_pair.addr, NL_CANCEL, g_pair.tx);
        pair_drop(0);
    } else if (k && !k->gave_up && g_match.mode == 1) {
        send_leave(&k->addr, NL_CANCEL, k->secret);
        metro_net_link_drop(&k->addr);
        k->used = 0;
    } else { psp_ret(ERR_ADHOC_ARG); return; }
    psp_ret(0);
}

/* SceNetAdhocMatchingMember: next, mac[6], padding: 12 bytes. Ourselves first, then the established peers. */
static void hle_MatchingGetMembers(void) {   /* (id, int *size, buf) */
    uint32_t psize = psp_arg(1), dst = psp_arg(2);
    if (!g_match.running || !psize) { psp_ret(ERR_NOT_READY); return; }
    const uint8_t *mac[2] = { metro_net_link_mac(), g_pair.mac };
    int n = g_pair.state == P_MEMBER ? 2 : g_match.mode == 2 ? 0 : 1;
    if (dst) {
        if ((uint32_t)n > psp_read32(psize) / 12u) n = (int)(psp_read32(psize) / 12u);
        for (int k = 0; k < n; k++) {
            uint32_t e = dst + (uint32_t)k * 12u;
            psp_write32(e, k + 1 < n ? e + 12u : 0u);
            put_mac(mac[k], e + 4);
            psp_write16(e + 10, 0);
        }
    }
    psp_write32(psize, (uint32_t)n * 12u);
    psp_ret(0);
}

/* ---- the connection window (EMOTIONALSENSE_METRO_NET=menu): in the place of the PSP's, whose loop asks for GetStatus and Update every
 * frame until 3 (connected) or a negative Update (cancelled), and never reads the pad itself ---- */

static void window(int state) {
    g_window = state;
    metro_dialog_net_menu(state);
}

/* the player's own server, if any; the list otherwise */
static void own_server(void) {
    const char *server = metro_net_opts_server();
    g_server_port = 0;
    if (*server && !metro_mtrs_address(server, &g_server_ip, &g_server_port))
        psp_log("net: EMOTIONALSENSE_METRO_SERVER is not <IPv4>:<port>\n");
}

static void hle_NetconfInitStart(void) {
    const uint32_t params = psp_arg(0);
    if (params) psp_write32(params + 44, 0);   /* the result */
    g_netconf = 2;
    metro_net_link_search(NULL);   /* a new visit to the Network */
    metro_net_opts_reload();       /* changed at the title since the last one */
    g_live_on = !metro_net_opts()->rival_original;
    if (g_mode == NET_LINK_MENU) own_server();
    window(METRO_MENU_CHOICE);
    psp_log("net: window, scene %u, vblank %llu\n", (unsigned)psp_read32(METRO_SCENE_WORD), (unsigned long long)psp_display_vblanks());
    psp_ret(0);
}

/* one read of the pad as the game would do it: the script, the button swap and our window's filter */
static void read_pad(void) {
    const psp_hle_fn read = psp_hle_get(0x1F803938u);
    if (!read) return;
    psp_cpu_state saved = psp_cpu;
    psp_cpu.r[PSP_REG_A0] = (psp_cpu.r[PSP_REG_SP] - 64u) & ~15u;   /* one SceCtrlData below the caller's stack */
    psp_cpu.r[PSP_REG_A1] = 1;
    read();
    psp_cpu = saved;
}

/* out of the server, back to a screen of the window */
static void window_back(int state) {
    metro_net_link_offline(now_ms());
    metro_net_link_search(NULL);
    g_online = g_waiting = 0;
    window(state);
}

static void go_online(int state) {
    if (g_server_port ? !connect_servers(now_ms()) : !*g_servers) {
        (void)metro_dialog_net_note(METRO_NOTE_NO_SERVER);
        return;
    }
    g_waiting = !g_server_port;
    g_listed_at = 0;
    g_online = 1;
    g_lost = 0;
    window(state);
}

static void hle_NetconfUpdate(void) {
    if (g_netconf != 2) { psp_ret(0); return; }
    read_pad();
    metro_net_tick();
    int answer = metro_dialog_net_answer();
    static int asked;   /* what was chosen when the notice came up */
    if (answer == METRO_ANSWER_ACCEPT) {
        const char *root = metro_dialog_root();
        const int w = *root ? es_json_set(root, "net_ip_ok", metro_net_opts_dest()) : -1;
        if (w) psp_log("net: the answer to the IP notice was not saved\n");   /* asked again next time */
        else metro_net_opts_reload();
        psp_log("net: IP notice accepted\n");
        answer = asked;
    } else if ((answer == METRO_ANSWER_ONLINE || answer == METRO_ANSWER_TYPE) && (g_server_port || *g_servers) &&
               strcmp(metro_net_opts()->ip_ok, metro_net_opts_dest())) {
        psp_log("net: IP notice\n");
        asked = answer;
        window(METRO_MENU_NOTICE);
        answer = METRO_ANSWER_NONE;
    }
    if (answer == METRO_ANSWER_CANCEL) {
        if (g_window == METRO_MENU_CONNECTING) window_back(METRO_MENU_CHOICE);
        else if (g_window == METRO_MENU_SEARCH) window_back(METRO_MENU_CODE);
        else if (g_window == METRO_MENU_CODE || g_window == METRO_MENU_NOTICE) window(METRO_MENU_CHOICE);
        else {
            psp_log("net: window cancelled\n");
            window(METRO_MENU_CLOSED);
            g_netconf = 0;
            psp_ret(0xFFFFFFFFu);
            return;
        }
    } else if (answer == METRO_ANSWER_LAN) {
        if (metro_net_link_lan()) {
            psp_log("net: local network\n");
            window(METRO_MENU_CLOSED);
            g_netconf = 3;
        } else (void)metro_dialog_net_note(METRO_NOTE_NO_LAN);
    } else if (answer == METRO_ANSWER_ONLINE) {
        list_start();
        go_online(METRO_MENU_CONNECTING);
    } else if (answer == METRO_ANSWER_TYPE) {
        list_start();
        if (g_server_port || *g_servers) window(METRO_MENU_CODE);
        else (void)metro_dialog_net_note(METRO_NOTE_NO_SERVER);
    } else if (answer == METRO_ANSWER_CODE) {
        metro_net_link_search(metro_dialog_net_typed());   /* kept for the session about to start */
        go_online(METRO_MENU_SEARCH);
    }
    if (g_window == METRO_MENU_CONNECTING || g_window == METRO_MENU_SEARCH) {
        static const int k_find_note[] = { [MTRS_FIND_ABSENT] = METRO_NOTE_CODE_ABSENT, [MTRS_FIND_BUSY] = METRO_NOTE_CODE_BUSY,
            [MTRS_FIND_TRIES] = METRO_NOTE_CODE_TRIES, [MTRS_FIND_EDITION] = METRO_NOTE_CODE_EDITION, [MTRS_FIND_ELSEWHERE] = METRO_NOTE_CODE_ELSEWHERE };
        const int searching = g_window == METRO_MENU_SEARCH, back = searching ? METRO_MENU_CODE : METRO_MENU_CHOICE;
        const int state = metro_net_link_state(), found = metro_net_link_found();
        if (state == MTRS_NO_ANSWER && !g_answered && drop_servers(now_ms()) && connect_servers(now_ms())) {
            psp_log("net: no answer, trying the other servers known\n");
        } else if (state >= MTRS_NO_ANSWER) {
            psp_log("net: no session with the server (%d)\n", state);
            (void)metro_dialog_net_note(state == MTRS_FULL ? METRO_NOTE_FULL : state == MTRS_OTHER_VERSION ? METRO_NOTE_SERVER_VERSION : METRO_NOTE_NO_ANSWER);
            window_back(back);
        } else if (searching && found > MTRS_FIND_FOUND) {
            psp_log("net: no room by this code (%d)\n", found);
            (void)metro_dialog_net_note(k_find_note[found]);
            window_back(back);
        } else if (searching ? found == MTRS_FIND_FOUND : state == MTRS_UP) {
            psp_log(searching ? "net: online, room found by its code\n" : "net: online\n");
            window(METRO_MENU_CLOSED);
            g_netconf = 3;
        }
    }
    psp_ret(0);
}

static void hle_NetconfShutdownStart(void) {
    window(METRO_MENU_CLOSED);
    g_netconf = 4;
    psp_ret(0);
}

static void hle_NetconfGetStatus(void) {
    const uint32_t s = g_netconf;
    if (s == 4) g_netconf = 0;
    psp_ret(s);
}

/* the menus wait with the callback form, the song with the other one (hle_djmax.c ticks there) */
static psp_hle_fn g_wait_cb;
static void hle_WaitVblankStartCB(void) {
    g_wait_cb();
    metro_net_tick();
}

#ifdef METRO_FN_NET_SONGLIST
/* In the room every song is listed: the game hides those whose NM level is above a limit set by the player level (5 and up: none).
 * Only the argument changes; the level itself does not. Both sides must do it (the room sends positions): NET_RULE_ALL_SONGS. */
void METRO_REAL(METRO_FN_NET_SONGLIST)(void);
void METRO_WRAP(METRO_FN_NET_SONGLIST)(void) {
    const int room = g_open && (psp_read32(METRO_SCENE_WORD) == METRO_SCENE_NETWORK_ROOM || psp_read32(METRO_SCENE_NEXT_WORD) == METRO_SCENE_NETWORK_ROOM);
    const uint32_t level = psp_cpu.r[PSP_REG_A2], mode = psp_cpu.r[PSP_REG_A1] & 0xFFu;
    if (room && (int32_t)level < 5) psp_cpu.r[PSP_REG_A2] = 5;
    METRO_REAL(METRO_FN_NET_SONGLIST)();
    if (room) psp_log("net: song list level=%d songs=%u mode=%u\n", (int)level, (unsigned)psp_read32(METRO_NET_LIST_COUNT), (unsigned)mode);
}
#endif

void metro_net_register(void) {
    const char *v = getenv("EMOTIONALSENSE_METRO_NET");
    if (!v || !*v) v = "menu";   /* on by default: nothing opens a socket before the player enters Network */
    if (!strcmp(v, "off")) return;
#ifndef METRO_NET_LIST_COUNT
    psp_log("net: no message table for this edition, network stays off\n");
    return;
#endif
    if (!strcmp(v, "lan")) g_mode = NET_LINK_LAN;
    else if (!strcmp(v, "local")) g_mode = NET_LINK_LOCAL;
    else if (!strcmp(v, "menu")) g_mode = NET_LINK_MENU;
    else {
        psp_log("net: EMOTIONALSENSE_METRO_NET is \"menu\", \"lan\", \"local\" or \"off\", network stays off\n");
        return;
    }
    g_netconf = 0;
    g_server_port = 0;
    if (g_mode == NET_LINK_MENU) {
        own_server();
        const char *list = getenv("EMOTIONALSENSE_METRO_SERVERS");
        g_servers = list && *list ? list : METRO_SERVERS_URL;
        g_list_said = 0;
    }
    g_trace = getenv("EMOTIONALSENSE_METRO_TRACE_NET") != NULL;

#define R(nid, lib, name, fn) psp_hle_register(nid, lib, name, fn)
    R(0x39AF39A6, "sceNet", "sceNetInit", hle_NetInit);
    R(0x281928A9, "sceNet", "sceNetTerm", hle_NetTerm);
    R(0x0BF0A3AE, "sceNet", "sceNetGetLocalEtherAddr", hle_GetLocalEtherAddr);
    R(0x89360950, "sceNet", "sceNetEtherNtostr", hle_EtherNtostr);
    R(0xD27961C9, "sceNet", "sceNetEtherStrton", hle_EtherStrton);
    R(0xE1D621D7, "sceNetAdhoc", "sceNetAdhocInit", hle_ok);
    R(0xA62C6F57, "sceNetAdhoc", "sceNetAdhocTerm", hle_ok);
    R(0x6F92741B, "sceNetAdhoc", "sceNetAdhocPdpCreate", hle_PdpCreate);
    R(0x7F27BB5E, "sceNetAdhoc", "sceNetAdhocPdpDelete", hle_PdpDelete);
    R(0xABED3790, "sceNetAdhoc", "sceNetAdhocPdpSend", hle_PdpSend);
    R(0xDFE53E03, "sceNetAdhoc", "sceNetAdhocPdpRecv", hle_PdpRecv);
    R(0xE26F226E, "sceNetAdhocctl", "sceNetAdhocctlInit", hle_ok);
    R(0x9D689E13, "sceNetAdhocctl", "sceNetAdhocctlTerm", hle_ok);
    /* the game's AdhocCtl handler only reacts to errors, and there is none to report: it is never called */
    R(0x20B317A0, "sceNetAdhocctl", "sceNetAdhocctlAddHandler", hle_ok);
    R(0x6402490B, "sceNetAdhocctl", "sceNetAdhocctlDelHandler", hle_ok);
    R(0xE162CB14, "sceNetAdhocctl", "sceNetAdhocctlGetPeerList", hle_GetPeerList);
    R(0x2A2A1E07, "sceNetAdhocMatching", "sceNetAdhocMatchingInit", hle_ok);
    R(0x7945ECDA, "sceNetAdhocMatching", "sceNetAdhocMatchingTerm", hle_ok);
    R(0xCA5EDA6F, "sceNetAdhocMatching", "sceNetAdhocMatchingCreate", hle_MatchingCreate);
    R(0xF16EAF4F, "sceNetAdhocMatching", "sceNetAdhocMatchingDelete", hle_MatchingDelete);
    R(0x93EF3843, "sceNetAdhocMatching", "sceNetAdhocMatchingStart", hle_MatchingStart);
    R(0x32B156B3, "sceNetAdhocMatching", "sceNetAdhocMatchingStop", hle_MatchingStop);
    R(0x5E3D4B79, "sceNetAdhocMatching", "sceNetAdhocMatchingSelectTarget", hle_MatchingSelectTarget);
    R(0xEA3C6108, "sceNetAdhocMatching", "sceNetAdhocMatchingCancelTarget", hle_MatchingCancelTarget);
    R(0xB58E61B7, "sceNetAdhocMatching", "sceNetAdhocMatchingSetHelloOpt", hle_MatchingSetHelloOpt);
    R(0xC58BCD9E, "sceNetAdhocMatching", "sceNetAdhocMatchingGetMembers", hle_MatchingGetMembers);
    if (g_mode == NET_LINK_MENU) {
        R(0x4DB1E739, "sceUtility", "sceUtilityNetconfInitStart", hle_NetconfInitStart);
        R(0x91E70E35, "sceUtility", "sceUtilityNetconfUpdate", hle_NetconfUpdate);
        R(0xF88155F6, "sceUtility", "sceUtilityNetconfShutdownStart", hle_NetconfShutdownStart);
        R(0x6332AA39, "sceUtility", "sceUtilityNetconfGetStatus", hle_NetconfGetStatus);
    }
#undef R
    g_wait_cb = psp_hle_get(0x46F186C3u);
    if (g_wait_cb) psp_hle_register(0x46F186C3u, "sceDisplay", "sceDisplayWaitVblankStartCB", hle_WaitVblankStartCB);
}
