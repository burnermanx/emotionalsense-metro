/* The network only fills two fixed queues; the game's code is called from metro_net_tick() alone, on the guest thread that is waiting for
 * the vblank, so it never runs beside itself. */
#include "net_adhoc.h"
#include "net_link.h"
#include "net_msg.h"
#include "edition.h"

#include <psprecomp/dispatch.h>
#include <psprecomp/hle.h>
#include <psprecomp/log.h>
#include <psprecomp/mem.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define ERR_PDP_WOULD_BLOCK 0x80410709u
#define ERR_PDP_NO_SPACE    0x80410400u
#define ERR_ADHOC_ARG       0x80410711u
#define ERR_NOT_READY       0x80410712u

#define HELLO_MS   1000u
#define PING_MS    1000u
#define TIMEOUT_MS 15000u
#define PDP_QUEUE  64
#define EV_QUEUE   32

/* the PSP's matching events */
enum { EV_HELLO = 1, EV_REQUEST, EV_LEAVE, EV_DENY, EV_CANCEL, EV_ACCEPT, EV_ESTABLISHED, EV_TIMEOUT, EV_ERROR, EV_BYE };

static int g_id, g_trace;
static uint32_t g_pdp_port;                    /* 0: no PDP socket */
static struct { uint8_t from, len; uint16_t sport; uint8_t data[NET_DATA_MAX]; } g_pdp[PDP_QUEUE];
static int g_pdp_head, g_pdp_count;

static struct { uint32_t mode, handler, last_hello, last_ping; int created, running, optlen; uint8_t opt[NET_OPT_MAX]; } g_match;
static struct { int member, asked; uint32_t seen; } g_peer[NET_PLAYERS + 1];
static struct { uint8_t event, peer, optlen; uint8_t opt[NET_OPT_MAX]; } g_ev[EV_QUEUE];
static int g_ev_head, g_ev_count;

static uint32_t now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)((uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u);
}

static void trace(const char *what, int peer, const uint8_t *data, int len) {
    if (!g_trace) return;
    char hex[NET_DATA_MAX * 2 + 1] = "";
    for (int i = 0; i < len && i < NET_DATA_MAX; i++) snprintf(hex + i * 2, 3, "%02x", data[i]);
    psp_log("net: t=%u %s peer=%d len=%d %s\n", now_ms(), what, peer, len, hex);
}

static void mac_of(int id, uint32_t dst) {
    const uint8_t mac[6] = { 0x02, 0x00, 0x00, 0x46, 0x19, (uint8_t)id };
    for (uint32_t i = 0; i < 6; i++) psp_write8(dst + i, mac[i]);
}

/* 1..4, 0 for broadcast, -1 for an address that is none of ours */
static int id_of_mac(uint32_t src) {
    uint8_t m[6];
    for (uint32_t i = 0; i < 6; i++) m[i] = (uint8_t)psp_read8(src + i);
    if (!memcmp(m, "\xff\xff\xff\xff\xff\xff", 6)) return 0;
    if (memcmp(m, "\x02\x00\x00\x46\x19", 5) || m[5] < 1 || m[5] > NET_PLAYERS) return -1;
    return m[5];
}

static void push_event(int event, int peer, const uint8_t *opt, int optlen) {
    static const char *const name[] = { "", "HELLO", "REQUEST", "LEAVE", "DENY", "CANCEL", "ACCEPT", "ESTABLISHED", "TIMEOUT", "ERROR", "BYE" };
    trace(name[event], peer, opt, optlen);
    if (g_ev_count == EV_QUEUE) { psp_log("net: event queue full, %s dropped\n", name[event]); return; }
    int i = (g_ev_head + g_ev_count++) % EV_QUEUE;
    g_ev[i].event = (uint8_t)event;
    g_ev[i].peer = (uint8_t)peer;
    g_ev[i].optlen = (uint8_t)optlen;
    if (optlen) memcpy(g_ev[i].opt, opt, (size_t)optlen);
}

static void refused(const char *what, int peer, int type, const char *why) {
    static int lines;   /* a hostile peer must not fill the log */
    if (lines >= 20) return;
    psp_log("net: %s from peer %d refused, type %02x: %s%s\n", what, peer, type & 0xFFFF, why, ++lines == 20 ? " (no more lines)" : "");
}

/* NULL when the game may read the packet at the head of the queue, with the limits of this moment */
static const char *check_head(int *type) {
    *type = -1;
#ifdef METRO_NET_LIST_COUNT
    const net_limits lim = { psp_read32(METRO_NET_LIST_COUNT), psp_read32(METRO_NET_SONG_COUNT), 0 };
    uint8_t mac[6] = { 0x02, 0x00, 0x00, 0x46, 0x19, g_pdp[g_pdp_head].from };
    return metro_net_msg_check(g_pdp[g_pdp_head].data, g_pdp[g_pdp_head].len, g_match.mode == 1 ? NET_GUEST : NET_OWNER, mac, &lim, type);
#else
    return "no table";
#endif
}

static void pdp_pop(void) {
    g_pdp_head = (g_pdp_head + 1) % PDP_QUEUE;
    g_pdp_count--;
}

static void receive(void) {
    uint8_t pkt[NET_PKT_MAX + 1];
    net_msg m;
    for (int budget = 256; budget > 0 && metro_net_link_recv(&m, pkt); budget--) {
        g_peer[m.from].seen = now_ms();
        if (m.kind == NL_PDP) {
            uint32_t sport = m.data[0] | (uint32_t)m.data[1] << 8, dport = m.data[2] | (uint32_t)m.data[3] << 8;
            if (!g_pdp_port || dport != g_pdp_port) continue;
            trace("recv", m.from, m.data + 4, m.len - 4);
            if (g_pdp_count == PDP_QUEUE) { psp_log("net: PDP queue full, packet dropped\n"); continue; }
            int i = (g_pdp_head + g_pdp_count++) % PDP_QUEUE;
            g_pdp[i].from = m.from;
            g_pdp[i].sport = (uint16_t)sport;
            g_pdp[i].len = (uint8_t)(m.len - 4);
            memcpy(g_pdp[i].data, m.data + 4, (size_t)(m.len - 4));
            continue;
        }
        if (!g_match.running) continue;
        switch (m.kind) {
        case NL_HELLO:
            if (g_match.mode == 2) {
                const char *why = metro_net_hello_check(m.data, m.len);
                if (why) refused("room notice", m.from, -1, why);
                else push_event(EV_HELLO, m.from, m.data, m.len);
            }
            break;
        case NL_JOIN:
            if (g_match.mode == 1 && !g_peer[m.from].member) push_event(EV_REQUEST, m.from, NULL, 0);
            break;
        case NL_ACCEPT:
            if (g_match.mode == 2 && g_peer[m.from].asked) {
                g_peer[m.from].member = 1;
                push_event(EV_ACCEPT, m.from, NULL, 0);
                push_event(EV_ESTABLISHED, m.from, NULL, 0);
            }
            break;
        case NL_CANCEL:
            g_peer[m.from].member = g_peer[m.from].asked = 0;
            push_event(g_match.mode == 2 ? EV_DENY : EV_CANCEL, m.from, NULL, 0);
            break;
        case NL_BYE:
            if (g_peer[m.from].member) {
                g_peer[m.from].member = g_peer[m.from].asked = 0;
                push_event(EV_BYE, m.from, NULL, 0);
            }
            break;
        default: break;   /* NL_PING only refreshes `seen` */
        }
    }
}

/* handler(matchingId, event, mac*, optLen, opt*), the two buffers below the caller's stack */
static void call_handler(int event, int peer, const uint8_t *opt, int optlen) {
    if (!g_match.handler || !psp_lookup(g_match.handler)) return;
    psp_cpu_state saved = psp_cpu;
    uint32_t mac = (psp_cpu.r[PSP_REG_SP] - 256u) & ~15u, data = mac + 16u;
    mac_of(peer, mac);
    if (g_trace) psp_log("net: handler(%d) peer=%d\n", event, peer);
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

void metro_net_tick(void) {
    static int busy;
    if (!g_id || busy) return;
    busy = 1;
    receive();
    uint32_t t = now_ms();
    if (g_match.running) {
        if (g_match.mode == 1 && t - g_match.last_hello >= HELLO_MS) {
            g_match.last_hello = t;
            metro_net_link_send(0, NL_HELLO, g_match.opt, g_match.optlen);
        }
        for (int i = 1; i <= NET_PLAYERS; i++) {
            if (!g_peer[i].member) continue;
            if (t - g_match.last_ping >= PING_MS) metro_net_link_send(i, NL_PING, NULL, 0);
            if (t - g_peer[i].seen > TIMEOUT_MS) {
                g_peer[i].member = g_peer[i].asked = 0;
                push_event(EV_TIMEOUT, i, NULL, 0);
            }
        }
        if (t - g_match.last_ping >= PING_MS) g_match.last_ping = t;
    }
    /* what was queued when we started; anything a handler causes waits for the next vblank */
    for (int n = g_ev_count; n > 0 && g_ev_count; n--) {
        int i = g_ev_head;
        uint8_t opt[NET_OPT_MAX];
        int event = g_ev[i].event, peer = g_ev[i].peer, optlen = g_ev[i].optlen;
        memcpy(opt, g_ev[i].opt, sizeof opt);
        g_ev_head = (g_ev_head + 1) % EV_QUEUE;
        g_ev_count--;
        call_handler(event, peer, opt, optlen);
    }
    busy = 0;
}

/* ---- sceNet, sceNetAdhoc, sceNetAdhocctl --------------------------------- */

static void hle_ok(void) { psp_ret(0); }

static void hle_GetLocalEtherAddr(void) {
    if (psp_arg(0)) mac_of(g_id, psp_arg(0));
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
    int to = psp_arg(1) ? id_of_mac(psp_arg(1)) : -1;
    if (!g_pdp_port) { psp_ret(ERR_NOT_READY); return; }
    if (to < 0 || !src || len < 1 || len > NET_DATA_MAX) {
        psp_log("net: PdpSend refused (peer %d, len %u)\n", to, (unsigned)len);
        psp_ret(ERR_ADHOC_ARG);
        return;
    }
    uint8_t buf[4 + NET_DATA_MAX] = { (uint8_t)g_pdp_port, (uint8_t)(g_pdp_port >> 8), (uint8_t)dport, (uint8_t)(dport >> 8) };
    for (uint32_t i = 0; i < len; i++) buf[4 + i] = (uint8_t)psp_read8(src + i);
    trace("send", to, buf + 4, (int)len);
    metro_net_link_send(to, NL_PDP, buf, (int)len + 4);
    psp_ret(0);
}

static void hle_PdpRecv(void) {         /* (id, mac*, port*, buf, len*, timeout, nonblock): the game always asks without blocking */
    uint32_t mac = psp_arg(1), port = psp_arg(2), dst = psp_arg(3), plen = psp_arg(4);
    if (!g_pdp_port) { psp_ret(ERR_NOT_READY); return; }
    receive();
    for (const char *why; g_pdp_count; pdp_pop()) {
        int type;
        if (!(why = check_head(&type))) break;
        refused("packet", g_pdp[g_pdp_head].from, type, why);
    }
    if (!g_pdp_count) { psp_ret(ERR_PDP_WOULD_BLOCK); return; }
    if (!dst || !plen) { psp_ret(ERR_ADHOC_ARG); return; }
    uint32_t len = g_pdp[g_pdp_head].len;
    if (psp_read32(plen) < len) { psp_write32(plen, len); psp_ret(ERR_PDP_NO_SPACE); return; }
    for (uint32_t i = 0; i < len; i++) psp_write8(dst + i, g_pdp[g_pdp_head].data[i]);
    psp_write32(plen, len);
    if (mac) mac_of(g_pdp[g_pdp_head].from, mac);
    if (port) psp_write16(port, g_pdp[g_pdp_head].sport);
    pdp_pop();
    psp_ret(0);
}

/* SceNetAdhocctlPeerInfo: next, nickname[128], mac[6], padding, ip, last_recv(u64): 152 bytes */
static void hle_GetPeerList(void) {     /* (int *buflen, buf) */
    uint32_t plen = psp_arg(0), dst = psp_arg(1), t = now_ms(), n = 0, cap;
    if (!plen) { psp_ret(ERR_ADHOC_ARG); return; }
    receive();
    cap = dst ? psp_read32(plen) / 152u : NET_PLAYERS;
    for (int i = 1; i <= NET_PLAYERS && n < cap; i++) {
        if (i == g_id || !g_peer[i].seen || t - g_peer[i].seen > TIMEOUT_MS) continue;
        if (dst) {
            uint32_t e = dst + n * 152u;
            for (uint32_t k = 0; k < 152; k++) psp_write8(e + k, 0);
            mac_of(i, e + 132);
            if (n) psp_write32(e - 152u, e);
        }
        n++;
    }
    psp_write32(plen, n * 152u);
    psp_ret(0);
}

/* ---- sceNetAdhocMatching ------------------------------------------------- */

static void match_stop(void) {
    if (g_match.running) trace("matching stop", 0, NULL, 0);
    if (g_match.running)
        for (int i = 1; i <= NET_PLAYERS; i++)
            if (g_peer[i].member) metro_net_link_send(i, NL_BYE, NULL, 0);
    for (int i = 1; i <= NET_PLAYERS; i++) g_peer[i].member = g_peer[i].asked = 0;
    g_match.running = 0;
    g_ev_head = g_ev_count = 0;
}

static void set_opt(uint32_t len, uint32_t src) {
    if (len > NET_OPT_MAX || (len && !src)) len = 0;
    for (uint32_t i = 0; i < len; i++) g_match.opt[i] = (uint8_t)psp_read8(src + i);
    g_match.optlen = (int)len;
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
    if (!g_match.created) { psp_ret(ERR_NOT_READY); return; }
    set_opt(psp_arg(5), psp_arg(6));
    g_match.running = 1;
    trace("matching start", 0, g_match.opt, g_match.optlen);
    g_match.last_hello = g_match.last_ping = 0;
    psp_ret(0);
}

static void hle_MatchingStop(void) { match_stop(); psp_ret(0); }
static void hle_MatchingDelete(void) { match_stop(); g_match.created = 0; g_match.handler = 0; psp_ret(0); }

static void hle_MatchingSetHelloOpt(void) { set_opt(psp_arg(1), psp_arg(2)); psp_ret(0); }

static void hle_MatchingSelectTarget(void) {   /* (id, mac, optLen, opt): a child asks to join, a parent accepts */
    int to = psp_arg(1) ? id_of_mac(psp_arg(1)) : -1;
    if (!g_match.running || to <= 0) { psp_ret(ERR_ADHOC_ARG); return; }
    g_peer[to].seen = now_ms();
    if (g_match.mode == 1) {
        g_peer[to].member = 1;
        metro_net_link_send(to, NL_ACCEPT, NULL, 0);
        push_event(EV_ESTABLISHED, to, NULL, 0);
    } else {
        g_peer[to].asked = 1;
        metro_net_link_send(to, NL_JOIN, NULL, 0);
    }
    psp_ret(0);
}

static void hle_MatchingCancelTarget(void) {
    int to = psp_arg(1) ? id_of_mac(psp_arg(1)) : -1;
    if (to <= 0) { psp_ret(ERR_ADHOC_ARG); return; }
    g_peer[to].member = g_peer[to].asked = 0;
    metro_net_link_send(to, NL_CANCEL, NULL, 0);
    psp_ret(0);
}

/* SceNetAdhocMatchingMember: next, mac[6], padding: 12 bytes. Ourselves first, then the established peers. */
static void hle_MatchingGetMembers(void) {   /* (id, int *size, buf) */
    uint32_t psize = psp_arg(1), dst = psp_arg(2);
    if (!g_match.running || !psize) { psp_ret(ERR_NOT_READY); return; }
    int ids[NET_PLAYERS + 1], n = 0;
    ids[n++] = g_id;
    for (int i = 1; i <= NET_PLAYERS; i++)
        if (g_peer[i].member) ids[n++] = i;
    if (n == 1 && g_match.mode == 2) n = 0;
    if (dst) {
        if ((uint32_t)n > psp_read32(psize) / 12u) n = (int)(psp_read32(psize) / 12u);
        for (int k = 0; k < n; k++) {
            uint32_t e = dst + (uint32_t)k * 12u;
            psp_write32(e, k + 1 < n ? e + 12u : 0u);
            mac_of(ids[k], e + 4);
            psp_write16(e + 10, 0);
        }
    }
    psp_write32(psize, (uint32_t)n * 12u);
    psp_ret(0);
}

/* the menus wait with the callback form, the song with the other one (hle_djmax.c ticks there) */
static psp_hle_fn g_wait_cb;
static void hle_WaitVblankStartCB(void) {
    g_wait_cb();
    metro_net_tick();
}

void metro_net_register(void) {
    const char *id = getenv("EMOTIONALSENSE_METRO_NET_ID");
    if (!id || !*id) return;
#ifndef METRO_NET_LIST_COUNT
    psp_log("net: no message table for this edition, network stays off\n");
    return;
#endif
    int n = atoi(id);
    if (n < 1 || n > NET_PLAYERS || !metro_net_link_open(n)) {
        psp_log("net: EMOTIONALSENSE_METRO_NET_ID=%s not usable, network stays off\n", id);
        return;
    }
    g_id = n;
    g_trace = getenv("EMOTIONALSENSE_METRO_TRACE_NET") != NULL;
    psp_log("net: instance %d on 127.0.0.1\n", n);

#define R(nid, lib, name, fn) psp_hle_register(nid, lib, name, fn)
    R(0x39AF39A6, "sceNet", "sceNetInit", hle_ok);
    R(0x281928A9, "sceNet", "sceNetTerm", hle_ok);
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
#undef R
    g_wait_cb = psp_hle_get(0x46F186C3u);
    if (g_wait_cb) psp_hle_register(0x46F186C3u, "sceDisplay", "sceDisplayWaitVblankStartCB", hle_WaitVblankStartCB);
}
