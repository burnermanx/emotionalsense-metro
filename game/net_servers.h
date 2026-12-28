/* net_servers.c -- the server list (server/MESH.md; the rules are those of server/mesh_list.go) and which server to try.
 * Pure: no socket, no file, no clock, no psprecomp. */
#ifndef METRO_NET_SERVERS_H
#define METRO_NET_SERVERS_H

#include <stddef.h>
#include <stdint.h>

#include "net_link.h"   /* net_addr, host order */

#define METRO_LIST_BYTES   (64 * 1024)
#define METRO_SERVERS_MAX  32
#define METRO_BLOCKED_MAX  1024
#define METRO_FAILED_MS    60000u

typedef struct metro_server_list_s {
    int nservers, nblocked;
    int private_;   /* "private": true -- only a local file may have it honoured: the caller's job */
    struct { char host[254]; uint16_t port; } server[METRO_SERVERS_MAX];
    struct { uint32_t net; uint8_t bits; } blocked[METRO_BLOCKED_MAX];
    int listed, nip;   /* listed: only the list's servers are approved, at the IPs their names gave (the caller fills them) */
    uint32_t ip[METRO_SERVERS_MAX];
} metro_server_list;

/* 1: the whole file was good. 0: *out is empty */
int metro_servers_parse(const uint8_t *data, size_t n, metro_server_list *out);

/* may we send to this address? list (NULL: none): its blocks count too, and with `listed` only its IPs pass (any port: CGNAT). private_: home and loopback ranges are allowed */
int metro_servers_usable(const metro_server_list *list, uint32_t ip, uint16_t port, int private_);

/* who to try: the addresses of the list */
typedef struct {
    int n;
    struct { net_addr a; uint8_t failed; uint32_t at; } c[METRO_SERVERS_MAX];
} metro_candidates;

void metro_candidates_add(metro_candidates *m, net_addr a);   /* repeated and above METRO_SERVERS_MAX: ignored */
void metro_candidates_failed(metro_candidates *m, net_addr a, uint32_t now);
/* those that did not fail in the last 60 s; none: all of them again. Returns how many */
int metro_candidates_get(const metro_candidates *m, uint32_t now, net_addr out[METRO_SERVERS_MAX]);

#endif
