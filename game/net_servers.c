#include "net_servers.h"

#include <string.h>

#define DEPTH_MAX 32   /* of the values we skip (unknown fields) */

typedef struct { const uint8_t *p, *end; } rd;

static void ws(rd *r) {
    while (r->p < r->end && (*r->p == ' ' || *r->p == '\t' || *r->p == '\n' || *r->p == '\r')) r->p++;
}

/* the next byte after blanks is c: take it */
static int take(rd *r, char c) {
    ws(r);
    if (r->p >= r->end || *r->p != (uint8_t)c) return 0;
    r->p++;
    return 1;
}

static int word(rd *r, const char *w) {
    const size_t n = strlen(w);
    ws(r);
    if ((size_t)(r->end - r->p) < n || memcmp(r->p, w, n)) return 0;
    r->p += n;
    return 1;
}

/* A string. out keeps up to cap - 1 characters; anything that is not plain ASCII becomes \1, which no field accepts, and so does the
 * last character of one that does not fit. */
static int string(rd *r, char *out, size_t cap) {
    size_t n = 0;
    int over = 0;
    if (!take(r, '"')) return 0;
    while (r->p < r->end) {
        unsigned c = *r->p++;
        if (c == '"') {
            if (cap) {
                if (over) out[n - 1] = 1;
                out[n] = 0;
            }
            return 1;
        }
        if (c < 0x20) return 0;
        if (c == '\\') {
            if (r->p >= r->end) return 0;
            c = *r->p++;
            if (c == 'u') {
                if (r->end - r->p < 4) return 0;
                c = 0;
                for (int i = 0; i < 4; i++) {
                    const unsigned h = *r->p++;
                    if (h >= '0' && h <= '9') c = c * 16 + h - '0';
                    else if ((h | 32) >= 'a' && (h | 32) <= 'f') c = c * 16 + (h | 32) - 'a' + 10;
                    else return 0;
                }
                if (!c) c = 1;
            } else if (c == 'b' || c == 'f' || c == 'n' || c == 'r' || c == 't') c = 1;
            else if (c != '"' && c != '\\' && c != '/') return 0;
        }
        if (!cap) continue;
        if (n + 1 < cap) out[n++] = (char)(c < 0x80 ? c : 1);
        else over = 1;
    }
    return 0;
}

static int digits(rd *r) {
    const uint8_t *start = r->p;
    while (r->p < r->end && *r->p >= '0' && *r->p <= '9') r->p++;
    return r->p > start;
}

/* any JSON number */
static int number(rd *r) {
    ws(r);
    if (r->p < r->end && *r->p == '-') r->p++;
    if (r->p < r->end && *r->p == '0') r->p++;
    else if (!digits(r)) return 0;
    if (r->p < r->end && *r->p == '.') { r->p++; if (!digits(r)) return 0; }
    if (r->p < r->end && (*r->p | 32) == 'e') {
        r->p++;
        if (r->p < r->end && (*r->p == '+' || *r->p == '-')) r->p++;
        if (!digits(r)) return 0;
    }
    return 1;
}

/* a whole number without sign, fraction or exponent, up to 65535 */
static int integer(rd *r, long *v) {
    ws(r);
    const uint8_t *start = r->p;
    if (!number(r)) return 0;
    *v = 0;
    for (const uint8_t *p = start; p < r->p; p++) {
        if (*p < '0' || *p > '9') return 0;
        *v = *v * 10 + (*p - '0');
        if (*v > 65535) return 0;
    }
    return 1;
}

static int skip(rd *r, int depth) {
    ws(r);
    if (r->p >= r->end || depth > DEPTH_MAX) return 0;
    const char c = (char)*r->p;
    if (c == '"') return string(r, NULL, 0);
    if (c == '{' || c == '[') {
        const char close = c == '{' ? '}' : ']';
        r->p++;
        if (take(r, close)) return 1;
        do {
            if (c == '{' && (!string(r, NULL, 0) || !take(r, ':'))) return 0;
            if (!skip(r, depth + 1)) return 0;
        } while (take(r, ','));
        return take(r, close);
    }
    if (c == 't') return word(r, "true");
    if (c == 'f') return word(r, "false");
    if (c == 'n') return word(r, "null");
    return number(r);
}

/* the next "key": of an object, after its '{' or a value. 1: there is one, 0: the object ended, -1: bad */
static int member(rd *r, int *first, char *key, size_t cap) {
    if (take(r, '}')) return 0;
    if (!*first && !take(r, ',')) return -1;
    *first = 0;
    return string(r, key, cap) && take(r, ':') ? 1 : -1;
}

/* the index of key among names, -1 when unknown, -2 when it came before: a known field is never accepted twice */
static int field(const char *key, const char *const *names, int n, unsigned *seen) {
    for (int i = 0; i < n; i++)
        if (!strcmp(key, names[i])) {
            if (*seen & 1u << i) return -2;
            *seen |= 1u << i;
            return i;
        }
    return -1;
}

static int server(rd *r, metro_server_list *l) {
    static const char *const names[] = { "host", "port" };
    char key[16], host[255] = "";
    long port = 0;
    unsigned seen = 0;
    int first = 1, m;
    if (l->nservers >= METRO_SERVERS_MAX || !take(r, '{')) return 0;
    while ((m = member(r, &first, key, sizeof key)) == 1) {
        const int f = field(key, names, 2, &seen);
        if (f == -2) return 0;
        if (f == 0 ? !string(r, host, sizeof host) : f == 1 ? !integer(r, &port) : !skip(r, 0)) return 0;
    }
    const size_t n = strlen(host);
    if (m || !n || n > 253 || strspn(host, "abcdefghijklmnopqrstuvwxyz0123456789.-") != n || port < 1024) return 0;
    memcpy(l->server[l->nservers].host, host, n + 1);
    l->server[l->nservers++].port = (uint16_t)port;
    return 1;
}

/* a decimal without leading zeros, up to max */
static int part(const char **s, unsigned max, unsigned *v) {
    const char *p = *s;
    *v = 0;
    while (*p >= '0' && *p <= '9' && *v <= max) *v = *v * 10 + (unsigned)(*p++ - '0');
    if (p == *s || *v > max || (**s == '0' && p > *s + 1)) return 0;
    *s = p;
    return 1;
}

static uint32_t mask(unsigned bits) { return bits ? 0xFFFFFFFFu << (32 - bits) : 0; }

/* "a.b.c.d" or "a.b.c.d/n" */
static int block(rd *r, metro_server_list *l) {
    char text[24];
    const char *s = text;
    unsigned v, bits = 32;
    uint32_t ip = 0;
    if (l->nblocked >= METRO_BLOCKED_MAX || !string(r, text, sizeof text)) return 0;
    for (int i = 0; i < 4; i++) {
        if (i && *s++ != '.') return 0;
        if (!part(&s, 255, &v)) return 0;
        ip = ip << 8 | v;
    }
    if (*s == '/') { s++; if (!part(&s, 32, &bits)) return 0; }
    if (*s) return 0;
    l->blocked[l->nblocked].net = ip & mask(bits);
    l->blocked[l->nblocked++].bits = (uint8_t)bits;
    return 1;
}

static int array(rd *r, metro_server_list *l, int (*item)(rd *, metro_server_list *)) {
    if (!take(r, '[')) return 0;
    if (take(r, ']')) return 1;
    do {
        if (!item(r, l)) return 0;
    } while (take(r, ','));
    return take(r, ']');
}

static int list(rd *r, metro_server_list *l) {
    static const char *const names[] = { "format", "servers", "blocked", "private" };
    char key[16];
    long format = 0;
    unsigned seen = 0;
    int first = 1, m;
    if (!take(r, '{')) return 0;
    while ((m = member(r, &first, key, sizeof key)) == 1) {
        switch (field(key, names, 4, &seen)) {
        case -2: return 0;
        case 0: if (!integer(r, &format)) return 0; break;
        case 1: if (!array(r, l, server)) return 0; break;
        case 2: if (!array(r, l, block)) return 0; break;
        case 3: if (word(r, "true")) l->private_ = 1; else if (!word(r, "false")) return 0; break;
        default: if (!skip(r, 0)) return 0;
        }
    }
    ws(r);
    return !m && format == 1 && r->p == r->end;
}

int metro_servers_parse(const uint8_t *data, size_t n, metro_server_list *out) {
    rd r = { data, data + n };
    memset(out, 0, sizeof *out);
    if (n <= METRO_LIST_BYTES && list(&r, out)) return 1;
    memset(out, 0, sizeof *out);
    return 0;
}

#define IP(a, b, c, d) ((uint32_t)(a) << 24 | (b) << 16 | (c) << 8 | (d))

int metro_servers_usable(const metro_server_list *l, uint32_t ip, uint16_t port, int private_) {
    static const struct { uint32_t net; uint8_t bits, home; } k[] = {
        { IP(0, 0, 0, 0), 8, 0 }, { IP(224, 0, 0, 0), 4, 0 }, { IP(240, 0, 0, 0), 4, 0 }, { IP(169, 254, 0, 0), 16, 0 },
        { IP(100, 64, 0, 0), 10, 0 }, { IP(192, 0, 0, 0), 24, 0 }, { IP(192, 0, 2, 0), 24, 0 }, { IP(198, 18, 0, 0), 15, 0 },
        { IP(198, 51, 100, 0), 24, 0 }, { IP(203, 0, 113, 0), 24, 0 },
        { IP(10, 0, 0, 0), 8, 1 }, { IP(172, 16, 0, 0), 12, 1 }, { IP(192, 168, 0, 0), 16, 1 }, { IP(127, 0, 0, 0), 8, 1 },
    };
    if (port < 1024) return 0;
    for (size_t i = 0; i < sizeof k / sizeof *k; i++)
        if ((ip & mask(k[i].bits)) == k[i].net && !(k[i].home && private_)) return 0;
    for (int i = 0; l && i < l->nblocked; i++)
        if ((ip & mask(l->blocked[i].bits)) == l->blocked[i].net) return 0;
    return 1;
}

static int same(net_addr a, net_addr b) { return a.ip == b.ip && a.port == b.port; }

void metro_candidates_add(metro_candidates *m, int reserve, net_addr a) {
    const int k = !!reserve;
    for (int l = 0; l <= k; l++)   /* the reserve never repeats the list */
        for (int i = 0; i < m->n[l]; i++)
            if (same(m->c[l][i].a, a)) return;
    if (m->n[k] >= METRO_SERVERS_MAX) return;
    m->c[k][m->n[k]].a = a;
    m->c[k][m->n[k]++].failed = 0;
}

void metro_candidates_failed(metro_candidates *m, net_addr a, uint32_t now) {
    for (int l = 0; l < 2; l++)
        for (int i = 0; i < m->n[l]; i++)
            if (same(m->c[l][i].a, a)) { m->c[l][i].failed = 1; m->c[l][i].at = now; }
}

int metro_candidates_get(const metro_candidates *m, uint32_t now, net_addr out[2 * METRO_SERVERS_MAX]) {
    int n = 0;
    for (int l = 0; l < 2 && !n; l++)
        for (int i = 0; i < m->n[l]; i++)
            if (!m->c[l][i].failed || now - m->c[l][i].at >= METRO_FAILED_MS) out[n++] = m->c[l][i].a;
    for (int l = 0; l < 2 && !n; l++) {
        for (int i = 0; i < m->n[0]; i++) out[n++] = m->c[0][i].a;
        for (int i = 0; i < m->n[1]; i++) out[n++] = m->c[1][i].a;
    }
    return n;
}
