/* Everything from the server is checked for mark, version, exact size, key and every count and length before anything changes. */
#include "net_mtrs.h"

#include <string.h>

#define RESEND_MS  500u
#define PING_MS    1000u
#define LIST_MS    3000u
#define CONNECT_MS 5000u
#define LOST_MS    15000u
#define SILENT_MS  5000u   /* a guest that sends no game packet */
#define HOST_TIMES 6       /* the owner's STATE has no notice: a changed one is simply sent a few times */
#define SEARCH_MS  2000u   /* a wrong code costs a try at the server, a repeated one too */

enum { K_HELLO = 0x01, K_OPEN, K_PING, K_LIST, K_HOST, K_ENTER, K_KICK, K_LEAVE, K_SERVERS, K_MEET, K_DATA = 0x10, K_CHALLENGE = 0x81, K_WELCOME, K_VERSION,
       K_ROOMS, K_STATE, K_ERROR, K_SERVERLIST, K_MOVED };

static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static int due(uint32_t now, uint32_t at) { return (int32_t)(now - at) >= 0; }

static int packet(uint8_t *out, uint8_t kind, const uint8_t key[MTRS_KEY], const void *body, int len) {
    memcpy(out, "MTRS", 4);
    out[4] = 1; out[5] = kind; out[6] = (uint8_t)len; out[7] = (uint8_t)(len >> 8);
    memcpy(out + 8, key, MTRS_KEY);
    if (len) memcpy(out + MTRS_HEADER, body, (size_t)len);
    return MTRS_HEADER + len;
}

void metro_mtrs_start(net_mtrs *s, uint8_t edition, const uint8_t nonce[MTRS_KEY], uint32_t now) {
    const uint32_t num = s->next_num;
    memset(s, 0, sizeof *s);
    s->next_num = num;
    s->status = MTRS_CONNECTING;
    s->edition = edition;
    memcpy(s->nonce, nonce, MTRS_KEY);
    s->start = s->due_connect = now;
}

static int is_code(const char *c, size_t n) {
    if (n < 1 || n > MTRS_CODE_MAX) return 0;
    for (size_t i = 0; i < n; i++)
        if (!c[i] || !strchr("23456789ABCDEFGHJKLMNPQRSTUVWXYZ", c[i])) return 0;
    return 1;
}

/* the code is no longer in use: `result` says why, and the list starts again */
static void drop_code(net_mtrs *s, int result, uint32_t now) {
    s->search = result;
    s->by_id = s->wait = 0;
    if (s->want == MTRS_WANT_SEARCH) s->want = MTRS_WANT_NONE;
    if (!s->find[0]) return;
    s->find[0] = 0;
    memset(s->room, 0, sizeof s->room);
    s->due_list = s->due_req = now;
}

void metro_mtrs_search(net_mtrs *s, const char *code, uint32_t now) {
    const size_t n = code ? strlen(code) : 0;
    if (!code || !is_code(code, n)) { drop_code(s, MTRS_FIND_NONE, now); return; }
    if (s->search == MTRS_FIND_SEARCHING && !strcmp(s->find, code)) return;
    memcpy(s->find, code, n + 1);
    memset(s->room, 0, sizeof s->room);
    s->search = MTRS_FIND_SEARCHING;
    s->want = MTRS_WANT_SEARCH;
    s->asked = 0;
    s->follow = 1;
    s->by_id = s->wait = 0;
    s->joined = 0;
    s->kick = 0;
    s->code[0] = 0;
    s->due_req = now;
}

void metro_mtrs_host(net_mtrs *s, const uint8_t *notice, int len, int priv, uint32_t now) {
    if (len < 1 || len > MTRS_NOTICE_MAX) return;
    s->priv = priv != 0;
    if (s->find[0]) drop_code(s, MTRS_FIND_NONE, now);
    if (s->want == MTRS_WANT_OWN && s->nlen == len && !memcmp(s->notice, notice, (size_t)len)) return;
    if (s->want != MTRS_WANT_OWN) s->kick = 0;
    s->want = MTRS_WANT_OWN;
    memcpy(s->notice, notice, (size_t)len);
    s->nlen = (uint8_t)len;
    s->dirty = HOST_TIMES;
    s->due_req = now;
}

void metro_mtrs_enter(net_mtrs *s, uint32_t room, uint32_t now) {
    if (s->want == MTRS_WANT_GUEST && s->want_room == room) return;
    for (int i = 0; i < MTRS_ROOMS; i++)
        if (s->room[i].num == room && room && !s->room[i].ip) {   /* another server's: metro_mtrs_join() there */
            s->want = MTRS_WANT_GUEST;
            s->want_room = room;
            s->joined = 0;
            s->due_req = now;
            return;
        }
}

void metro_mtrs_join(net_mtrs *s, const mtrs_room *room, uint32_t now) {
    s->room[0] = *room;
    s->room[0].ip = 0;
    s->room[0].port = 0;
    s->room[0].fresh = 0;
    s->want = MTRS_WANT_GUEST;
    s->want_room = room->num;
    s->due_req = now;
}

void metro_mtrs_ticket(net_mtrs *s, const mtrs_room *room, const uint8_t ticket[8], uint32_t now) {
    mtrs_room *r = &s->room[0];
    if (room) {
        for (int i = 0; i < MTRS_ROOMS; i++)
            if (s->room[i].num == room->num) r = &s->room[i];
        *r = *room;
        s->want_room = room->num;
        s->want = MTRS_WANT_GUEST;
        s->joined = 0;
    } else {
        memset(s->room, 0, sizeof s->room);
        s->by_id = 1;
        s->asked = 0;
        s->want = MTRS_WANT_SEARCH;
        s->search = MTRS_FIND_SEARCHING;
    }
    memcpy(r->id, ticket, 8);
    r->ip = 0;
    r->port = 0;
    r->fresh = 0;
    s->wait = 1;
    s->due_req = now;
}

void metro_mtrs_host_id(net_mtrs *s, const uint8_t id[8]) {
    memcpy(s->want_id, id, 8);
    s->has_want_id = 1;
}

void metro_mtrs_give_up(net_mtrs *s, int result, uint32_t now) {
    if (s->find[0]) s->want = MTRS_WANT_NONE;
    drop_code(s, result, now);
}

void metro_mtrs_leave(net_mtrs *s, uint32_t now) {
    if (s->search == MTRS_FIND_SEARCHING) drop_code(s, MTRS_FIND_NONE, now);
    s->wait = 0;
    if (s->want == MTRS_WANT_NONE) return;
    s->want = MTRS_WANT_NONE;
    s->code[0] = 0;
    s->kick = 0;
    s->joined = 0;
    s->due_req = now;
}

void metro_mtrs_kick(net_mtrs *s, uint16_t slot, uint32_t now) {
    if (s->want != MTRS_WANT_OWN || !slot) return;
    s->kick = slot;
    s->due_req = now;
}

static const mtrs_room *room_of(const net_mtrs *s, uint32_t num) {
    for (int i = 0; i < MTRS_ROOMS; i++)
        if (num && s->room[i].num == num) return &s->room[i];
    return NULL;
}

static int enter_id(const net_mtrs *s, const uint8_t id[8], uint8_t *out) {
    uint8_t body[9] = { 0 };
    memcpy(body + 1, id, 8);
    return packet(out, K_ENTER, s->token, body, 9);
}

static int enter_code(const net_mtrs *s, uint8_t *out) {
    if (s->by_id) return enter_id(s, s->room[0].id, out);
    uint8_t body[1 + MTRS_CODE_MAX] = { 1 };
    const size_t n = strlen(s->find);
    memcpy(body + 1, s->find, n);
    return packet(out, K_ENTER, s->token, body, 1 + (int)n);
}

/* what is still different from what is wanted, one request */
static int request(net_mtrs *s, uint8_t *out) {
    if (s->want != MTRS_WANT_OWN) s->dirty = 0;
    if (s->role) {
        const mtrs_room *r = s->want == MTRS_WANT_GUEST ? room_of(s, s->want_room) : NULL;
        const int wrong = s->want == MTRS_WANT_NONE || (s->want == MTRS_WANT_OWN && s->role == 2) ||
                          (s->want == MTRS_WANT_SEARCH && (s->role == 1 || !s->asked)) ||
                          (s->want == MTRS_WANT_GUEST && (s->role == 1 || !r || memcmp(r->id, s->id, 8)));
        if (wrong) {
            return packet(out, K_LEAVE, s->token, s->id, 8);
        }
    }
    if (s->want == MTRS_WANT_OWN) {
        if (s->role == 1 && s->kick) {
            if (s->slot == s->kick) {
                const uint8_t slot[2] = { (uint8_t)s->kick, (uint8_t)(s->kick >> 8) };
                return packet(out, K_KICK, s->token, slot, 2);
            }
            s->kick = 0;
        }
        if (s->role != 1 || s->dirty) {
            uint8_t body[9 + MTRS_NOTICE_MAX] = { (uint8_t)(s->priv | (s->has_want_id ? 2 : 0)) };
            const int at = s->has_want_id ? 9 : 1;   /* bit 1: the id comes before the notice */
            if (s->has_want_id) memcpy(body + 1, s->want_id, 8);
            memcpy(body + at, s->notice, s->nlen);
            if (s->dirty) s->dirty--;
            return packet(out, K_HOST, s->token, body, at + s->nlen);
        }
    } else if (s->want == MTRS_WANT_GUEST && s->role != 2) {
        const mtrs_room *r = room_of(s, s->want_room);
        if (r && (!s->find[0] || s->by_id)) return enter_id(s, r->id, out);
        if (r) return enter_code(s, out);
    } else if (s->want == MTRS_WANT_SEARCH && s->role != 2) {
        s->asked = 1;
        return enter_code(s, out);
    }
    return 0;
}

int metro_mtrs_tick(net_mtrs *s, uint32_t now, uint8_t out[MTRS_SEND_MAX]) {
    if (s->status == MTRS_CONNECTING) {
        if (now - s->start >= CONNECT_MS) { s->status = s->old_version && !s->cookie_got ? MTRS_OTHER_VERSION : MTRS_NO_ANSWER; return 0; }
        if (!due(now, s->due_connect)) return 0;
        if (s->cookie_got == 1) {   /* OPEN and then HELLO, both, so that one loss does not cost a whole turn */
            uint8_t body[MTRS_KEY + 1];
            memcpy(body, s->cookie, MTRS_KEY);
            body[MTRS_KEY] = s->edition;
            s->cookie_got = 2;
            return packet(out, K_OPEN, s->nonce, body, sizeof body);
        }
        s->due_connect = now + RESEND_MS;
        if (s->cookie_got) s->cookie_got = 1;
        static const uint8_t pad[16];
        return packet(out, K_HELLO, s->nonce, pad, sizeof pad);
    }
    if (s->status != MTRS_UP) return 0;
    if (now - s->state_at >= LOST_MS) { s->status = MTRS_LOST; return 0; }
    if (due(now, s->due_ping)) { s->due_ping = now + PING_MS; return packet(out, K_PING, s->token, NULL, 0); }
    if (s->search == MTRS_FIND_FOUND && s->find[0] && s->want == MTRS_WANT_NONE && !s->role && due(now, s->due_list)) {
        s->due_list = now + LIST_MS;   /* the found room's notice is new again, as a listed one */
        if (s->room[0].num) s->room[0].fresh = 1;
    }
    if (s->want == MTRS_WANT_NONE && !s->find[0] && !s->role && due(now, s->due_list)) {
        const uint8_t page = 0;
        s->due_list = now + LIST_MS;
        return packet(out, K_LIST, s->token, &page, 1);
    }
    if (s->want == MTRS_WANT_OWN && s->role == 1 && s->slot && !s->heard && now - s->slot_since >= SILENT_MS) s->kick = s->slot;
    if (due(now, s->due_req)) {
        const int n = request(s, out);
        if (n) s->due_req = now + (s->want == MTRS_WANT_SEARCH && out[5] == K_ENTER ? SEARCH_MS : RESEND_MS);
        return n;
    }
    return 0;
}

static void on_state(net_mtrs *s, const uint8_t *b, uint32_t now) {
    const uint16_t number = le16(b);
    if (s->have_state && (int16_t)(number - s->number) <= 0) return;
    s->have_state = 1;
    s->number = number;
    s->state_at = now;
    const uint8_t role = b[2];
    const uint16_t slot = le16(b + 4);
    if (role == 1 && slot != s->slot) { s->slot_since = now; s->heard = 0; }
    if (role != s->role) s->due_req = now;   /* the next request, if one is left, goes at once */
    s->role = role;
    s->slot = role ? slot : 0;
    memcpy(s->id, b + 6, 8);
    if (s->has_want_id && role == 1 && !memcmp(s->id, s->want_id, 8)) s->has_want_id = 0;   /* made: it is not asked for again */
    if (s->kick && s->slot != s->kick) s->kick = 0;
    s->code[0] = 0;
    if (role == 1 && s->want == MTRS_WANT_OWN && is_code((const char *)b + 15, b[14])) {
        memcpy(s->code, b + 15, b[14]);
        s->code[b[14]] = 0;
    }
    if (s->want == MTRS_WANT_SEARCH) {
        /* we are in: keep the room and get out; it is shown once the server says we are */
        const uint8_t nl = b[15 + b[14]];
        if (role == 2 && s->asked && nl) {
            mtrs_room *r = &s->room[0];
            memcpy(r->id, b + 6, 8);
            if (!++s->next_num) s->next_num = 1;
            r->num = s->next_num;
            r->len = nl;
            memcpy(r->notice, b + 16 + b[14], nl);
            r->fresh = 0;
            s->wait = 0;
            s->want = MTRS_WANT_NONE;
            s->due_req = now;
        }
    } else if (!role && s->search == MTRS_FIND_SEARCHING && s->room[0].num) {   /* not while the search is out on another server */
        s->search = MTRS_FIND_FOUND;
        s->room[0].fresh = 1;
        s->due_list = now + LIST_MS;
    }
    if (s->want == MTRS_WANT_GUEST) {
        const mtrs_room *r = room_of(s, s->want_room);
        const int in = role == 2 && r && !memcmp(r->id, s->id, 8);
        if (in) { s->joined = 1; s->wait = 0; }
        else if (s->joined) metro_mtrs_leave(s, now);   /* removed, or the room closed: never entered again by itself */
    }
}

static int on_rooms(net_mtrs *s, const uint8_t *b, size_t len) {
    if (len < 4 || b[3] > MTRS_ROOMS || b[0]) return MTRS_IN_NONE;
    size_t at = 4;
    for (int i = 0; i < b[3]; i++) {   /* all of it is checked before any of it is kept */
        if (len - at < 15) return MTRS_IN_NONE;
        const size_t n = b[at + 14];
        if (n < 1 || n > MTRS_NOTICE_MAX || len - at - 15 < n) return MTRS_IN_NONE;
        at += 15 + n;
    }
    if (at != len || s->find[0]) return MTRS_IN_NONE;   /* with a code in use, its room is the only one */
    uint8_t listed[MTRS_ROOMS] = { 0 };
    for (int i = 0; i < MTRS_ROOMS; i++) s->room[i].fresh = 0;
    for (int pass = 0; pass < 2; pass++) {   /* the rooms already known keep their entry; then the new ones take what is left */
        at = 4;
        for (int i = 0; i < b[3]; i++, at += 15u + b[at + 14]) {
            const uint8_t *e = b + at;
            uint32_t ip;
            uint16_t port;
            static const uint8_t here[6];
            metro_mtrs_entry(e + 8, 0, &ip, &port);
            if (memcmp(e + 8, here, 6) && !metro_servers_usable(s->blocks, ip, port, s->private_)) continue;
            mtrs_room *r = NULL, *spare = NULL;
            for (int k = 0; k < MTRS_ROOMS; k++) {
                mtrs_room *c = &s->room[k];
                if (c->num && !memcmp(c->id, e, 8)) r = c;
                else if (!listed[k] && !(s->want == MTRS_WANT_GUEST && c->num == s->want_room) && (!spare || (spare->num && !c->num))) spare = c;
            }
            if (!r && pass && spare) {
                r = spare;
                memcpy(r->id, e, 8);
                if (!++s->next_num) s->next_num = 1;
                r->num = s->next_num;
            }
            if (!r) continue;
            listed[r - s->room] = 1;
            r->ip = ip;
            r->port = port;
            r->len = e[14];
            memcpy(r->notice, e + 15, r->len);
            r->fresh = 1;
        }
    }
    return MTRS_IN_ROOMS;
}

int metro_mtrs_input(net_mtrs *s, const uint8_t *p, size_t n, uint32_t now, const uint8_t **data, int *len) {
    static const uint8_t zero[MTRS_KEY];
    if (n < MTRS_HEADER || n > MTRS_PKT_MAX || memcmp(p, "MTRS", 4) || p[4] != 1) return MTRS_IN_NONE;
    const size_t size = le16(p + 6);
    if (size != n - MTRS_HEADER) return MTRS_IN_NONE;
    const uint8_t kind = p[5], *key = p + 8, *b = p + MTRS_HEADER;
    if (s->status == MTRS_CONNECTING) {
        if (kind == K_VERSION) {
            if (size == 2 && !memcmp(key, zero, MTRS_KEY)) s->old_version = 1;   /* anyone can forge it: told only if no CHALLENGE comes */
            return MTRS_IN_NONE;
        }
        if (memcmp(key, s->nonce, MTRS_KEY)) return MTRS_IN_NONE;
        if (kind == K_CHALLENGE && size == MTRS_KEY) {
            if (!s->cookie_got || memcmp(s->cookie, b, MTRS_KEY)) {   /* a new cookie: OPEN at once */
                memcpy(s->cookie, b, MTRS_KEY);
                s->cookie_got = 1;
                s->due_connect = now;
            }
        } else if (kind == K_WELCOME && size == MTRS_KEY) {
            memcpy(s->token, b, MTRS_KEY);
            s->status = MTRS_UP;
            s->state_at = s->due_ping = s->due_list = s->due_req = now;
        } else if (kind == K_ERROR && size == 2 && b[0] == K_OPEN) s->status = MTRS_FULL;
        return MTRS_IN_NONE;
    }
    if (s->status != MTRS_UP || memcmp(key, s->token, MTRS_KEY)) return MTRS_IN_NONE;
    switch (kind) {
    case K_DATA:
        if (size < 1 || size > MTRS_DATA_MAX) return MTRS_IN_NONE;
        *data = b;
        *len = (int)size;
        return MTRS_IN_DATA;
    case K_ROOMS: return on_rooms(s, b, size);
    case K_STATE: {
        /* number, role, reason, slot, id, length and code, length and notice */
        if (size < 16 || b[2] > 2 || b[3] > 4 || b[14] > 12 || size < 16u + b[14]) return MTRS_IN_NONE;
        const size_t nl = b[15 + b[14]];
        if (nl > MTRS_NOTICE_MAX || size != 16u + b[14] + nl) return MTRS_IN_NONE;
        on_state(s, b, now);
        return MTRS_IN_NONE;
    }
    case K_ERROR:
        if (size != 2) return MTRS_IN_NONE;
        if (b[0] == K_HOST && (b[1] == 4 || b[1] == 5) && s->want == MTRS_WANT_OWN) {
            s->due_req = now + LIST_MS;
            return MTRS_IN_HOST_REFUSED;
        }
        /* no such room, busy, too many wrong codes, another edition; "already in a room" passes once the LEAVE arrives */
        if (b[0] != K_ENTER || b[1] == 1 || (b[1] == 2 && s->wait)) return MTRS_IN_NONE;
        if (s->want == MTRS_WANT_SEARCH) {
            if (b[1] == 2) drop_code(s, MTRS_FIND_ABSENT, now);
            else if (b[1] == 3) drop_code(s, MTRS_FIND_BUSY, now);
            else if (b[1] == 6) drop_code(s, MTRS_FIND_TRIES, now);
            else if (b[1] == 7) drop_code(s, MTRS_FIND_EDITION, now);
        } else if (s->want == MTRS_WANT_GUEST && !s->joined) {
            mtrs_room *r = (mtrs_room *)room_of(s, s->want_room);
            metro_mtrs_leave(s, now);
            if (b[1] == 2) {   /* gone: off the list */
                if (s->find[0]) drop_code(s, MTRS_FIND_ABSENT, now);
                else if (r) memset(r, 0, sizeof *r);
            }
        }
        return MTRS_IN_NONE;
    case K_SERVERLIST:
        if (size < 1 || b[0] > 64 || size != 1u + 6u * b[0]) return MTRS_IN_NONE;
        *data = b + 1;
        *len = 6 * b[0];
        return MTRS_IN_SERVERS;
    case K_MOVED:   /* 6: the code is of another server's room; 14: take our room, nobody in it yet, to that server */
        if (size == 14) {
            if (s->want != MTRS_WANT_OWN || s->role != 1 || s->slot) return MTRS_IN_NONE;
            *data = b;
            *len = 14;
            return MTRS_IN_OWNER_MOVED;
        }
        if (size != 6) return MTRS_IN_NONE;
        if (s->want == MTRS_WANT_GUEST && !s->joined && s->find[0]) metro_mtrs_leave(s, now);
        else if (s->want != MTRS_WANT_SEARCH) return MTRS_IN_NONE;
        if (!s->follow) {
            metro_mtrs_give_up(s, MTRS_FIND_ELSEWHERE, now);
            return MTRS_IN_NONE;
        }
        s->follow = 0;
        s->want = MTRS_WANT_NONE;   /* the search goes on, on the other server */
        s->search = MTRS_FIND_SEARCHING;
        *data = b;
        *len = 6;
        return MTRS_IN_MOVED;
    default: return MTRS_IN_NONE;
    }
}

int metro_mtrs_data(const net_mtrs *s, const void *body, int len, uint8_t out[MTRS_SEND_MAX]) {
    if (s->status != MTRS_UP || len < 1 || len > MTRS_DATA_MAX) return 0;
    return packet(out, K_DATA, s->token, body, len);
}

void metro_mtrs_entry(const uint8_t *data, int i, uint32_t *ip, uint16_t *port) {
    const uint8_t *e = data + 6 * i;
    *ip = (uint32_t)e[0] << 24 | (uint32_t)e[1] << 16 | (uint32_t)e[2] << 8 | e[3];
    *port = le16(e + 4);
}

int metro_mtrs_servers(const net_mtrs *s, uint8_t out[MTRS_SEND_MAX]) {
    return s->status == MTRS_UP ? packet(out, K_SERVERS, s->token, NULL, 0) : 0;
}

int metro_mtrs_meet(const net_mtrs *s, uint32_t ip, uint16_t port, const uint8_t ticket[8], const uint8_t *id, const char *code,
                    uint8_t out[MTRS_SEND_MAX]) {
    uint8_t body[15 + MTRS_CODE_MAX] = { (uint8_t)(ip >> 24), (uint8_t)(ip >> 16), (uint8_t)(ip >> 8), (uint8_t)ip,
                                         (uint8_t)port, (uint8_t)(port >> 8) };
    const size_t n = id ? 8 : strlen(code);
    if (s->status != MTRS_UP || n < 1 || n > MTRS_CODE_MAX) return 0;
    memcpy(body + 6, ticket, 8);
    body[14] = !id;
    memcpy(body + 15, id ? (const void *)id : (const void *)code, n);
    return packet(out, K_MEET, s->token, body, 15 + (int)n);
}

int metro_mtrs_alive(const net_mtrs *s, uint32_t room, uint16_t slot) {
    if (s->status >= MTRS_NO_ANSWER || s->status == MTRS_OFF) return 0;
    if (room) return s->want == MTRS_WANT_GUEST && s->want_room == room;
    return s->want == MTRS_WANT_OWN && s->role == 1 && s->slot == slot && s->kick != slot;
}

int metro_mtrs_peer(const net_mtrs *s, uint32_t *room, uint16_t *slot) {
    if (s->status != MTRS_UP) return 0;
    if (s->want == MTRS_WANT_OWN && s->role == 1 && s->slot && s->kick != s->slot) { *room = 0; *slot = s->slot; return 1; }
    const mtrs_room *r = s->want == MTRS_WANT_GUEST && s->role == 2 ? room_of(s, s->want_room) : NULL;
    if (r && !memcmp(r->id, s->id, 8)) { *room = s->want_room; *slot = 1; return 1; }
    return 0;
}

void metro_mtrs_heard(net_mtrs *s) { s->heard = 1; }

/* one decimal number of at most `max`, then `end` */
static int number(const char **p, unsigned max, char end, unsigned *out) {
    unsigned v = 0, digits = 0;
    for (; **p >= '0' && **p <= '9' && digits < 6; (*p)++, digits++) v = v * 10u + (unsigned)(**p - '0');
    if (!digits || v > max || **p != end) return 0;
    if (end) (*p)++;
    *out = v;
    return 1;
}

int metro_mtrs_address(const char *text, uint32_t *ip, uint16_t *port) {
    unsigned b[4], p;
    if (!text || !number(&text, 255, '.', &b[0]) || !number(&text, 255, '.', &b[1]) || !number(&text, 255, '.', &b[2]) ||
        !number(&text, 255, ':', &b[3]) || !number(&text, 65535, 0, &p) || !p) return 0;
    if (!b[0] || b[0] >= 224) return 0;   /* 0/8, multicast, 240/4 and the broadcast */
    *ip = (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3];
    *port = (uint16_t)p;
    return 1;
}
