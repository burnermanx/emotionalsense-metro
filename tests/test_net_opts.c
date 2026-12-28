/* The Network options: the same table of values as launcher/tests/test_recomplauncher.py's NetOptionsTest. argv[1]: a scratch folder. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "net_opts.h"

#ifdef _WIN32
#define setenv(k, v, o) _putenv_s(k, v)
#define unsetenv(k) _putenv_s(k, "")
#endif

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

static const char *dir;

static const metro_net_options *load(const char *json) {
    char path[1100];
    snprintf(path, sizeof path, "%s/launcher.json", dir);
    FILE *f = fopen(path, "wb");
    if (!f) exit(2);
    fputs(json, f);
    fclose(f);
    metro_net_opts_load(dir, NULL);
    remove(path);
    return metro_net_opts();
}

static int kept(const char *key, const char *value) {   /* 1: the value is taken as it is */
    char json[256];
    snprintf(json, sizeof json, "{\"%s\": \"%s\"}", key, value);
    const metro_net_options *o = load(json);
    return !strcmp(!strcmp(key, "net_name") ? o->name : !strcmp(key, "net_server") ? o->server : o->ip_ok, value);
}

int main(int argc, char **argv) {
    dir = argc > 1 ? argv[1] : ".";
    unsetenv("EMOTIONALSENSE_METRO_RIVAL");
    unsetenv("EMOTIONALSENSE_METRO_SERVER");
    unsetenv("EMOTIONALSENSE_METRO_SERVERS");

    CHECK(kept("net_name", ""));
    CHECK(kept("net_name", "ABCDEFGHIJ"));
    CHECK(kept("net_name", "a b-c_d.9"));
    CHECK(!kept("net_name", "ABCDEFGHIJK"));
    CHECK(!kept("net_name", "a\\\"b"));
    CHECK(!kept("net_name", "Jos\xC3\xA9"));
    CHECK(!kept("net_name", " a"));
    CHECK(!kept("net_name", "a "));
    CHECK(kept("net_server", "1.2.3.4:47310"));
    const char *bad[] = { "1.2.3.4", "1.2.3.4:0", "1.2.3.4:65536", "0.1.2.3:1", "224.0.0.1:1", "example.org:47310", " 1.2.3.4:5" };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        CHECK(!kept("net_server", bad[i]));
        CHECK(!kept("net_ip_ok", bad[i]));
    }
    CHECK(kept("net_ip_ok", "list"));
    CHECK(kept("net_ip_ok", "1.2.3.4:47310"));

    const metro_net_options *o = load("{}");
    CHECK(!o->rival_original && !o->rtt && !o->name[0] && !o->server[0]);
    o = load("{\"rival_lane\": \"original\", \"net_rtt\": \"on\", \"net_server\": \"1.2.3.4:5\"}");
    CHECK(o->rival_original && o->rtt && !strcmp(metro_net_opts_server(), "1.2.3.4:5"));
    setenv("EMOTIONALSENSE_METRO_SERVERS", "list.txt", 1);
    CHECK(!*metro_net_opts_server());
    setenv("EMOTIONALSENSE_METRO_SERVER", "5.6.7.8:9", 1);
    CHECK(!strcmp(metro_net_opts_server(), "5.6.7.8:9"));
    CHECK(!strcmp(metro_net_opts_dest(), "5.6.7.8:9"));
    setenv("EMOTIONALSENSE_METRO_SERVER", "not an address", 1);
    CHECK(!strcmp(metro_net_opts_dest(), "list"));
    setenv("EMOTIONALSENSE_METRO_SERVER", "5.6.7.8:9", 1);
    setenv("EMOTIONALSENSE_METRO_RIVAL", "on", 1);
    o = load("{\"rival_lane\": \"original\"}");
    CHECK(!o->rival_original);
    printf(fails ? "%d failed\n" : "ok\n", fails);
    return fails != 0;
}
