#include "net_opts.h"

#include <stdlib.h>
#include <string.h>

#include "net_mtrs.h"
#include "opt_json.h"

static metro_net_options g_opts;
static char g_cfgdir[1024];
static metro_net_opts_log g_log;

int metro_net_name_ok(const char *s) {
    const size_t n = strlen(s);
    if (n > 10 || (n && (s[0] == ' ' || s[n - 1] == ' '))) return 0;
    return strspn(s, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 -_.") == n;
}

int metro_net_server_ok(const char *s) {
    uint32_t ip;
    uint16_t port;
    return !*s || (strlen(s) < sizeof g_opts.server && metro_mtrs_address(s, &ip, &port));
}

static int ip_ok_ok(const char *s) { return !strcmp(s, "list") || metro_net_server_ok(s); }
static int rival_ok(const char *s) { return !strcmp(s, "on") || !strcmp(s, "original"); }
static int rtt_ok(const char *s) { return !strcmp(s, "off") || !strcmp(s, "on"); }

/* the value of the key in launcher.json when it is there and valid */
static int get(const char *key, int (*ok)(const char *), char *out, size_t size) {
    char v[64];
    if (!es_json_get(g_cfgdir, key, v, (int)sizeof v)) return 0;
    if (!ok(v)) {   /* never the value: a name or an address */
        if (g_log) g_log("net options: ignoring invalid launcher.json:%s\n", key);
        return 0;
    }
    if (strlen(v) >= size) return 0;
    strcpy(out, v);
    return 1;
}

void metro_net_opts_reload(void) {
    char v[16];
    memset(&g_opts, 0, sizeof g_opts);
    get("net_name", metro_net_name_ok, g_opts.name, sizeof g_opts.name);
    get("net_server", metro_net_server_ok, g_opts.server, sizeof g_opts.server);
    get("net_ip_ok", ip_ok_ok, g_opts.ip_ok, sizeof g_opts.ip_ok);
    g_opts.rival_original = get("rival_lane", rival_ok, v, sizeof v) && !strcmp(v, "original");
    g_opts.rtt = get("net_rtt", rtt_ok, v, sizeof v) && !strcmp(v, "on");
    const char *rival = getenv("EMOTIONALSENSE_METRO_RIVAL");
    if (rival && *rival) g_opts.rival_original = !strcmp(rival, "original");
    if (g_log)
        g_log("net options: name=%s server=%s rival_lane=%s rtt=%s\n", g_opts.name[0] ? "set" : "profile",
              metro_net_server_ok(metro_net_opts_server()) && *metro_net_opts_server() ? "own" : "list",
              g_opts.rival_original ? "original" : "on", g_opts.rtt ? "on" : "off");
}

void metro_net_opts_load(const char *cfgdir, metro_net_opts_log log) {
    g_log = log;
    if (strlen(cfgdir) < sizeof g_cfgdir) strcpy(g_cfgdir, cfgdir);
    metro_net_opts_reload();
}

const metro_net_options *metro_net_opts(void) { return &g_opts; }

const char *metro_net_opts_server(void) {
    const char *v = getenv("EMOTIONALSENSE_METRO_SERVER");
    if (v && *v) return v;
    v = getenv("EMOTIONALSENSE_METRO_SERVERS");
    return v && *v ? "" : g_opts.server;
}

const char *metro_net_opts_dest(void) {
    const char *s = metro_net_opts_server();
    return *s && metro_net_server_ok(s) ? s : "list";
}
