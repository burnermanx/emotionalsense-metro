#include "net_fetch.h"

#include <SDL.h>
#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <winhttp.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#endif
#ifdef __ANDROID__
#include <SDL_system.h>
#include <jni.h>
#elif !defined(_WIN32)
#include <dlfcn.h>
#endif

#define AGENT "EmotionalSense-Metro"   /* nothing of the player's goes with a request */
#define RETRY_MS (30u * 60u * 1000u)

#ifndef __ANDROID__
static int cancelled(const atomic_int *cancel) { return cancel && atomic_load(cancel); }
#endif

#if defined(__ANDROID__)

/* GameActivity.metroFetch(): a ByteArray, or a String that says why not */
static int get(const char *url, uint8_t *buf, size_t max, size_t *len, const atomic_int *cancel, char why[METRO_WHY]) {
    (void)cancel;   /* the Java side has the same 5 s limit, and Android never unloads the library */
    JNIEnv *env = (JNIEnv *)SDL_AndroidGetJNIEnv();   /* also attaches this thread */
    int ok = 0;
    snprintf(why, METRO_WHY, "no Java");
    if (!env || (*env)->PushLocalFrame(env, 8)) return 0;
    jobject act = (jobject)SDL_AndroidGetActivity();
    jclass cls = act ? (*env)->GetObjectClass(env, act) : NULL;
    jmethodID mid = cls ? (*env)->GetStaticMethodID(env, cls, "metroFetch", "(Ljava/lang/String;II)Ljava/lang/Object;") : NULL;
    jstring u = mid ? (*env)->NewStringUTF(env, url) : NULL;
    jobject r = u ? (*env)->CallStaticObjectMethod(env, cls, mid, u, (jint)max, (jint)METRO_FETCH_MS) : NULL;
    if ((*env)->ExceptionCheck(env)) {
        (*env)->ExceptionClear(env);
        r = NULL;
    }
    jclass str = r ? (*env)->FindClass(env, "java/lang/String") : NULL;
    if (str && (*env)->IsInstanceOf(env, r, str)) {
        const char *s = (*env)->GetStringUTFChars(env, (jstring)r, NULL);
        if (s) {
            snprintf(why, METRO_WHY, "%s", s);
            (*env)->ReleaseStringUTFChars(env, (jstring)r, s);
        }
    } else if (r) {
        const jsize n = (*env)->GetArrayLength(env, (jbyteArray)r);
        if (n >= 0 && (size_t)n <= max) {
            (*env)->GetByteArrayRegion(env, (jbyteArray)r, 0, n, (jbyte *)buf);
            *len = (size_t)n;
            ok = 1;
        }
    }
    (*env)->PopLocalFrame(env, NULL);
    return ok;
}

#elif defined(_WIN32)

static int get(const char *url, uint8_t *buf, size_t max, size_t *len, const atomic_int *cancel, char why[METRO_WHY]) {
    wchar_t wurl[1024], host[256], path[1024];
    URL_COMPONENTS c = { .dwStructSize = sizeof c, .lpszHostName = host, .dwHostNameLength = 256, .lpszUrlPath = path,
                         .dwUrlPathLength = 1024 };
    HINTERNET s = NULL, h = NULL, r = NULL;
    DWORD never = WINHTTP_OPTION_REDIRECT_POLICY_NEVER, status = 0, size = sizeof status, total = METRO_FETCH_MS;
    const ULONGLONG end = GetTickCount64() + METRO_FETCH_MS;
    size_t n = 0;
    int ok = 0;
    snprintf(why, METRO_WHY, "bad address");
    if (!MultiByteToWideChar(CP_UTF8, 0, url, -1, wurl, 1024) || !WinHttpCrackUrl(wurl, 0, 0, &c)) return 0;
    s = WinHttpOpen(L"" AGENT, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (s) WinHttpSetTimeouts(s, 2000, 2000, 2000, 2000);   /* each step; the headers as a whole below, the body in the loop */
    h = s ? WinHttpConnect(s, host, c.nPort, 0) : NULL;
    r = h ? WinHttpOpenRequest(h, L"GET", path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : NULL;
    if (r && WinHttpSetOption(r, WINHTTP_OPTION_REDIRECT_POLICY, &never, sizeof never) &&
        WinHttpSetOption(r, WINHTTP_OPTION_RECEIVE_RESPONSE_TIMEOUT, &total, sizeof total) && !cancelled(cancel) &&
        WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(r, NULL) &&
        WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size,
                            WINHTTP_NO_HEADER_INDEX)) {
        if (status != 200) snprintf(why, METRO_WHY, "HTTP %lu", (unsigned long)status);
        else for (;;) {
            DWORD avail = 0, got = 0;
            if (cancelled(cancel) || GetTickCount64() > end) { snprintf(why, METRO_WHY, "%s", cancelled(cancel) ? "cancelled" : "timed out"); break; }
            if (!WinHttpQueryDataAvailable(r, &avail)) { snprintf(why, METRO_WHY, "WinHTTP error %lu", (unsigned long)GetLastError()); break; }
            if (!avail) {   /* a short body is not an error everywhere (Wine): compare with the length announced */
                DWORD want = 0, want_size = sizeof want;
                ok = !WinHttpQueryHeaders(r, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &want, &want_size,
                                          WINHTTP_NO_HEADER_INDEX) || want == n;
                if (!ok) snprintf(why, METRO_WHY, "connection cut");
                break;
            }
            if (avail > max - n) { snprintf(why, METRO_WHY, "too large"); break; }
            if (!WinHttpReadData(r, buf + n, avail, &got) || !got) { snprintf(why, METRO_WHY, "connection cut"); break; }
            n += got;
        }
    } else snprintf(why, METRO_WHY, "WinHTTP error %lu", (unsigned long)GetLastError());
    if (r) WinHttpCloseHandle(r);
    if (h) WinHttpCloseHandle(h);
    if (s) WinHttpCloseHandle(s);
    *len = n;
    return ok;
}

#else

/* libcurl, taken from the system at run time (the kit has no header of it): the numbers below are those of curl/curl.h */
enum { O_WRITEDATA = 10001, O_URL = 10002, O_USERAGENT = 10018, O_XFERINFODATA = 10057, O_WRITEFUNCTION = 20011,
       O_XFERINFOFUNCTION = 20219, O_NOPROGRESS = 43, O_FOLLOWLOCATION = 52, O_SSL_VERIFYPEER = 64, O_SSL_VERIFYHOST = 81,
       O_NOSIGNAL = 99, O_TIMEOUT_MS = 155, O_CONNECTTIMEOUT_MS = 156, O_PROTOCOLS = 181, O_PROTOCOLS_STR = 10318, O_QUICK_EXIT = 322,
       I_RESPONSE_CODE = 0x200002 };

typedef struct { uint8_t *buf; size_t n, max; int over; const atomic_int *cancel; } sink;

static size_t on_data(char *p, size_t size, size_t count, void *user) {
    sink *k = user;
    const size_t n = size * count;
    if (n > k->max - k->n) { k->over = 1; return 0; }
    memcpy(k->buf + k->n, p, n);
    k->n += n;
    return n;
}

static int on_progress(void *user, int64_t a, int64_t b, int64_t c, int64_t d) {
    (void)a; (void)b; (void)c; (void)d;
    return cancelled(((sink *)user)->cancel);
}

static int get(const char *url, uint8_t *buf, size_t max, size_t *len, const atomic_int *cancel, char why[METRO_WHY]) {
    /* never dlclose: libcurl may leave a resolver thread of its own behind */
    void *lib = dlopen("libcurl.so.4", RTLD_NOW | RTLD_LOCAL);
    if (!lib) lib = dlopen("libcurl-gnutls.so.4", RTLD_NOW | RTLD_LOCAL);
    void *(*init)(void) = NULL;
    int (*set)(void *, int, ...) = NULL;
    int (*perform)(void *) = NULL;
    int (*info)(void *, int, ...) = NULL;
    void (*cleanup)(void *) = NULL;
    const char *(*error)(int) = NULL;
    if (lib) {
        *(void **)&init = dlsym(lib, "curl_easy_init");
        *(void **)&set = dlsym(lib, "curl_easy_setopt");
        *(void **)&perform = dlsym(lib, "curl_easy_perform");
        *(void **)&info = dlsym(lib, "curl_easy_getinfo");
        *(void **)&cleanup = dlsym(lib, "curl_easy_cleanup");
        *(void **)&error = dlsym(lib, "curl_easy_strerror");
    }
    void *c = init && set && perform && info && cleanup && error ? init() : NULL;
    if (!c) {
        snprintf(why, METRO_WHY, "no libcurl on this system");
        return 0;
    }
    sink k = { buf, 0, max, 0, cancel };
    long status = 0;
    int ok = !set(c, O_URL, url) && !set(c, O_SSL_VERIFYPEER, 1L) && !set(c, O_SSL_VERIFYHOST, 2L) && !set(c, O_FOLLOWLOCATION, 0L) &&
             (!set(c, O_PROTOCOLS_STR, "https") || !set(c, O_PROTOCOLS, 2L));
    set(c, O_NOSIGNAL, 1L);
    set(c, O_QUICK_EXIT, 1L);   /* 7.87+: do not wait for a stuck name lookup */
    set(c, O_TIMEOUT_MS, (long)METRO_FETCH_MS);
    set(c, O_CONNECTTIMEOUT_MS, (long)METRO_FETCH_MS);
    set(c, O_USERAGENT, AGENT);
    set(c, O_WRITEFUNCTION, on_data);
    set(c, O_WRITEDATA, &k);
    set(c, O_NOPROGRESS, 0L);
    set(c, O_XFERINFOFUNCTION, on_progress);
    set(c, O_XFERINFODATA, &k);
    if (!ok) snprintf(why, METRO_WHY, "libcurl refused the options");
    else {
        const int rc = perform(c);
        ok = 0;
        if (k.over) snprintf(why, METRO_WHY, "too large");
        else if (cancelled(cancel)) snprintf(why, METRO_WHY, "cancelled");
        else if (rc) snprintf(why, METRO_WHY, "%s", error(rc));
        else if (info(c, I_RESPONSE_CODE, &status) || status != 200) snprintf(why, METRO_WHY, "HTTP %ld", status);
        else ok = 1;
    }
    cleanup(c);
    *len = k.n;
    return ok;
}

#endif

int metro_fetch(const char *url, uint8_t *buf, size_t max, size_t *len, const atomic_int *cancel, char why[METRO_WHY]) {
    *len = 0;
    if (strncmp(url, "https://", 8)) {
        snprintf(why, METRO_WHY, "only https");
        return 0;
    }
    const int ok = get(url, buf, max, len, cancel, why);
    if (ok) why[0] = 0;
    return ok;
}

/* ---- the thread ---- */

static const unsigned char k_package[] = {
#include "servers_json.inc"
};

static metro_netlist g_out;
static SDL_Thread *g_thread;
static atomic_int g_cancel;
static int g_loaded;
static uint32_t g_at;
static char g_source[1024], g_root[1100];
static uint8_t g_buf[METRO_LIST_BYTES + 1];

/* the file's size, 0 when it cannot be read; one byte more than the limit stays in, so the parser refuses it */
static size_t slurp(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    const size_t n = fread(g_buf, 1, sizeof g_buf, f);
    fclose(f);
    return n;
}

/* the copy behind a later failure: whole or not at all */
static void save(const char *path, size_t n) {
    char tmp[1200];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return;
    int ok = fwrite(g_buf, 1, n, f) == n;
    ok = !fclose(f) && ok;
#ifdef _WIN32
    ok = ok && MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING);
#else
    ok = ok && !rename(tmp, path);
#endif
    if (!ok) remove(tmp);
}

static void load_list(void) {
    metro_server_list *l = &g_out.list;
    char saved[1150] = "";
    size_t n = 0;
    if (g_root[0]) snprintf(saved, sizeof saved, "%s/servers.json", g_root);
    if (!strstr(g_source, "://")) {   /* a local file, for tests: nothing else is used, and nothing is saved */
        n = slurp(g_source);
        if (n && metro_servers_parse(g_buf, n, l)) {
            g_out.from = METRO_FROM_FILE;
            g_out.private_ = l->private_;
        } else snprintf(g_out.why_source, METRO_WHY, "%s", n ? "not a server list" : "cannot read the file");
        return;
    }
    if (metro_fetch(g_source, g_buf, METRO_LIST_BYTES, &n, &g_cancel, g_out.why_source)) {
        if (metro_servers_parse(g_buf, n, l)) {
            g_out.from = METRO_FROM_DOWNLOAD;
            if (saved[0]) save(saved, n);
            return;
        }
        snprintf(g_out.why_source, METRO_WHY, "not a server list");
    }
    n = saved[0] ? slurp(saved) : 0;
    if (n && metro_servers_parse(g_buf, n, l)) g_out.from = METRO_FROM_SAVED;
    else {
        g_out.bad_saved = n != 0;
        if (metro_servers_parse(k_package, sizeof k_package, l)) g_out.from = METRO_FROM_PACKAGE;
    }
}

/* the first usable address of a name; a number never goes to the resolver */
static int lookup(const char *host, uint16_t port, net_addr *out) {
    struct in_addr num;
    struct addrinfo hints = { .ai_family = AF_INET, .ai_socktype = SOCK_DGRAM }, *res = NULL;
    out->port = port;
    if (inet_pton(AF_INET, host, &num) == 1) {
        out->ip = ntohl(num.s_addr);
        return metro_servers_usable(&g_out.list, out->ip, port, g_out.private_);
    }
    if (getaddrinfo(host, NULL, &hints, &res)) return 0;
    int ok = 0;
    for (const struct addrinfo *a = res; a && !ok; a = a->ai_next) {
        out->ip = ntohl(((const struct sockaddr_in *)a->ai_addr)->sin_addr.s_addr);
        ok = metro_servers_usable(&g_out.list, out->ip, port, g_out.private_);
    }
    freeaddrinfo(res);
    return ok;
}

static int run(void *unused) {
    (void)unused;
#ifdef _WIN32
    WSADATA wsa;
    const int sockets = !WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
    load_list();
    atomic_store(&g_out.listed, 1);
    int n = 0;
    for (int i = 0; i < g_out.list.nservers && !atomic_load(&g_cancel); i++)
        if (lookup(g_out.list.server[i].host, g_out.list.server[i].port, &g_out.addr[n])) atomic_store(&g_out.resolved, ++n);
#ifdef _WIN32
    if (sockets) WSACleanup();
#endif
    atomic_store(&g_out.done, 1);
    return 0;
}

int metro_netlist_start(const char *source, const char *root) {
    if (!source || !*source) return 0;
    if (g_loaded && (!atomic_load(&g_out.done) || SDL_GetTicks() - g_at < RETRY_MS)) return 0;
    if (g_thread) SDL_WaitThread(g_thread, NULL);
    memset(&g_out, 0, sizeof g_out);
    atomic_store(&g_cancel, 0);
    snprintf(g_source, sizeof g_source, "%s", source);
    snprintf(g_root, sizeof g_root, "%s", root ? root : "");
    g_at = SDL_GetTicks();
    g_thread = SDL_CreateThread(run, "serverlist", NULL);
    g_loaded = g_thread != NULL;
    return g_loaded;
}

const metro_netlist *metro_netlist_get(void) { return g_loaded ? &g_out : NULL; }

int metro_netlist_stop(uint32_t ms) {
    if (!g_thread) return 1;
    atomic_store(&g_cancel, 1);
    for (const uint32_t t = SDL_GetTicks(); !atomic_load(&g_out.done) && SDL_GetTicks() - t < ms;) SDL_Delay(10);
    if (!atomic_load(&g_out.done)) return 0;
    SDL_WaitThread(g_thread, NULL);
    g_thread = NULL;
    return 1;
}
