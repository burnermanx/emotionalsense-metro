/* net_fetch.c -- downloads the server list and turns it into addresses, in one thread of its own. The thread writes only into the
 * metro_netlist; nothing of psp_* runs there. */
#ifndef METRO_NET_FETCH_H
#define METRO_NET_FETCH_H

#include "net_servers.h"

#include <stdatomic.h>

/* The official list, the same file the servers read (server/mesh_list.go). */
#define METRO_SERVERS_URL "https://raw.githubusercontent.com/burnermanx/emotionalsense-metro/main/server/servers.json"

#define METRO_FETCH_MS 5000
#define METRO_WHY      80

/* Blocking. https only, certificate checked, no redirect, only 200, at most max bytes and 5 s. cancel (may be NULL): give up when
 * it becomes non-zero. 1 on success; 0 with the reason in why (no address in it). */
int metro_fetch(const char *url, uint8_t *buf, size_t max, size_t *len, const atomic_int *cancel, char why[METRO_WHY]);

enum { METRO_FROM_NONE, METRO_FROM_DOWNLOAD, METRO_FROM_SAVED, METRO_FROM_PACKAGE, METRO_FROM_FILE };

typedef struct {
    atomic_int listed;     /* from, the reasons and list are final */
    atomic_int resolved;   /* how many of addr are valid; only grows */
    atomic_int done;
    int from, private_;
    char why_source[METRO_WHY];   /* why the URL or the file was not used; empty: it was */
    int bad_saved;                /* the saved copy was there and was ignored */
    metro_server_list list;
    net_addr addr[METRO_SERVERS_MAX];
} metro_netlist;

/* Loads the list from source (an https:// URL or a local file; empty: nothing happens) with root's saved copy behind a URL.
 * Again only 30 minutes after the last time. 1: a new load began */
int metro_netlist_start(const char *source, const char *root);
const metro_netlist *metro_netlist_get(void);   /* NULL before the first load */
/* cancels and waits up to ms. 0: the thread is still running (a name lookup cannot be cancelled): the library must stay loaded */
int metro_netlist_stop(uint32_t ms);

#endif
