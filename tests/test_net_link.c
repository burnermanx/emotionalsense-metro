/* The packet reader refuses another version or edition, unknown kinds and unexpected sizes, and never reads past the packet. */
#include "../game/net_link.h"

#undef NDEBUG   /* the release build keeps these asserts */
#include <assert.h>
#include <stdlib.h>
#include <string.h>

/* xorshift: a fixed seed, so a failure repeats */
static uint32_t rnd(void) {
    static uint32_t x = 0x96969696u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return x;
}

int main(void) {
    uint8_t p[NET_PKT_MAX + 1] = { 0 }, data[NET_PDP_HEAD + NET_DATA_MAX + 1] = { 0 };
    const uint8_t mac[6] = { 2, 0, 0, 1, 0, 9 }, secret[NET_SECRET] = { 1, 2, 3 };
    net_msg m;
#define BUILD(kind, len) metro_net_build(p, 1, kind, mac, secret, data, len)
    int n = BUILD(NL_PDP, NET_PDP_HEAD + NET_DATA_MAX);
    assert(n == NET_PKT_MAX && metro_net_parse(p, (size_t)n, 1, &m) && m.len == NET_PDP_HEAD + NET_DATA_MAX);
    assert(!memcmp(m.mac, mac, 6) && !memcmp(m.secret, secret, NET_SECRET) && m.data == p + NET_HEADER);
    assert(!metro_net_parse(p, (size_t)n - 1, 1, &m));        /* shorter than it says */
    assert(!metro_net_parse(p, (size_t)n + 1, 1, &m));        /* longer than any packet */
    assert(!metro_net_parse(p, NET_HEADER - 1, 1, &m));
    assert(!metro_net_parse(p, (size_t)n, 2, &m));            /* another edition */
    p[4]++; assert(!metro_net_parse(p, (size_t)n, 1, &m)); p[4]--;   /* another version */
    p[6] = NL_ACK + 1; assert(!metro_net_parse(p, (size_t)n, 1, &m));
    p[6] = NL_PDP; p[0] = 'X'; assert(!metro_net_parse(p, (size_t)n, 1, &m));
    assert(!BUILD(0, 0) && !BUILD(NL_ACK + 1, 0));
    assert(!BUILD(NL_PING, 1) && BUILD(NL_PING, 0) == NET_HEADER);
    assert(!BUILD(NL_JOIN, 0) && BUILD(NL_JOIN, NET_SECRET + 1) && !BUILD(NL_JOIN, NET_SECRET) && !BUILD(NL_ACCEPT, NET_SECRET + 1));
    assert(!BUILD(NL_HELLO, 0) && BUILD(NL_HELLO, 1) && BUILD(NL_HELLO, 1 + NET_OPT_MAX) && !BUILD(NL_HELLO, 2 + NET_OPT_MAX));
    /* another version's room notice: said so; anything shorter than the fixed bytes, another edition or kind, or ours is not */
    n = BUILD(NL_HELLO, 1 + NET_OPT_MAX);
    assert(!metro_net_other_version(p, (size_t)n, 1));
    p[4] = NET_VERSION - 1;
    assert(metro_net_other_version(p, (size_t)n, 1) && metro_net_other_version(p, 7, 1) && !metro_net_other_version(p, (size_t)n, 2));
    for (size_t k = 0; k < 7; k++) {   /* each in a buffer of its exact size */
        uint8_t *q = malloc(k ? k : 1);
        assert(q);
        memcpy(q, p, k);
        assert(!metro_net_other_version(q, k, 1));
        free(q);
    }
    p[6] = NL_PDP; assert(!metro_net_other_version(p, (size_t)n, 1));
    /* a room of another edition, this version: the LAN's log says so */
    p[4] = NET_VERSION; p[6] = NL_HELLO;
    assert(metro_net_other_edition(p, (size_t)n, 2) && !metro_net_other_edition(p, (size_t)n, 1) && !metro_net_other_edition(p, 6, 2));
    p[4] = NET_VERSION - 1; assert(!metro_net_other_edition(p, (size_t)n, 2));
    for (int k = NL_PDP; k <= NL_PDPR; k++)
        assert(!BUILD(k, NET_PDP_HEAD) && BUILD(k, NET_PDP_HEAD + 1) && !BUILD(k, NET_PDP_HEAD + NET_DATA_MAX + 1));
    assert(!BUILD(NL_ACK, 0) && !BUILD(NL_ACK, 3) && BUILD(NL_ACK, 2) == NET_HEADER + 2);

    /* a million random and mutated packets, each in a buffer of its exact size (ASan sees a read past it) */
    for (int i = 0; i < 1000000; i++) {
        int len = BUILD(NL_PDP, NET_PDP_HEAD + 1 + (int)(rnd() % NET_DATA_MAX));
        size_t size = rnd() % 4 ? (size_t)len : rnd() % (NET_PKT_MAX + 8);
        uint8_t *q = malloc(size ? size : 1);
        assert(q);
        for (size_t k = 0; k < size; k++) q[k] = i % 3 && k < (size_t)len ? p[k] : (uint8_t)rnd();
        for (unsigned k = rnd() % 4; k && size; k--) q[rnd() % (size < NET_HEADER ? size : NET_HEADER)] ^= (uint8_t)(1u << rnd() % 8);
        if (metro_net_parse(q, size, 1, &m)) assert(size >= NET_HEADER && size <= NET_PKT_MAX && m.len == size - NET_HEADER);
        free(q);
    }
    return 0;
}
