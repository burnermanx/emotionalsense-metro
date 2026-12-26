/* The packet reader refuses unknown kinds and unexpected sizes. */
#include "../game/net_link.h"

#include <assert.h>
#include <string.h>

int main(void) {
    uint8_t p[NET_PKT_MAX + 1] = { 0 }, data[4 + NET_DATA_MAX + 1] = { 0 };
    net_msg m;
    int n = metro_net_build(p, NL_PDP, 2, data, 4 + NET_DATA_MAX);
    assert(n == NET_PKT_MAX && metro_net_parse(p, (size_t)n, &m) && m.from == 2 && m.len == 4 + NET_DATA_MAX);
    assert(!metro_net_parse(p, (size_t)n - 1, &m));        /* shorter than it says */
    assert(!metro_net_parse(p, (size_t)n + 1, &m));        /* longer than any packet */
    assert(!metro_net_parse(p, NET_HEADER - 1, &m));
    p[0] = 'X';
    assert(!metro_net_parse(p, (size_t)n, &m));
    assert(!metro_net_build(p, 0, 1, NULL, 0) && !metro_net_build(p, NL_PDP + 1, 1, NULL, 0));
    assert(!metro_net_build(p, NL_PING, 0, NULL, 0) && !metro_net_build(p, NL_PING, NET_PLAYERS + 1, NULL, 0));
    assert(!metro_net_build(p, NL_PING, 1, data, 1) && metro_net_build(p, NL_PING, 1, NULL, 0) == NET_HEADER);
    assert(!metro_net_build(p, NL_HELLO, 1, data, NET_OPT_MAX + 1) && metro_net_build(p, NL_HELLO, 1, data, NET_OPT_MAX));
    assert(!metro_net_build(p, NL_PDP, 1, data, 4) && !metro_net_build(p, NL_PDP, 1, data, 4 + NET_DATA_MAX + 1));
    return 0;
}
