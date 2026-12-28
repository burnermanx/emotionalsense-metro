#include "net_servers.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

static metro_server_list l;

/* parsed from a copy of the exact size, so that AddressSanitizer sees a read past the end */
static int parse_n(const char *s, size_t n) {
    uint8_t *p = malloc(n ? n : 1);
    memcpy(p, s, n);
    const int ok = metro_servers_parse(p, n, &l);
    free(p);
    return ok;
}
static int parse(const char *s) { return parse_n(s, strlen(s)); }

/* head, count items separated by commas, tail */
static int many(const char *head, const char *item, int count, const char *tail) {
    static char buf[1 << 17];
    size_t n = (size_t)sprintf(buf, "%s", head);
    for (int i = 0; i < count; i++) n += (size_t)sprintf(buf + n, "%s%s", i ? "," : "", item);
    n += (size_t)sprintf(buf + n, "%s", tail);
    return parse_n(buf, n);
}

#define GOOD "{\"format\": 1, \"new\": true, \"servers\": [{\"host\": \"one.example.org\", \"port\": 47310}], " \
             "\"blocked\": [\"93.184.216.7\", \"45.33.0.0/16\"]}"
#define IP(a, b, c, d) ((uint32_t)(a) << 24 | (b) << 16 | (c) << 8 | (d))

static void test_parse(void) {
    CHECK(parse(GOOD) && l.nservers == 1 && l.nblocked == 2 && !l.private_);
    CHECK(!strcmp(l.server[0].host, "one.example.org") && l.server[0].port == 47310);
    CHECK(!metro_servers_usable(&l, IP(93, 184, 216, 7), 47310, 0) && !metro_servers_usable(&l, IP(45, 33, 9, 9), 47310, 0));
    CHECK(metro_servers_usable(&l, IP(93, 184, 216, 8), 47310, 0));
    CHECK(parse("{\"format\":1}") && !l.nservers);
    CHECK(parse("{\"format\":1,\"private\":true}") && l.private_);
    CHECK(parse(" {\"format\":1,\"x\":{\"a\":[1,-2.5e+3,null,false,\"\\ud800\\n\"]}} \r\n"));

    static const char *const bad[] = {
        "", "{", "{\"format\":1} x", "{\"format\":2}", "{}", "[]",
        "{\"format\":1,\"servers\":[{\"host\":\"A.org\",\"port\":2000}]}",
        "{\"format\":1,\"servers\":[{\"port\":2000}]}",
        "{\"format\":1,\"servers\":[{\"host\":\"a/b\",\"port\":2000}]}",
        "{\"format\":1,\"servers\":[{\"host\":\"a\",\"port\":53}]}",
        "{\"format\":1,\"servers\":[{\"host\":\"a\",\"port\":65536}]}",
        "{\"format\":1,\"servers\":[{\"host\":\"a\",\"port\":99999999999999999999}]}",
        "{\"format\":1,\"servers\":[{\"host\":\"a\",\"port\":-2000}]}",
        "{\"format\":1,\"servers\":[{\"host\":\"a\",\"port\":+2000}]}",
        "{\"format\":1,\"servers\":[{\"host\":\"a\",\"port\":2000.0}]}",
        "{\"format\":1,\"servers\":[{\"host\":\"a\",\"port\":2e3}]}",
        "{\"format\":1,\"servers\":[{\"host\":\"a\",\"port\":02000}]}",
        "{\"format\":1,\"servers\":[{\"host\":\"a\",\"port\":\"2000\"}]}",
        "{\"format\":1,\"servers\":[{\"host\":\"a\",\"host\":\"b\",\"port\":2000}]}",
        "{\"format\":1,\"servers\":[null]}",
        "{\"format\":1,\"servers\":null}",
        "{\"format\":1,\"servers\":[{\"host\":\"a\",\"port\":2000},]}",
        "{\"format\":1,\"blocked\":[\"example.org\"]}",
        "{\"format\":1,\"blocked\":[\"::1\"]}",
        "{\"format\":1,\"blocked\":[\"1.2.3\"]}",
        "{\"format\":1,\"blocked\":[\"01.2.3.4\"]}",
        "{\"format\":1,\"blocked\":[\"1.2.3.256\"]}",
        "{\"format\":1,\"blocked\":[\"1.2.3.4/33\"]}",
        "{\"format\":1,\"blocked\":[\"1.2.3.4/\"]}",
        "{\"format\":1,\"blocked\":[\"1.2.3.4 \"]}",
        "{\"format\":1,\"blocked\":[\"1.2.3.4\\u0000x\"]}",
        "{\"format\":1,\"blocked\":[\"123.123.123.123/32xxxxxxxx\"]}",
        "{\"format\":1,\"format\":1}", "{\"format\":2,\"format\":1}",
        "{\"format\":1.0}", "{\"format\":-1}", "{\"format\":true}", "{\"format\":1,\"private\":1}",
        "{\"format\":1,\"x\":\"a\nb\"}", "{\"format\":1,\"x\":\"\\q\"}", "{\"format\":1,\"x\":\"\\u12g4\"}", "{\"format\":1,}",
        "\xef\xbb\xbf{\"format\":1}",
    };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++)
        if (parse(bad[i]) || l.nservers || l.nblocked) { printf("FAIL: accepted %s\n", bad[i]); fails++; }
    CHECK(!parse_n("{\"format\":1}\0", 13));

    /* escapes: the same letters written another way */
    CHECK(parse("{\"form\\u0061t\":1,\"servers\":[{\"host\":\"\\u0061.b\",\"port\":1024}]}") && !strcmp(l.server[0].host, "a.b"));
    CHECK(!parse("{\"format\":1,\"servers\":[{\"host\":\"\\u00e9\",\"port\":1024}]}"));
    CHECK(!parse("{\"format\":1,\"servers\":[{\"host\":\"\xc3\xa9\",\"port\":1024}]}"));
    CHECK(parse("{\"format\":1,\"\xc3\xa9\":\"\xc3\xa9\",\"blocked\":[\"1.2.3.4\\/8\"]}") && l.nblocked == 1);

    /* cut at every byte */
    for (size_t n = 0; n < strlen(GOOD); n++) CHECK(!parse_n(GOOD, n));

    /* limits */
    const char *srv = "{\"host\":\"a\",\"port\":2000}";
    CHECK(many("{\"format\":1,\"servers\":[", srv, 32, "]}") && l.nservers == 32);
    CHECK(!many("{\"format\":1,\"servers\":[", srv, 33, "]}"));
    CHECK(many("{\"format\":1,\"blocked\":[", "\"1.2.3.4\"", 1024, "]}") && l.nblocked == 1024);
    CHECK(!many("{\"format\":1,\"blocked\":[", "\"1.2.3.4\"", 1025, "]}"));
    char host[300];
    memset(host, 'a', sizeof host);
    char text[400];
    for (int n = 253; n <= 260; n++) {
        snprintf(text, sizeof text, "{\"format\":1,\"servers\":[{\"host\":\"%.*s\",\"port\":2000}]}", n, host);
        CHECK(parse(text) == (n == 253));
    }
    static char big[METRO_LIST_BYTES + 2];
    memset(big, ' ', sizeof big);
    memcpy(big, "{\"format\":1}", 12);
    CHECK(parse_n(big, METRO_LIST_BYTES));
    CHECK(!parse_n(big, METRO_LIST_BYTES + 1));
    CHECK(!many("{\"format\":1,\"x\":", "[", 1, ""));
    static char deep[30000];
    size_t n = (size_t)sprintf(deep, "{\"format\":1,\"x\":");
    memset(deep + n, '[', 10000);
    memset(deep + n + 10000, ']', 10000);
    deep[n + 20000] = '}';
    CHECK(!parse_n(deep, n + 20001));
}

static void test_usable(void) {
    static const struct { uint32_t first, last; int home; } r[] = {
        { IP(0, 0, 0, 0), IP(0, 255, 255, 255), 0 }, { IP(224, 0, 0, 0), IP(239, 255, 255, 255), 0 },
        { IP(240, 0, 0, 0), IP(255, 255, 255, 255), 0 }, { IP(169, 254, 0, 0), IP(169, 254, 255, 255), 0 },
        { IP(100, 64, 0, 0), IP(100, 127, 255, 255), 0 }, { IP(192, 0, 0, 0), IP(192, 0, 0, 255), 0 },
        { IP(192, 0, 2, 0), IP(192, 0, 2, 255), 0 }, { IP(198, 18, 0, 0), IP(198, 19, 255, 255), 0 },
        { IP(198, 51, 100, 0), IP(198, 51, 100, 255), 0 }, { IP(203, 0, 113, 0), IP(203, 0, 113, 255), 0 },
        { IP(10, 0, 0, 0), IP(10, 255, 255, 255), 1 }, { IP(172, 16, 0, 0), IP(172, 31, 255, 255), 1 },
        { IP(192, 168, 0, 0), IP(192, 168, 255, 255), 1 }, { IP(127, 0, 0, 0), IP(127, 255, 255, 255), 1 },
    };
    for (size_t i = 0; i < sizeof r / sizeof *r; i++) {
        CHECK(!metro_servers_usable(NULL, r[i].first, 47310, 0) && !metro_servers_usable(NULL, r[i].last, 47310, 0));
        CHECK(metro_servers_usable(NULL, r[i].first, 47310, 1) == r[i].home && metro_servers_usable(NULL, r[i].last, 47310, 1) == r[i].home);
    }
    static const uint32_t ok[] = { IP(1, 0, 0, 0), IP(1, 1, 1, 1), IP(9, 255, 255, 255), IP(11, 0, 0, 0), IP(93, 184, 216, 34),
        IP(100, 63, 255, 255), IP(100, 128, 0, 0), IP(126, 255, 255, 255), IP(128, 0, 0, 0), IP(172, 15, 255, 255), IP(172, 32, 0, 0),
        IP(192, 0, 1, 0), IP(192, 0, 3, 0), IP(192, 167, 255, 255), IP(192, 169, 0, 0), IP(198, 17, 255, 255), IP(198, 20, 0, 0),
        IP(223, 255, 255, 255) };
    for (size_t i = 0; i < sizeof ok / sizeof *ok; i++) CHECK(metro_servers_usable(NULL, ok[i], 47310, 0));
    CHECK(!metro_servers_usable(NULL, ok[1], 0, 1) && !metro_servers_usable(NULL, ok[1], 1023, 1) && metro_servers_usable(NULL, ok[1], 1024, 0));
    CHECK(parse("{\"format\":1,\"blocked\":[\"0.0.0.0/0\"]}") && !metro_servers_usable(&l, ok[1], 47310, 1));
}

static void test_candidates(void) {
    static metro_candidates m;
    net_addr out[METRO_SERVERS_MAX], a = { 1, 2000 }, b = { 2, 2000 };
    CHECK(!metro_candidates_get(&m, 0, out));
    metro_candidates_add(&m, a);
    metro_candidates_add(&m, b);
    metro_candidates_add(&m, a);
    CHECK(metro_candidates_get(&m, 0, out) == 2 && out[0].ip == 1 && out[1].ip == 2);
    const uint32_t t = 0xFFFFFF00u;   /* the clock wraps */
    metro_candidates_failed(&m, a, t);
    CHECK(metro_candidates_get(&m, t + 1, out) == 1 && out[0].ip == 2);
    metro_candidates_failed(&m, b, t);
    CHECK(metro_candidates_get(&m, t + 1, out) == 2 && out[0].ip == 1 && out[1].ip == 2);
    CHECK(metro_candidates_get(&m, t + METRO_FAILED_MS, out) == 2);
    for (uint32_t i = 0; i < 40; i++) { net_addr x = { 100 + i, 2000 }; metro_candidates_add(&m, x); }
    CHECK(m.n == METRO_SERVERS_MAX && METRO_SERVERS_MAX == 32);
}

/* a list's mark: only its IPs, whatever the port; its blocks and the forbidden ranges still count */
static void test_listed(void) {
    CHECK(parse("{\"format\":1,\"blocked\":[\"93.184.216.7\"]}") && !l.listed && !l.nip);
    l.ip[0] = IP(8, 8, 8, 8);
    l.ip[1] = IP(93, 184, 216, 7);
    l.ip[2] = IP(10, 0, 0, 1);
    l.nip = 3;
    CHECK(metro_servers_usable(&l, IP(9, 9, 9, 9), 47310, 0));
    l.listed = 1;
    CHECK(!metro_servers_usable(&l, IP(9, 9, 9, 9), 47310, 0));
    CHECK(metro_servers_usable(&l, IP(8, 8, 8, 8), 47310, 0) && metro_servers_usable(&l, IP(8, 8, 8, 8), 61000, 0));
    CHECK(!metro_servers_usable(&l, IP(93, 184, 216, 7), 47310, 0) && !metro_servers_usable(&l, IP(10, 0, 0, 1), 47310, 0));
    l.nip = 0;
    CHECK(!metro_servers_usable(&l, IP(8, 8, 8, 8), 47310, 0));
}

int main(void) {
    test_parse();
    test_usable();
    test_candidates();
    test_listed();
    puts(fails ? "net_servers: FAIL" : "net_servers: OK");
    return !!fails;
}
