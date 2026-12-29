/* What the rival's packets do to the state in net_adhoc.c. The file is compiled whole into this test; the game, the window and the wire are
 * stubs. The CE's and the BS's addresses are real, the memory behind them is made up. tests/fuzz_net.c (FUZZ_ADHOC) includes this file for
 * the same world, with its own wire in and no tests. */
#include <time.h>
#include <stdint.h>

static uint32_t g_clock = 1000000u;
static int test_clock(clockid_t c, struct timespec *t) {
    (void)c;
    t->tv_sec = g_clock / 1000u;
    t->tv_nsec = (long)(g_clock % 1000u) * 1000000l;
    return 0;
}
#define clock_gettime test_clock
#include "../game/net_adhoc.c"

#undef NDEBUG
#include <assert.h>

/* ---- the game ---- */
static uint8_t g_ram[0x400000], g_watch[0x400], g_link_state;
static uint32_t g_count[0x400];
psp_mem_fast_t psp_mem_fast = { .mod = g_ram, .mod_size = sizeof g_ram, .mod_pages = 0x400, .wt_watched = g_watch, .wt_count = g_count };
psp_cpu_state psp_cpu;
void *psp_mem_ptr(uint32_t a, uint32_t n) { return a < sizeof g_ram && n <= sizeof g_ram - a ? g_ram + a : NULL; }
uint8_t psp_read8_slow(uint32_t a) { (void)a; return 0; }
uint32_t psp_read32_slow(uint32_t a) { (void)a; return 0; }
void psp_write8_slow(uint32_t a, uint8_t v) { (void)a; (void)v; }
void psp_write16_slow(uint32_t a, uint16_t v) { (void)a; (void)v; }
void psp_write32_slow(uint32_t a, uint32_t v) { (void)a; (void)v; }
void psp_log(const char *f, ...) { (void)f; }
const char *psp_str(uint32_t a, char *d, size_t n) { (void)a; (void)n; return d; }
psp_fn_t psp_lookup(uint32_t a) { (void)a; return 0; }
void psp_call_from_host(uint32_t a) { (void)a; }
uint64_t psp_display_vblanks(void) { return 100; }
psp_hle_fn psp_hle_get(uint32_t nid) { (void)nid; return 0; }
void psp_hle_register(uint32_t nid, const char *l, const char *n, psp_hle_fn f) { (void)nid; (void)l; (void)n; (void)f; }
void METRO_REAL(METRO_FN_NET_BONUS)(void) {}
void METRO_REAL(METRO_FN_NET_SONGLIST)(void) {}

/* ---- the window, the options, the list ---- */
void metro_dialog_net_code(const char *c) { (void)c; }
void metro_dialog_net_disc(int on) { (void)on; }
void metro_dialog_net_menu(int s) { (void)s; }
int metro_dialog_net_note(int n) { (void)n; return 1; }
int metro_dialog_net_answer(void) { return 0; }
void metro_dialog_net_rtt(int ms) { (void)ms; }
const char *metro_dialog_net_typed(void) { return ""; }
const char *metro_dialog_root(void) { return ""; }
int es_json_set(const char *r, const char *k, const char *v) { (void)r; (void)k; (void)v; return 0; }
unsigned metro_link_charts_rules(void) { return 0; }
void metro_link_charts_room(int d) { (void)d; }
int metro_rival_lane_mine(net_lane_mine *m, uint8_t *k, uint16_t *t) { (void)m; (void)k; (void)t; return 0; }
int metro_netlist_start(const char *s, const char *r) { (void)s; (void)r; return 0; }
const metro_netlist *metro_netlist_get(void) { return NULL; }
static metro_net_options g_o;
const metro_net_options *metro_net_opts(void) { return &g_o; }
void metro_net_opts_reload(void) {}
const char *metro_net_opts_server(void) { return ""; }
const char *metro_net_opts_dest(void) { return "list"; }

/* ---- the wire ---- */
int metro_net_link_open(int m, uint8_t e) { (void)m; (void)e; return 1; }
int metro_net_link_lan(void) { return 1; }
int metro_net_link_online(const net_addr *s, int n, uint32_t now) { (void)s; (void)n; (void)now; return 1; }
void metro_net_link_blocks(const metro_server_list *l) { (void)l; }
void metro_net_link_entries(const net_addr *s, int n) { (void)s; (void)n; }
net_addr metro_net_link_server(void) { const net_addr a = { 0, 0 }; return a; }
int metro_net_link_winner(int *i, int *t, uint32_t *ms) { (void)i; (void)t; (void)ms; return 0; }
void metro_net_link_offline(uint32_t now) { (void)now; }
void metro_net_link_tick(uint32_t now) { (void)now; }
void metro_net_link_private(int on) { (void)on; }
void metro_net_link_search(const char *c) { (void)c; }
int metro_net_link_by_code(void) { return 0; }
int metro_net_link_found(void) { return 0; }
const char *metro_net_link_code(void) { return ""; }
int metro_net_link_state(void) { return g_link_state; }
int metro_net_link_full(void) { return 0; }
int metro_net_link_alive(const net_addr *a) { (void)a; return !g_link_state; }
void metro_net_link_leave(void) {}
void metro_net_link_drop(const net_addr *a) { (void)a; }
void metro_net_link_close(void) {}
int metro_net_link_random(uint8_t *p, size_t n) { memset(p, 7, n); return 1; }
const uint8_t *metro_net_link_mac(void) { static const uint8_t m[6]; return m; }
int metro_net_link_port(void) { return 0; }
void metro_net_link_send(const net_addr *to, uint8_t k, const uint8_t s[NET_SECRET], const void *d, int len) { (void)to; (void)k; (void)s; (void)d; (void)len; }
#ifndef FUZZ_ADHOC
int metro_net_link_recv(net_msg *o, net_addr *f, uint8_t p[NET_PKT_MAX + 1], const char **why) { (void)o; (void)f; (void)p; *why = NULL; return 0; }
#endif

/* ---- the tests ---- */
static const uint8_t rival[6] = { 2, 1, 1, 1, 1, 1 };
static const net_addr there = { 0x0A000002u, 47301 }, moved = { 0x0A000003u, 47301 };
static uint8_t secret[NET_SECRET] = { 1 }, data[64];

static void reset(int mode) {
    memset(&g_match, 0, sizeof g_match);
    memset(&g_pair, 0, sizeof g_pair);
    memset(g_known, 0, sizeof g_known);
    memset(&g_live, 0, sizeof g_live);
    memset(&g_rel, 0, sizeof g_rel);
    g_match.mode = (uint32_t)mode;
    g_match.running = g_open = 1;
    g_ev_head = g_ev_count = g_pdp_head = g_pdp_count = 0;
    g_online = g_link_state = 0;
}

#ifndef FUZZ_ADHOC
static void control(uint8_t kind, const uint8_t mac[6], uint8_t id) {
    memset(data, 0, sizeof data);
    data[0] = id;
    const net_msg m = { kind, NET_SECRET + 1, mac, g_match.room, data };
    from_stranger(&m, &there);
}

/* a game message of the rival, on the data port 1 */
static void game(const uint8_t *msg, int len) {
    static uint16_t seq;
    uint8_t b[NET_PDP_HEAD + NET_DATA_MAX] = { 0, 0, 1, 0, 1, 0, 200, 0 };   /* number, ports, the game's channel 200 */
    memcpy(b + NET_PDP_HEAD + 2, msg, (size_t)len);
    if (!g_rel.rx && !g_rel.urx) seq = 0;
    b[0] = (uint8_t)seq; b[1] = (uint8_t)(seq >> 8);
    seq++;
    const net_msg m = { NL_PDP, (uint16_t)(NET_PDP_HEAD + 2 + len), g_pair.mac, g_pair.rx, b };
    from_pair(&m);
}

static void member(int mode) {
    reset(mode);
    g_pair.state = P_MEMBER;
    memcpy(g_pair.mac, rival, 6);
    g_pair.addr = there;
    g_pdp_port = 1;
}

/* the game's list holds 16 rooms and a 17th is written at address 0: ours must not forget one before the game does */
static void rooms_outlive_the_game(void) {
    reset(2);
    const net_msg m = { NL_HELLO, 1, rival, secret, data };
    assert(remember(&m, &there, secret));
    g_clock += 10500u;
    assert(known_of(rival));
    g_clock += 1000u;
    assert(!known_of(rival));
    /* the server lost: the rooms stay as long as the game shows them, and the same one may come back elsewhere */
    assert(remember(&m, &there, secret));
    g_online = 1;
    g_link_state = MTRS_NO_ANSWER;
    online_check(g_clock);
    assert(known_of(rival));
    g_link_state = 0;
    assert(remember(&m, &moved, secret));
    assert(known_of(rival)->addr.ip == moved.ip);
}

static void join_and_cancel(void) {
    reset(1);
    for (uint8_t i = 1; i < 30; i++) {
        control(NL_JOIN, rival, i);
        control(NL_CANCEL, rival, 0);
        control(NL_CANCEL, rival, 0);
        control(NL_JOIN, rival, i);   /* a late repeat of the one given up */
        g_clock += 10u;
    }
    assert(g_ev_count == 2 && g_ev[0].event == EV_REQUEST && g_ev[1].event == EV_CANCEL);
    g_clock += HELLO_MS + 1u;
    control(NL_JOIN, rival, 40);
    assert(g_ev_count == 3 && g_ev[2].event == EV_REQUEST);
}

/* a message the game will never read changes nothing either */
static void refused_changes_nothing(void) {
    member(1);
    g_fair.mine[0] = 5;
    uint8_t start[12] = { 0x0C };                        /* only the owner starts a song */
    game(start, sizeof start);
    assert(g_fair.mine[0] == 5);
    uint8_t over[3] = { 0x14 };                          /* a truncated end of match */
    game(over, sizeof over);
    assert(!g_live.over);
}

static void score_never_back(void) {
    member(1);
    uint8_t score[8] = { 0x0F, 0, 1, 0, 200 };
    game(score, sizeof score);
    assert(g_pdp_count == 1);
    score[4] = 100;                                      /* sent before the bonus, arrived after it */
    game(score, sizeof score);
    assert(g_pdp_count == 1);
    score[4] = 201;
    game(score, sizeof score);
    assert(g_pdp_count == 2);
    member(2);                                           /* the next song starts from zero */
    uint8_t start[12] = { 0x0C };
    game(start, sizeof start);
    score[2] = 0;
    score[4] = 1;
    game(score, sizeof score);
    assert(g_pdp_count == 2);
}

int main(void) {
    psp_write32(METRO_NET_SONG_COUNT, 30);
    psp_write32(METRO_NET_LIST_COUNT, 20);
    for (uint32_t i = 0; i < 30 * METRO_NET_LEVELS_STRIDE; i++) psp_write8(METRO_NET_LEVELS + i, 1);
    rooms_outlive_the_game();
    join_and_cancel();
    refused_changes_nothing();
    score_never_back();
    return 0;
}
#endif
