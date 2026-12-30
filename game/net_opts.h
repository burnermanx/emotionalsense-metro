/* The Network options of launcher.json: net_name, net_server, rival_lane, net_rtt (and net_ip_ok, the answer to the IP notice). */
#ifndef METRO_NET_OPTS_H
#define METRO_NET_OPTS_H

typedef struct {
    char name[11];      /* "": the profile's name */
    char server[24];    /* "<IPv4>:<port>"; "": the server list */
    char ip_ok[24];     /* "", "list" or "<IPv4>:<port>" */
    int rival_original; /* EMOTIONALSENSE_METRO_RIVAL, else rival_lane */
    int rtt;
} metro_net_options;

typedef void (*metro_net_opts_log)(const char *fmt, ...);

int metro_net_name_ok(const char *s);
int metro_net_server_ok(const char *s);   /* "" or "<IPv4>:<port>" */
/* Defaults, then <cfgdir>/launcher.json, then the environment; an invalid value is logged and left at its default. */
void metro_net_opts_load(const char *cfgdir, metro_net_opts_log log);
void metro_net_opts_reload(void);   /* the same again: the file may have changed at the title */
const metro_net_options *metro_net_opts(void);
/* The own server in use: EMOTIONALSENSE_METRO_SERVER, else none with _SERVERS set, else net_server. */
const char *metro_net_opts_server(void);
/* Who gets to see the player's IP address: the own server's address, else "list". What net_ip_ok has to say. */
const char *metro_net_opts_dest(void);

#endif
