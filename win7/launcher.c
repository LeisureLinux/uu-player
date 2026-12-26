/* UU-Player - single-file Win7 launcher (GPLv3)
 * Embeds all web assets, serves them on 127.0.0.1:<port>, opens the browser.
 * /api/probe?url=... checks an m3u8 URL and its first media segment via WinHTTP
 * (Win7 built-in WINHTTP.dll, no external binaries).
 * Built with i686-w64-mingw32-gcc / x86_64-w64-mingw32-gcc (Win32 API only).
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <winhttp.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "assets.h"


struct asset {
    const char *path;
    const char *type;
    const unsigned char *data;
    unsigned int len;
};

static const struct asset ASSETS[] = {
    { "/",                 "text/html; charset=utf-8",                 data_index_html,   len_index_html },
    { "/index.html",       "text/html; charset=utf-8",                 data_index_html,   len_index_html },
    { "/core.js",          "application/javascript; charset=utf-8",    data_core_js,      len_core_js },
    { "/style.css",        "text/css; charset=utf-8",                  data_style_css,    len_style_css },
    { "/hls.min.js",       "application/javascript; charset=utf-8",    data_hls_min_js,   len_hls_min_js },
    { "/logo.png",         "image/png",                                data_logo_png,     len_logo_png },
    { "/leisurelinux.m3u", "application/vnd.apple.mpegurl; charset=utf-8", data_leisurelinux_m3u, len_leisurelinux_m3u },
    { "/README-Win7.txt",  "text/plain; charset=utf-8",                data_readme_win7_txt, len_readme_win7_txt },
    { NULL, NULL, NULL, 0 }
};

static const struct asset *find_asset(const char *path) {
    int i;
    for (i = 0; ASSETS[i].path != NULL; i++) {
        if (strcmp(ASSETS[i].path, path) == 0) return &ASSETS[i];
    }
    return NULL;
}

static void send_all(SOCKET s, const char *buf, int len) {
    int sent = 0;
    while (sent < len) {
        int n = send(s, buf + sent, len - sent, 0);
        if (n <= 0) break;
        sent += n;
    }
}


/* 检测 Win7 是否已启用 TLS 1.2（KB3140245 + 注册表开关）。
   不拦截播放、不提权、不自动下载，仅在影视面板给出提示。 */
static int win7_tls12_ready(void) {
    OSVERSIONINFOA osi;
    HKEY hk = NULL;
    /* 仅在 Win7（NT 6.1）上做此检测；Win8/10/11 及以上 WinHTTP 原生支持 TLS 1.2 */
    memset(&osi, 0, sizeof(osi));
    osi.dwOSVersionInfoSize = sizeof(osi);
    if (!GetVersionExA(&osi)) return 1;
    if (osi.dwMajorVersion > 6 || (osi.dwMajorVersion == 6 && osi.dwMinorVersion > 1)) return 1;
    if (osi.dwMajorVersion < 6 || (osi.dwMajorVersion == 6 && osi.dwMinorVersion < 1)) return 1;
    DWORD val = 0, size = sizeof(val);
    LONG r;

    /* KB3140245 安装记录 */
    r = RegOpenKeyExA(HKEY_LOCAL_MACHINE,
        "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\HotFix\\KB3140245",
        0, KEY_READ, &hk);
    if (r == ERROR_SUCCESS) {
        RegCloseKey(hk);
        hk = NULL;
        /* 装了补丁还须检查是否启用了 TLS 1.2 开关（0x800 = TLS 1.2） */
        r = RegOpenKeyExA(HKEY_LOCAL_MACHINE,
            "SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Internet Settings\\WinHttp",
            0, KEY_READ, &hk);
        if (r == ERROR_SUCCESS) {
            if (RegQueryValueExA(hk, "DefaultSecureProtocols", NULL, NULL,
                                 (LPBYTE)&val, &size) == ERROR_SUCCESS) {
                int ok = (val & 0x800) != 0;
                RegCloseKey(hk);
                return ok;
            }
            RegCloseKey(hk);
        }
        /* 有补丁但没显式开关：Win7 默认仍可能不开 TLS 1.2，保守提示 */
        return 0;
    }
    return 0;
}

static void send_json(SOCKET c, const char *json) {
    char head[512];
    int hlen = snprintf(head, sizeof(head),
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: application/json; charset=utf-8\r\n"
        "Content-Length: %u\r\n"
        "Access-Control-Allow-Origin: *\r\n"
        "Cache-Control: no-cache\r\n"
        "Connection: close\r\n\r\n",
        (unsigned int)strlen(json));
    send_all(c, head, hlen);
    send_all(c, json, (int)strlen(json));
}

/* ---------------- WinHTTP probe ---------------- */

#define PROBE_MAX_BODY 8192
#define PROBE_TIMEOUT  6000
#define PLAYER_PORT    8099
#define MUTEX_NAME     "Local\\UUPlayer_LeisureLinux_v26"
#define THREAD_STACK   (256 * 1024)

struct probe_result {
    int http_code;
    int bytes;
    char final_url[1024];
    char body[PROBE_MAX_BODY + 1];
};

/* Fetch one URL following up to 5 redirects. Returns 1 on HTTP response, 0 on error. */
static int http_get(const wchar_t *url, struct probe_result *out) {
    HINTERNET sess = NULL, conn = NULL, req = NULL;
    URL_COMPONENTS uc;
    wchar_t host[256], path[4096];
    wchar_t cur_url[4096], loc[4096];
    char final_url[1024];
    DWORD status = 0, size = sizeof(status), got, total = 0;
    int hops, flags, ok = 0;
    unsigned long sec_flags;

    memset(out, 0, sizeof(*out));
    wcsncpy(cur_url, url, 4095); cur_url[4095] = 0;
    WideCharToMultiByte(CP_UTF8, 0, url, -1, final_url, 1024, NULL, NULL);

    sess = WinHttpOpen(L"UU-Player/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                       WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!sess) return 0;
    WinHttpSetTimeouts(sess, PROBE_TIMEOUT, PROBE_TIMEOUT, PROBE_TIMEOUT, PROBE_TIMEOUT);
    /* Accept TLS 1.0/1.1/1.2 on Win7 SP1 (TLS 1.2 may need KB3140245 enabled). */
    flags = WINHTTP_FLAG_SECURE_PROTOCOL_SSL3 |
            WINHTTP_FLAG_SECURE_PROTOCOL_TLS1 |
            WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_1 |
            WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
    WinHttpSetOption(sess, WINHTTP_OPTION_SECURE_PROTOCOLS, &flags, sizeof(flags));
    sec_flags = SECURITY_FLAG_IGNORE_UNKNOWN_CA |
                SECURITY_FLAG_IGNORE_CERT_DATE_INVALID |
                SECURITY_FLAG_IGNORE_CERT_CN_INVALID |
                SECURITY_FLAG_IGNORE_CERT_WRONG_USAGE;

    /* Disable WinHTTP auto-redirect so we can capture the exact final URL
       for resolving relative HLS segment paths (e.g. 302 to liveplay.nbtv.cn). */
    {
        DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        WinHttpSetOption(sess, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy));
    }

    for (hops = 0; hops < 6; hops++) {
        if (conn) { WinHttpCloseHandle(conn); conn = NULL; }
        if (req)  { WinHttpCloseHandle(req);  req = NULL; }

        memset(&uc, 0, sizeof(uc));
        uc.dwStructSize = sizeof(uc);
        uc.lpszHostName = host; uc.dwHostNameLength = 256;
        uc.lpszUrlPath = path;  uc.dwUrlPathLength = 4096;
        host[0] = 0; path[0] = 0;
        if (!WinHttpCrackUrl(cur_url, 0, 0, &uc)) goto done;
        if (uc.nPort == 0) uc.nPort = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? 443 : 80;
        conn = WinHttpConnect(sess, host, uc.nPort, 0);
        if (!conn) goto done;
        req = WinHttpOpenRequest(conn, L"GET", path, NULL, WINHTTP_NO_REFERER,
                                 WINHTTP_DEFAULT_ACCEPT_TYPES,
                                 uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
        if (!req) goto done;
        if (uc.nScheme == INTERNET_SCHEME_HTTPS) {
            WinHttpSetOption(req, WINHTTP_OPTION_SECURITY_FLAGS, &sec_flags, sizeof(sec_flags));
        }
        if (!WinHttpSendRequest(req, NULL, 0, NULL, 0, 0, 0)) goto done;
        if (!WinHttpReceiveResponse(req, NULL)) goto done;

        status = 0; size = sizeof(status);
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            NULL, &status, &size, NULL);
        out->http_code = (int)status;

        if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
            DWORD l = sizeof(loc);
            loc[0] = 0;
            if (WinHttpQueryHeaders(req, WINHTTP_QUERY_LOCATION, NULL, loc, &l, NULL) && loc[0]) {
                if (loc[0] == L'/') {
                    wchar_t scheme[32];
                    URL_COMPONENTS uc2;
                    memset(&uc2, 0, sizeof(uc2)); uc2.dwStructSize = sizeof(uc2);
                    uc2.lpszScheme = scheme; uc2.dwSchemeLength = 32;
                    WinHttpCrackUrl(cur_url, 0, 0, &uc2);
                    _snwprintf(cur_url, 4095, L"%.*s://%s%s",
                               (int)uc2.dwSchemeLength, scheme, host, loc);
                } else if (wcsncmp(loc, L"http://", 7) == 0 || wcsncmp(loc, L"https://", 8) == 0) {
                    wcsncpy(cur_url, loc, 4095);
                } else {
                    /* Relative redirect path */
                    wchar_t scheme[32];
                    wchar_t authority[256];
                    URL_COMPONENTS uc2;
                    int hostend = 0;
                    const wchar_t *slash = wcschr(cur_url + 8, L'/');
                    hostend = slash ? (int)(slash - cur_url) : (int)wcslen(cur_url);
                    wcsncpy(authority, cur_url, hostend); authority[hostend] = 0;
                    memset(&uc2, 0, sizeof(uc2)); uc2.dwStructSize = sizeof(uc2);
                    uc2.lpszScheme = scheme; uc2.dwSchemeLength = 32;
                    WinHttpCrackUrl(cur_url, 0, 0, &uc2);
                    _snwprintf(cur_url, 4095, L"%.*s://%s/%s",
                               (int)uc2.dwSchemeLength, scheme, authority, loc);
                }
                cur_url[4095] = 0;
                WideCharToMultiByte(CP_UTF8, 0, cur_url, -1, final_url, 1024, NULL, NULL);
                continue;
            }
            goto done;
        }
        /* Read up to PROBE_MAX_BODY bytes */
        total = 0;
        while (total < PROBE_MAX_BODY) {
            got = 0;
            if (!WinHttpReadData(req, out->body + total, PROBE_MAX_BODY - total, &got) || got == 0)
                break;
            total += got;
        }
        out->body[total] = '\0';
        out->bytes = (int)total;
        strcpy(out->final_url, final_url);
        ok = 1;
        goto done;
    }

done:
    if (req)  WinHttpCloseHandle(req);
    if (conn) WinHttpCloseHandle(conn);
    if (sess) WinHttpCloseHandle(sess);
    return ok;
}

static void url_decode(char *s) {
    char *d = s;
    while (*s) {
        if (*s == '%' && s[1] && s[2]) {
            int hi = isxdigit((unsigned char)s[1]) ? (s[1] <= '9' ? s[1]-'0' : (s[1]|32)-'a'+10) : -1;
            int lo = isxdigit((unsigned char)s[2]) ? (s[2] <= '9' ? s[2]-'0' : (s[2]|32)-'a'+10) : -1;
            if (hi >= 0 && lo >= 0) {
                *d++ = (char)(hi * 16 + lo);
                s += 3;
                continue;
            }
        }
        if (*s == '+') { *d++ = ' '; s++; continue; }
        *d++ = *s++;
    }
    *d = '\0';
}

static int is_extm3u(const char *body) {
    const char *p = body;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    return strncmp(p, "#EXTM3U", 7) == 0;
}

/* Resolve a relative segment URI against the m3u8 URL */
static void resolve_url(const char *base, const char *rel, char *out, int outsz) {
    const char *p, *q;
    int base_host_end;
    if (strncmp(rel, "http://", 7) == 0 || strncmp(rel, "https://", 8) == 0) {
        strncpy(out, rel, outsz - 1); out[outsz - 1] = 0;
        return;
    }
    p = strstr(base, "://");
    if (!p) { strncpy(out, rel, outsz - 1); out[outsz - 1] = 0; return; }
    /* scheme up through "://" */
    q = strchr(p + 3, '/');
    base_host_end = q ? (int)(q - base) : (int)strlen(base);
    if (rel[0] == '/') {
        _snprintf(out, outsz - 1, "%.*s%s", base_host_end, base, rel);
    } else {
        char dir[2048];
        int dirlen;
        q = strrchr(base, '/');
        dirlen = q ? (int)(q - base + 1) : base_host_end + 1;
        if (dirlen > (int)sizeof(dir) - 1) dirlen = (int)sizeof(dir) - 1;
        memcpy(dir, base, dirlen); dir[dirlen] = 0;
        _snprintf(out, outsz - 1, "%s%s", dir, rel);
    }
    out[outsz - 1] = 0;
}

/* Find first non-comment line in m3u8 body */
static const char *first_segment_line(const char *body) {
    const char *p = body;
    while (*p) {
        const char *end = strchr(p, '\n');
        int len = end ? (int)(end - p) : (int)strlen(p);
        while (len > 0 && (p[len-1] == '\r' || p[len-1] == ' ' || p[len-1] == '\t')) len--;
        if (len > 0 && p[0] != '#') {
            static char line[2048];
            if (len >= (int)sizeof(line)) len = (int)sizeof(line) - 1;
            memcpy(line, p, len); line[len] = 0;
            return line;
        }
        if (!end) break;
        p = end + 1;
    }
    return NULL;
}

static void handle_probe(SOCKET c, const char *query) {
    char raw_url[4096] = "";
    char seg_url[4096];
    wchar_t wurl[4096];
    struct probe_result r1, r2;
    const char *seg;
    char status[512];
    int ms;
    DWORD t0 = GetTickCount();

    if (query) {
        if (strncmp(query, "url=", 4) == 0) query += 4;
        strncpy(raw_url, query, sizeof(raw_url) - 1);
        url_decode(raw_url);
    }
    if (raw_url[0] != 'h' ||
        (strncmp(raw_url, "http://", 7) != 0 && strncmp(raw_url, "https://", 8) != 0)) {
        send_json(c, "{\"status\":\"bad_url\",\"message\":\"invalid url\"}");
        return;
    }
    MultiByteToWideChar(CP_UTF8, 0, raw_url, -1, wurl, 4096);

    if (!http_get(wurl, &r1)) {
        send_json(c, "{\"status\":\"dead\",\"message\":\"connect failed\",\"code\":0}");
        return;
    }
    if (r1.http_code != 200) {
        snprintf(status, sizeof(status), "{\"status\":\"dead\",\"code\":%d,\"message\":\"http error\"}", r1.http_code);
        send_json(c, status);
        return;
    }
    if (!is_extm3u(r1.body) || r1.bytes < 16) {
        send_json(c, "{\"status\":\"no_manifest\",\"code\":200,\"message\":\"not an m3u8 playlist\"}");
        return;
    }

    seg = first_segment_line(r1.body);
    if (!seg) {
        send_json(c, "{\"status\":\"no_manifest\",\"code\":200,\"message\":\"empty playlist\"}");
        return;
    }
    resolve_url(r1.final_url, seg, seg_url, sizeof(seg_url));
    MultiByteToWideChar(CP_UTF8, 0, seg_url, -1, wurl, 4096);

    if (!http_get(wurl, &r2)) {
        send_json(c, "{\"status\":\"no_segment\",\"code\":200,\"message\":\"segment connect failed\"}");
        return;
    }
    ms = (int)(GetTickCount() - t0);
    if (r2.http_code != 200 || r2.bytes < 188) {
        snprintf(status, sizeof(status),
                 "{\"status\":\"no_segment\",\"code\":%d,\"bytes\":%d,\"ms\":%d,\"message\":\"segment unavailable\"}",
                 r2.http_code, r2.bytes, ms);
        send_json(c, status);
        return;
    }
    /* MPEG-TS sync byte 0x47, or nested m3u8 */
    if ((unsigned char)r2.body[0] == 0x47) {
        snprintf(status, sizeof(status),
                 "{\"status\":\"ok\",\"kind\":\"ts\",\"code\":200,\"bytes\":%d,\"ms\":%d}",
                 r2.bytes, ms);
    } else if (is_extm3u(r2.body)) {
        snprintf(status, sizeof(status),
                 "{\"status\":\"ok\",\"kind\":\"m3u8\",\"code\":200,\"bytes\":%d,\"ms\":%d}",
                 r2.bytes, ms);
    } else {
        snprintf(status, sizeof(status),
                 "{\"status\":\"no_video\",\"code\":200,\"bytes\":%d,\"ms\":%d,\"message\":\"segment is not TS/HLS\"}",
                 r2.bytes, ms);
    }
    send_json(c, status);
}

/* ---------------- VOD (影视聚合) ---------------- */

#define VOD_SITE_TIMEOUT_MS 8000
#define VOD_MAX_BODY        (4 * 1024 * 1024)
#define VOD_MAX_MEDIA       (48 * 1024 * 1024)
#define VOD_MAX_ITEMS       60
#define VOD_MAX_SRCS        16
#define VOD_UA_W L"Mozilla/5.0 (Windows NT 6.1; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/109.0.0.0 Safari/537.36"

struct vod_site_def { const char *name; const char *api; };
static const struct vod_site_def VOD_SITES[] = {
    { "电影天堂", "https://caiji.dyttzyapi.com/api.php/provide/vod" },
    { "非凡资源", "https://api.ffzyapi.com/api.php/provide/vod" },
    { "光速资源", "https://api.guangsuapi.com/api.php/provide/vod" },
    { "素博资源", "https://subocaiji.com/api.php/provide/vod" },
    { "360资源",  "https://360zy.com/api.php/provide/vod" },
    { "百度资源", "https://api.apibdzy.com/api.php/provide/vod" },
    { "无尽资源", "https://api.wujinapi.me/api.php/provide/vod" }
};
#define VOD_NSITES ((int)(sizeof(VOD_SITES) / sizeof(VOD_SITES[0])))

/* ---- dynamic buffer ---- */

struct dynbuf { char *p; size_t len, cap; };

static int db_reserve(struct dynbuf *d, size_t extra) {
    size_t need = d->len + extra + 1, nc;
    char *np;
    if (need <= d->cap) return 1;
    nc = d->cap ? d->cap * 2 : 4096;
    while (nc < need) nc *= 2;
    np = (char *)realloc(d->p, nc);
    if (!np) return 0;
    d->p = np; d->cap = nc;
    return 1;
}
static void db_append(struct dynbuf *d, const void *data, size_t n) {
    if (!db_reserve(d, n)) return;
    memcpy(d->p + d->len, data, n);
    d->len += n;
    d->p[d->len] = 0;
}
static void db_puts(struct dynbuf *d, const char *s) { db_append(d, s, strlen(s)); }
static void db_printf(struct dynbuf *d, const char *fmt, ...) {
    char tmp[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    db_puts(d, tmp);
}
static void db_free(struct dynbuf *d) { free(d->p); d->p = NULL; d->len = d->cap = 0; }

static void pct_encode(const char *in, struct dynbuf *out) {
    static const char hex[] = "0123456789ABCDEF";
    const unsigned char *p;
    for (p = (const unsigned char *)in; *p; p++) {
        unsigned char c = *p;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') {
            db_append(out, &c, 1);
        } else {
            char e[3];
            e[0] = '%'; e[1] = hex[c >> 4]; e[2] = hex[c & 15];
            db_append(out, e, 3);
        }
    }
}

/* ---- generic WinHTTP GET with heap body ---- */

struct http_res {
    int status;
    int ok;
    char final_url[1024];
    char content_type[128];
    struct dynbuf body;
};

static void apply_redirect(wchar_t *cur_url, const wchar_t *loc, const wchar_t *host) {
    wchar_t scheme[32];
    URL_COMPONENTS uc2;
    if (loc[0] == L'/') {
        memset(&uc2, 0, sizeof(uc2)); uc2.dwStructSize = sizeof(uc2);
        uc2.lpszScheme = scheme; uc2.dwSchemeLength = 32;
        WinHttpCrackUrl(cur_url, 0, 0, &uc2);
        _snwprintf(cur_url, 4095, L"%.*s://%s%s", (int)uc2.dwSchemeLength, scheme, host, loc);
    } else if (wcsncmp(loc, L"http://", 7) == 0 || wcsncmp(loc, L"https://", 8) == 0) {
        wcsncpy(cur_url, loc, 4095);
    } else {
        wchar_t authority[256];
        const wchar_t *slash = wcschr(cur_url + 8, L'/');
        int hostend = slash ? (int)(slash - cur_url) : (int)wcslen(cur_url);
        wcsncpy(authority, cur_url, hostend); authority[hostend] = 0;
        memset(&uc2, 0, sizeof(uc2)); uc2.dwStructSize = sizeof(uc2);
        uc2.lpszScheme = scheme; uc2.dwSchemeLength = 32;
        WinHttpCrackUrl(cur_url, 0, 0, &uc2);
        _snwprintf(cur_url, 4095, L"%.*s://%s/%s", (int)uc2.dwSchemeLength, scheme, authority, loc);
    }
    cur_url[4095] = 0;
}

static int http_fetch_ex(const wchar_t *url, const wchar_t *referer, struct http_res *out,
                         size_t max_body, int timeout_ms, int tls12_only) {
    HINTERNET sess = NULL, conn = NULL, req = NULL;
    URL_COMPONENTS uc;
    wchar_t host[256], path[4096];
    wchar_t cur_url[4096], loc[4096], wct[128];
    DWORD status = 0, size = sizeof(status), got;
    int hops, flags, ok = 0;
    unsigned long sec_flags;

    memset(out, 0, sizeof(*out));
    wcsncpy(cur_url, url, 4095); cur_url[4095] = 0;
    WideCharToMultiByte(CP_UTF8, 0, url, -1, out->final_url, 1024, NULL, NULL);

    sess = WinHttpOpen(VOD_UA_W, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                       WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!sess) return 0;
    WinHttpSetTimeouts(sess, timeout_ms, timeout_ms, timeout_ms, timeout_ms);
    flags = tls12_only
            ? WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2
            : (WINHTTP_FLAG_SECURE_PROTOCOL_SSL3 |
               WINHTTP_FLAG_SECURE_PROTOCOL_TLS1 |
               WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_1 |
               WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2);
    WinHttpSetOption(sess, WINHTTP_OPTION_SECURE_PROTOCOLS, &flags, sizeof(flags));
    {
        DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        WinHttpSetOption(sess, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy));
    }
    sec_flags = SECURITY_FLAG_IGNORE_UNKNOWN_CA |
                SECURITY_FLAG_IGNORE_CERT_DATE_INVALID |
                SECURITY_FLAG_IGNORE_CERT_CN_INVALID |
                SECURITY_FLAG_IGNORE_CERT_WRONG_USAGE;

    for (hops = 0; hops < 6; hops++) {
        if (conn) { WinHttpCloseHandle(conn); conn = NULL; }
        if (req)  { WinHttpCloseHandle(req);  req = NULL; }

        memset(&uc, 0, sizeof(uc));
        uc.dwStructSize = sizeof(uc);
        uc.lpszHostName = host; uc.dwHostNameLength = 256;
        uc.lpszUrlPath = path;  uc.dwUrlPathLength = 4096;
        host[0] = 0; path[0] = 0;
        if (!WinHttpCrackUrl(cur_url, 0, 0, &uc)) goto done;
        if (uc.nPort == 0) uc.nPort = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? 443 : 80;
        conn = WinHttpConnect(sess, host, uc.nPort, 0);
        if (!conn) goto done;
        req = WinHttpOpenRequest(conn, L"GET", path, NULL,
                                 (referer && referer[0]) ? referer : WINHTTP_NO_REFERER,
                                 WINHTTP_DEFAULT_ACCEPT_TYPES,
                                 uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
        if (!req) goto done;
        if (uc.nScheme == INTERNET_SCHEME_HTTPS) {
            WinHttpSetOption(req, WINHTTP_OPTION_SECURITY_FLAGS, &sec_flags, sizeof(sec_flags));
        }
        if (!WinHttpSendRequest(req, NULL, 0, NULL, 0, 0, 0)) goto done;
        if (!WinHttpReceiveResponse(req, NULL)) goto done;

        status = 0; size = sizeof(status);
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            NULL, &status, &size, NULL);
        out->status = (int)status;

        if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
            DWORD l = sizeof(loc);
            loc[0] = 0;
            if (WinHttpQueryHeaders(req, WINHTTP_QUERY_LOCATION, NULL, loc, &l, NULL) && loc[0]) {
                apply_redirect(cur_url, loc, host);
                continue;
            }
            goto done;
        }

        /* content-type */
        {
            DWORD cl = sizeof(wct);
            wct[0] = 0;
            if (WinHttpQueryHeaders(req, WINHTTP_QUERY_CONTENT_TYPE, NULL, wct, &cl, NULL) && wct[0]) {
                WideCharToMultiByte(CP_UTF8, 0, wct, -1, out->content_type,
                                    (int)sizeof(out->content_type), NULL, NULL);
            }
        }
        /* body */
        for (;;) {
            char chunk[16384];
            if (!WinHttpReadData(req, chunk, (DWORD)sizeof(chunk), &got) || got == 0) break;
            if (out->body.len + got > max_body) got = (DWORD)(max_body - out->body.len);
            if (got) db_append(&out->body, chunk, got);
            if (out->body.len >= max_body) break;
        }
        if (!out->body.p) { db_reserve(&out->body, 1); if (out->body.p) out->body.p[0] = 0; }
        WideCharToMultiByte(CP_UTF8, 0, cur_url, -1, out->final_url, 1024, NULL, NULL);
        ok = 1;
        goto done;
    }

done:
    if (req)  WinHttpCloseHandle(req);
    if (conn) WinHttpCloseHandle(conn);
    if (sess) WinHttpCloseHandle(sess);
    out->ok = ok;
    return ok;
}
static int http_fetch(const wchar_t *url, const wchar_t *referer, struct http_res *out,
                      size_t max_body, int timeout_ms) {
    if (http_fetch_ex(url, referer, out, max_body, timeout_ms, 0)) return 1;
    /* 某些站点只接受 TLS 1.2，而 Win7 SP1 未装 KB3140245 时 WinHTTP 默认最高 TLS 1.0，
       显式限定 TLS 1.2 可绕开系统的默认协议限制 */
    return http_fetch_ex(url, referer, out, max_body, timeout_ms, 1);
}

/* ---- minimal JSON helpers ---- */

static const char *j_ws(const char *p) {
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    return p;
}

/* p points at opening quote; returns pointer just after closing quote */
static const char *j_skip_str(const char *p) {
    if (*p != '"') return p;
    p++;
    while (*p) {
        if (*p == '\\' && p[1]) { p += 2; continue; }
        if (*p == '"') return p + 1;
        p++;
    }
    return p;
}

static const char *j_skip_val(const char *p) {
    p = j_ws(p);
    if (*p == '"') return j_skip_str(p);
    if (*p == '{' || *p == '[') {
        int depth = 0;
        while (*p) {
            if (*p == '"') { p = j_skip_str(p); continue; }
            if (*p == '{' || *p == '[') depth++;
            else if (*p == '}' || *p == ']') { depth--; p++; if (depth == 0) return p; continue; }
            p++;
        }
        return p;
    }
    while (*p && *p != ',' && *p != '}' && *p != ']') p++;
    return p;
}

/* obj must point at '{'; returns pointer to the value of key (or NULL) */
static const char *j_obj_get(const char *obj, const char *key) {
    const char *p = j_ws(obj);
    size_t klen = strlen(key);
    if (*p != '{') return NULL;
    p++;
    for (;;) {
        const char *ks, *ke;
        size_t l;
        p = j_ws(p);
        if (!*p || *p == '}') return NULL;
        if (*p == ',') { p++; continue; }
        if (*p != '"') return NULL;
        ks = p + 1;
        ke = j_skip_str(p);
        l = (size_t)(ke - ks - 1);
        p = j_ws(ke);
        if (*p != ':') return NULL;
        p = j_ws(p + 1);
        if (l == klen && strncmp(ks, key, l) == 0) return p;
        p = j_skip_val(p);
    }
}

/* Unescape a JSON string value (v points at '"'). Returns malloc'd UTF-8 or NULL. */
static char *j_unescape_alloc(const char *v, int *out_len) {
    const char *p;
    char *out, *o;
    size_t cap;
    if (out_len) *out_len = 0;
    v = j_ws(v);
    if (*v != '"') return NULL;
    p = v + 1;
    cap = strlen(p) + 8;
    out = (char *)malloc(cap);
    if (!out) return NULL;
    o = out;
    while (*p && *p != '"') {
        if (*p == '\\' && p[1]) {
            char c = p[1];
            if (c == 'n' || c == 'r' || c == 't' || c == 'b' || c == 'f') {
                *o++ = (c == 'n') ? '\n' : (c == 'r' ? '\r' : (c == 't' ? '\t' : (c == 'b' ? '\b' : '\f')));
                p += 2;
            } else if (c == 'u') {
                unsigned cp = 0;
                int i;
                for (i = 0; i < 4 && p[2 + i]; i++) {
                    char h = p[2 + i];
                    cp <<= 4;
                    if (h >= '0' && h <= '9') cp |= (unsigned)(h - '0');
                    else if (h >= 'a' && h <= 'f') cp |= (unsigned)(h - 'a' + 10);
                    else if (h >= 'A' && h <= 'F') cp |= (unsigned)(h - 'A' + 10);
                }
                p += 6;
                if (cp >= 0xD800 && cp <= 0xDBFF && p[0] == '\\' && p[1] == 'u') {
                    unsigned lo = 0;
                    for (i = 0; i < 4 && p[2 + i]; i++) {
                        char h = p[2 + i];
                        lo <<= 4;
                        if (h >= '0' && h <= '9') lo |= (unsigned)(h - '0');
                        else if (h >= 'a' && h <= 'f') lo |= (unsigned)(h - 'a' + 10);
                        else if (h >= 'A' && h <= 'F') lo |= (unsigned)(h - 'A' + 10);
                    }
                    p += 6;
                    if (lo >= 0xDC00 && lo <= 0xDFFF)
                        cp = 0x10000u + ((cp - 0xD800u) << 10) + (lo - 0xDC00u);
                }
                if (cp < 0x80) *o++ = (char)cp;
                else if (cp < 0x800) {
                    *o++ = (char)(0xC0 | (cp >> 6));
                    *o++ = (char)(0x80 | (cp & 0x3F));
                } else if (cp < 0x10000) {
                    *o++ = (char)(0xE0 | (cp >> 12));
                    *o++ = (char)(0x80 | ((cp >> 6) & 0x3F));
                    *o++ = (char)(0x80 | (cp & 0x3F));
                } else {
                    *o++ = (char)(0xF0 | (cp >> 18));
                    *o++ = (char)(0x80 | ((cp >> 12) & 0x3F));
                    *o++ = (char)(0x80 | ((cp >> 6) & 0x3F));
                    *o++ = (char)(0x80 | (cp & 0x3F));
                }
            } else {
                *o++ = c;
                p += 2;
            }
        } else {
            *o++ = *p++;
        }
    }
    *o = 0;
    if (out_len) *out_len = (int)(o - out);
    return out;
}

static void j_copy_str(const char *v, char *out, int outsz) {
    int len = 0;
    char *s = j_unescape_alloc(v, &len);
    out[0] = 0;
    if (!s) return;
    if (len >= outsz) len = outsz - 1;
    memcpy(out, s, (size_t)len);
    out[len] = 0;
    free(s);
}

static void db_json_str(struct dynbuf *d, const char *s) {
    const unsigned char *p;
    db_puts(d, "\"");
    for (p = (const unsigned char *)s; *p; p++) {
        unsigned char c = *p;
        if (c == '"' || c == '\\') { char e[2]; e[0] = '\\'; e[1] = (char)c; db_append(d, e, 2); }
        else if (c == '\n') db_puts(d, "\\n");
        else if (c == '\r') db_puts(d, "\\r");
        else if (c == '\t') db_puts(d, "\\t");
        else if (c < 0x20) db_printf(d, "\\u%04x", c);
        else db_append(d, &c, 1);
    }
    db_puts(d, "\"");
}

/* ---- VOD item model ---- */

struct vod_ep { char ep[64]; char *url; };
struct vod_src {
    char site[48];
    char from[48];
    struct vod_ep *eps;
    int neps, cap;
};
struct vod_item {
    char name[200];
    char year[16];
    char remarks[64];
    char pic[512];
    struct vod_src srcs[VOD_MAX_SRCS];
    int nsrcs;
};

static void free_src(struct vod_src *s) {
    int i;
    for (i = 0; i < s->neps; i++) free(s->eps[i].url);
    free(s->eps);
    memset(s, 0, sizeof(*s));
}

static void free_item(struct vod_item *it) {
    int i;
    for (i = 0; i < it->nsrcs; i++) free_src(&it->srcs[i]);
    memset(it, 0, sizeof(*it));
}

static void add_ep(struct vod_src *src, const char *ep, const char *url) {
    struct vod_ep *e;
    if (src->neps == src->cap) {
        int nc = src->cap ? src->cap * 2 : 16;
        struct vod_ep *ne = (struct vod_ep *)realloc(src->eps, (size_t)nc * sizeof(*ne));
        if (!ne) return;
        src->eps = ne;
        src->cap = nc;
    }
    e = &src->eps[src->neps];
    strncpy(e->ep, ep, sizeof(e->ep) - 1);
    e->ep[sizeof(e->ep) - 1] = 0;
    e->url = _strdup(url);
    if (!e->url) return;
    src->neps++;
}

/* split in place: returns next token, advances *pp */
static char *split_next(char **pp, const char *delim) {
    char *s = *pp;
    char *d;
    size_t dl;
    if (!s) return NULL;
    dl = strlen(delim);
    d = strstr(s, delim);
    if (d) { *d = 0; *pp = d + dl; } else { *pp = NULL; }
    return s;
}

static int has_m3u8(const char *url) {
    char low[1200];
    char *q;
    strncpy(low, url, sizeof(low) - 1);
    low[sizeof(low) - 1] = 0;
    for (q = low; *q; q++) *q = (char)tolower((unsigned char)*q);
    return strstr(low, "m3u8") != NULL;
}

static int parse_item(const char *obj, const char *site, struct vod_item *it) {
    const char *v;
    char froms[2048];
    char *play = NULL, *urest, *frest;

    memset(it, 0, sizeof(*it));
    v = j_obj_get(obj, "vod_name");
    if (!v) return 0;
    j_copy_str(v, it->name, (int)sizeof(it->name));
    if (!it->name[0]) return 0;
    v = j_obj_get(obj, "vod_year");    if (v) j_copy_str(v, it->year, (int)sizeof(it->year));
    v = j_obj_get(obj, "vod_remarks"); if (v) j_copy_str(v, it->remarks, (int)sizeof(it->remarks));
    v = j_obj_get(obj, "vod_pic");     if (v) j_copy_str(v, it->pic, (int)sizeof(it->pic));

    froms[0] = 0;
    v = j_obj_get(obj, "vod_play_from");
    if (v) j_copy_str(v, froms, (int)sizeof(froms));
    v = j_obj_get(obj, "vod_play_url");
    if (!v) return 0;
    play = j_unescape_alloc(v, NULL);
    if (!play) return 0;

    urest = play;
    frest = froms;
    while (urest) {
        char *ug = split_next(&urest, "$$$");
        char *fg = split_next(&frest, "$$$");
        struct vod_src src;
        char *erest;
        memset(&src, 0, sizeof(src));
        strncpy(src.site, site, sizeof(src.site) - 1);
        if (fg) strncpy(src.from, fg, sizeof(src.from) - 1);
        erest = ug;
        while (erest) {
            char *seg = split_next(&erest, "#");
            char *dollar, *ep, *link;
            if (!seg || !*seg) continue;
            dollar = strchr(seg, '$');
            if (dollar) { *dollar = 0; ep = seg; link = dollar + 1; }
            else { ep = "播放"; link = seg; }
            if (link[0] == 'h' && has_m3u8(link)) add_ep(&src, ep, link);
        }
        if (src.neps > 0 && it->nsrcs < VOD_MAX_SRCS) it->srcs[it->nsrcs++] = src;
        else free_src(&src);
    }
    free(play);
    return it->nsrcs > 0;
}

static struct vod_item *parse_maccms(const char *body, const char *site, int *out_n,
                                     char *err, int errsz) {
    const char *root, *v, *p;
    struct vod_item *items = NULL;
    int n = 0, cap = 0;

    *out_n = 0;
    if (errsz > 0) err[0] = 0;
    root = j_ws(body);
    if (*root != '{') { snprintf(err, errsz, "not json"); return NULL; }
    v = j_obj_get(root, "code");
    if (v) {
        int code = atoi(j_ws(v));
        if (code != 1) {
            char msg[96] = "";
            const char *vm = j_obj_get(root, "msg");
            if (vm) j_copy_str(vm, msg, (int)sizeof(msg));
            snprintf(err, errsz, "%s (code %d)", msg[0] ? msg : "api error", code);
            return NULL;
        }
    }
    v = j_obj_get(root, "list");
    if (!v) return NULL;
    v = j_ws(v);
    if (*v != '[') return NULL;
    p = v + 1;
    for (;;) {
        p = j_ws(p);
        if (!*p || *p == ']') break;
        if (*p == ',') { p++; continue; }
        if (*p != '{') { p = j_skip_val(p); continue; }
        {
            struct vod_item it;
            if (parse_item(p, site, &it)) {
                if (n == cap) {
                    int nc = cap ? cap * 2 : 8;
                    struct vod_item *ni = (struct vod_item *)realloc(items, (size_t)nc * sizeof(*ni));
                    if (!ni) { free_item(&it); break; }
                    items = ni;
                    cap = nc;
                }
                items[n++] = it;
            }
        }
        p = j_skip_val(p);
    }
    *out_n = n;
    return items;
}

/* ---- concurrent site fetch ---- */

struct site_ctx {
    const char *name;
    const char *api;
    char wd_enc[768];
    struct vod_item *items;
    int nitems;
    int ok;
    int ms;
    char err[160];
};

static DWORD WINAPI vod_site_thread(LPVOID p) {
    struct site_ctx *ctx = (struct site_ctx *)p;
    DWORD t0 = GetTickCount();
    struct dynbuf url;
    struct http_res res;
    wchar_t wurl[4096];
    char *body;

    memset(&url, 0, sizeof(url));
    db_puts(&url, ctx->api);
    db_puts(&url, "/?ac=videolist&wd=");
    db_puts(&url, ctx->wd_enc);
    db_puts(&url, "&pg=1");
    MultiByteToWideChar(CP_UTF8, 0, url.p ? url.p : "", -1, wurl, 4096);
    db_free(&url);

    memset(&res, 0, sizeof(res));
    if (!http_fetch(wurl, NULL, &res, VOD_MAX_BODY, VOD_SITE_TIMEOUT_MS)) {
        snprintf(ctx->err, sizeof(ctx->err), "connect failed");
        db_free(&res.body);
        ctx->ms = (int)(GetTickCount() - t0);
        return 0;
    }
    ctx->ms = (int)(GetTickCount() - t0);
    if (res.status != 200) {
        snprintf(ctx->err, sizeof(ctx->err), "HTTP %d", res.status);
        db_free(&res.body);
        return 0;
    }
    body = res.body.p ? res.body.p : "";
    ctx->items = parse_maccms(body, ctx->name, &ctx->nitems, ctx->err, (int)sizeof(ctx->err));
    ctx->ok = (ctx->err[0] == 0);
    db_free(&res.body);
    return 0;
}

static void handle_vod_search(SOCKET c, const char *query) {
    char wd[256] = "";
    struct dynbuf enc;
    struct site_ctx *ctxs;
    HANDLE th[VOD_NSITES];
    int i, j, nthreads = 0;
    DWORD t0 = GetTickCount();
    struct vod_item *merged = NULL;
    int nmerged = 0, capm = 0;
    struct dynbuf out;

    if (query) {
        const char *q = query;
        if (strncmp(q, "wd=", 3) == 0) q += 3;
        strncpy(wd, q, sizeof(wd) - 1);
        url_decode(wd);
    }
    if (!wd[0]) { send_json(c, "{\"error\":\"missing wd\"}"); return; }

    memset(&enc, 0, sizeof(enc));
    pct_encode(wd, &enc);

    ctxs = (struct site_ctx *)calloc((size_t)VOD_NSITES, sizeof(*ctxs));
    if (!ctxs) { db_free(&enc); send_json(c, "{\"error\":\"oom\"}"); return; }
    memset(th, 0, sizeof(th));
    for (i = 0; i < VOD_NSITES; i++) {
        ctxs[i].name = VOD_SITES[i].name;
        ctxs[i].api = VOD_SITES[i].api;
        strncpy(ctxs[i].wd_enc, enc.p ? enc.p : "", sizeof(ctxs[i].wd_enc) - 1);
        th[i] = CreateThread(NULL, THREAD_STACK, vod_site_thread, &ctxs[i], 0, NULL);
        if (th[i]) nthreads++;
        else snprintf(ctxs[i].err, sizeof(ctxs[i].err), "thread failed");
    }
    if (nthreads > 0) WaitForMultipleObjects((DWORD)VOD_NSITES, th, TRUE, 15000);
    for (i = 0; i < VOD_NSITES; i++) if (th[i]) CloseHandle(th[i]);
    db_free(&enc);

    /* merge same-name items across sites */
    for (i = 0; i < VOD_NSITES; i++) {
        for (j = 0; j < ctxs[i].nitems; j++) {
            struct vod_item *src = &ctxs[i].items[j];
            int k, found = -1, s;
            for (k = 0; k < nmerged; k++)
                if (strcmp(merged[k].name, src->name) == 0) { found = k; break; }
            if (found < 0) {
                if (nmerged == capm) {
                    int nc = capm ? capm * 2 : 16;
                    struct vod_item *nm = (struct vod_item *)realloc(merged, (size_t)nc * sizeof(*nm));
                    if (!nm) { free_item(src); continue; }
                    merged = nm;
                    capm = nc;
                }
                merged[nmerged++] = *src;
                memset(src, 0, sizeof(*src));
            } else {
                struct vod_item *dst = &merged[found];
                if (!dst->pic[0]) strncpy(dst->pic, src->pic, sizeof(dst->pic) - 1);
                if (!dst->year[0]) strncpy(dst->year, src->year, sizeof(dst->year) - 1);
                if (!dst->remarks[0]) strncpy(dst->remarks, src->remarks, sizeof(dst->remarks) - 1);
                for (s = 0; s < src->nsrcs; s++) {
                    int dup = 0, t;
                    for (t = 0; t < dst->nsrcs; t++)
                        if (strcmp(dst->srcs[t].site, src->srcs[s].site) == 0 &&
                            strcmp(dst->srcs[t].from, src->srcs[s].from) == 0) { dup = 1; break; }
                    if (!dup && dst->nsrcs < VOD_MAX_SRCS) {
                        dst->srcs[dst->nsrcs++] = src->srcs[s];
                        memset(&src->srcs[s], 0, sizeof(src->srcs[s]));
                    }
                }
                free_item(src);
            }
        }
    }

    /* sort: exact match first, then more sources, then name */
    for (i = 1; i < nmerged; i++) {
        struct vod_item key = merged[i];
        int ea = (strcmp(key.name, wd) == 0);
        j = i - 1;
        while (j >= 0) {
            int eb = (strcmp(merged[j].name, wd) == 0);
            int better = (ea > eb) || (ea == eb && key.nsrcs > merged[j].nsrcs) ||
                         (ea == eb && key.nsrcs == merged[j].nsrcs && strcmp(key.name, merged[j].name) < 0);
            if (!better) break;
            merged[j + 1] = merged[j];
            j--;
        }
        merged[j + 1] = key;
    }
    while (nmerged > VOD_MAX_ITEMS) { nmerged--; free_item(&merged[nmerged]); }

    memset(&out, 0, sizeof(out));
    db_puts(&out, "{\"items\":[");
    for (i = 0; i < nmerged; i++) {
        int s, e;
        if (i) db_puts(&out, ",");
        db_puts(&out, "{\"name\":");    db_json_str(&out, merged[i].name);
        db_puts(&out, ",\"year\":");    db_json_str(&out, merged[i].year);
        db_puts(&out, ",\"remarks\":"); db_json_str(&out, merged[i].remarks);
        db_puts(&out, ",\"pic\":");     db_json_str(&out, merged[i].pic);
        db_puts(&out, ",\"sources\":[");
        for (s = 0; s < merged[i].nsrcs; s++) {
            struct vod_src *ss = &merged[i].srcs[s];
            if (s) db_puts(&out, ",");
            db_puts(&out, "{\"site\":"); db_json_str(&out, ss->site);
            db_puts(&out, ",\"from\":"); db_json_str(&out, ss->from);
            db_puts(&out, ",\"episodes\":[");
            for (e = 0; e < ss->neps; e++) {
                if (e) db_puts(&out, ",");
                db_puts(&out, "{\"ep\":");  db_json_str(&out, ss->eps[e].ep);
                db_puts(&out, ",\"url\":"); db_json_str(&out, ss->eps[e].url);
                db_puts(&out, "}");
            }
            db_puts(&out, "]}");
        }
        db_puts(&out, "]}");
    }
    db_puts(&out, "],\"sites\":[");
    for (i = 0; i < VOD_NSITES; i++) {
        if (i) db_puts(&out, ",");
        db_puts(&out, "{\"name\":"); db_json_str(&out, ctxs[i].name);
        db_puts(&out, ctxs[i].ok ? ",\"ok\":true" : ",\"ok\":false");
        db_printf(&out, ",\"ms\":%d,\"hits\":%d,\"error\":", ctxs[i].ms, ctxs[i].nitems);
        db_json_str(&out, ctxs[i].ok ? "" : ctxs[i].err);
        db_puts(&out, "}");
    }
    db_printf(&out, "],\"took_ms\":%d}", (int)(GetTickCount() - t0));

    send_json(c, out.p ? out.p : "{}");
    db_free(&out);

    for (i = 0; i < nmerged; i++) free_item(&merged[i]);
    free(merged);
    for (i = 0; i < VOD_NSITES; i++) {
        for (j = 0; j < ctxs[i].nitems; j++) free_item(&ctxs[i].items[j]);
        free(ctxs[i].items);
    }
    free(ctxs);
}

static void handle_vod_sources(SOCKET c) {
    struct dynbuf out;
    int i;
    memset(&out, 0, sizeof(out));
    db_puts(&out, "{\"sources\":[");
    for (i = 0; i < VOD_NSITES; i++) {
        if (i) db_puts(&out, ",");
        db_puts(&out, "{\"name\":"); db_json_str(&out, VOD_SITES[i].name);
        db_puts(&out, ",\"api\":");  db_json_str(&out, VOD_SITES[i].api);
        db_puts(&out, ",\"enabled\":true,\"disabled\":false,\"fails\":0}");
    }
    db_puts(&out, "]}");
    send_json(c, out.p ? out.p : "{}");
    db_free(&out);
}

static void send_bytes(SOCKET c, const char *ctype, const void *data, size_t len) {
    char head[512];
    int hlen = snprintf(head, sizeof(head),
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: %s\r\n"
        "Content-Length: %u\r\n"
        "Cache-Control: no-cache\r\n"
        "Connection: close\r\n\r\n",
        ctype, (unsigned int)len);
    send_all(c, head, hlen);
    send_all(c, (const char *)data, (int)len);
}

/* rewrite URI="..." inside #EXT-X-KEY / #EXT-X-MAP lines */
static void rewrite_attr_uri(struct dynbuf *out, const char *line, const char *base, const char *ref) {
    const char *u = strstr(line, "URI=\"");
    if (!(strncmp(line, "#EXT-X-KEY", 10) == 0 || strncmp(line, "#EXT-X-MAP", 10) == 0) || !u) {
        db_puts(out, line);
        return;
    }
    {
        const char *start = u + 5;
        const char *end = strchr(start, '"');
        char abs_url[2048], tmp[4096];
        struct dynbuf enc;
        if (!end) { db_puts(out, line); return; }
        {
            int l = (int)(end - start);
            if (l > (int)sizeof(abs_url) - 1) l = (int)sizeof(abs_url) - 1;
            memcpy(abs_url, start, (size_t)l);
            abs_url[l] = 0;
        }
        resolve_url(base, abs_url, tmp, sizeof(tmp));
        memset(&enc, 0, sizeof(enc));
        {
            int pre = (int)(start - line);
            db_append(out, line, (size_t)pre);
        }
        db_puts(out, "/api/vod/proxy?url=");
        pct_encode(tmp, &enc);
        db_puts(out, enc.p ? enc.p : "");
        if (ref && ref[0]) {
            db_puts(out, "&r=");
            db_free(&enc);
            pct_encode(ref, &enc);
            db_puts(out, enc.p ? enc.p : "");
        }
        db_free(&enc);
        db_puts(out, end);
    }
}


/* 部分采集站把 JPEG 广告/封面拼在 TS 分片前面，并用 .jpeg 扩展名伪装。
   剥掉 JPEG 前缀，只把后面的纯 MPEG-TS 交给 hls.js，兼容 Win7 老浏览器 MSE。 */
static void strip_jpeg_prefix(const char **out_data, size_t *out_len) {
    const unsigned char *p = (const unsigned char *)*out_data;
    size_t n = *out_len, start_from = 0, i, lim;
    int found = 0;
    if (n < 16 || p[0] != 0xFF || p[1] != 0xD8) return;
    for (i = 2; i + 1 < n; i++) {
        if (p[i] == 0xFF && p[i + 1] == 0xD9) { start_from = i + 2; found = 1; break; }
    }
    if (!found) return;
    lim = n < start_from + 4096 ? n : start_from + 4096;
    for (i = start_from; i < lim; i++) {
        if (p[i] == 0x47 && i + 3 * 188 < n && p[i + 188] == 0x47 &&
            p[i + 2 * 188] == 0x47 && p[i + 3 * 188] == 0x47) {
            *out_data = (const char *)(p + i);
            *out_len = n - i;
            return;
        }
    }
    if (start_from < n && p[start_from] == 0x47) {
        *out_data = (const char *)(p + start_from);
        *out_len = n - start_from;
    }
}



static void handle_vod_proxy(SOCKET c, const char *query) {
    char raw_url[2048] = "";
    char ref[1024] = "";
    wchar_t wurl[4096], wref[2048];
    struct http_res res;
    char *u, *r;

    if (query) {
        u = strstr(query, "url=");
        if (u) {
            char *amp;
            u += 4;
            amp = strchr(u, '&');
            if (amp) *amp = 0;
            strncpy(raw_url, u, sizeof(raw_url) - 1);
            url_decode(raw_url);
            if (amp) {
                r = strstr(amp + 1, "r=");
                if (r) {
                    r += 2;
                    amp = strchr(r, '&');
                    if (amp) *amp = 0;
                    strncpy(ref, r, sizeof(ref) - 1);
                    url_decode(ref);
                }
            }
        }
    }
    if (raw_url[0] != 'h' ||
        (strncmp(raw_url, "http://", 7) != 0 && strncmp(raw_url, "https://", 8) != 0)) {
        send_json(c, "{\"error\":\"bad url\"}");
        return;
    }
    MultiByteToWideChar(CP_UTF8, 0, raw_url, -1, wurl, 4096);
    if (ref[0]) MultiByteToWideChar(CP_UTF8, 0, ref, -1, wref, 2048);

    memset(&res, 0, sizeof(res));
    if (!http_fetch(wurl, ref[0] ? wref : NULL, &res, VOD_MAX_MEDIA, 15000)) {
        fprintf(stderr, "[vod/proxy] http_fetch 失败: %s\n", raw_url);
        const char *m = "upstream error";
        char head[256];
        int hlen = snprintf(head, sizeof(head),
            "HTTP/1.1 502 Bad Gateway\r\nContent-Type: text/plain\r\nContent-Length: %u\r\nConnection: close\r\n\r\n",
            (unsigned int)strlen(m));
        send_all(c, head, hlen);
        send_all(c, m, (int)strlen(m));
        db_free(&res.body);
        return;
    }
    if (res.status != 200) {
        char m[64], head[256];
        int hlen;
        snprintf(m, sizeof(m), "upstream %d", res.status);
        hlen = snprintf(head, sizeof(head),
            "HTTP/1.1 502 Bad Gateway\r\nContent-Type: text/plain\r\nContent-Length: %u\r\nConnection: close\r\n\r\n",
            (unsigned int)strlen(m));
        send_all(c, head, hlen);
        send_all(c, m, (int)strlen(m));
        db_free(&res.body);
        return;
    }

    {
        const char *body = res.body.p ? res.body.p : "";
        int is_m3u8 = (strstr(res.content_type, "mpegurl") != NULL) || is_extm3u(body);
        if (is_m3u8) {
            struct dynbuf out;
            const char *p = body;
            memset(&out, 0, sizeof(out));
            while (*p) {
                const char *end = strchr(p, '\n');
                int len = end ? (int)(end - p) : (int)strlen(p);
                char line[4096];
                while (len > 0 && (p[len - 1] == '\r' || p[len - 1] == ' ' || p[len - 1] == '\t')) len--;
                if (len > (int)sizeof(line) - 1) len = (int)sizeof(line) - 1;
                memcpy(line, p, (size_t)len);
                line[len] = 0;
                if (len > 0) {
                    if (line[0] == '#') {
                        rewrite_attr_uri(&out, line, res.final_url, ref);
                        db_puts(&out, "\n");
                    } else {
                        char abs_url[2048];
                        struct dynbuf enc;
                        resolve_url(res.final_url, line, abs_url, sizeof(abs_url));
                        memset(&enc, 0, sizeof(enc));
                        db_puts(&out, "/api/vod/proxy?url=");
                        pct_encode(abs_url, &enc);
                        db_puts(&out, enc.p ? enc.p : "");
                        if (ref[0]) {
                            db_puts(&out, "&r=");
                            db_free(&enc);
                            pct_encode(ref, &enc);
                            db_puts(&out, enc.p ? enc.p : "");
                        }
                        db_free(&enc);
                        db_puts(&out, "\n");
                    }
                }
                if (!end) break;
                p = end + 1;
            }
            send_bytes(c, "application/vnd.apple.mpegurl", out.p ? out.p : "", out.len);
            db_free(&out);
        } else {
            const char *ct = res.content_type[0] ? res.content_type : "video/mp2t";
            const char *data = body;
            size_t dlen = res.body.len;
            if (strstr(ct, "image/") != NULL || strstr(ct, "image/jpeg") != NULL) {
                strip_jpeg_prefix(&data, &dlen);
                ct = "video/mp2t";
            } else {
                strip_jpeg_prefix(&data, &dlen);
            }
            send_bytes(c, ct, data, dlen);
        }
    }
    db_free(&res.body);
}

/* ---------------- HTTP server ---------------- */

#define IDLE_EXIT_MS (180 * 1000)

static volatile LONG g_last_activity = 0;
static volatile LONG g_quit_requested = 0;

static void touch_activity(void) {
    InterlockedExchange(&g_last_activity, (LONG)GetTickCount());
}

struct client_arg {
    SOCKET c;
};

static DWORD WINAPI client_thread(LPVOID p) {
    struct client_arg *arg = (struct client_arg *)p;
    SOCKET c = arg->c;
    char req[6144];
    int n;
    char *sp, *end, *q;
    const struct asset *a;
    char head[512];
    int hlen;

    free(arg);
    touch_activity();
    /* Read request line + headers in one recv (loopback delivers them together). */
    n = recv(c, req, (int)sizeof(req) - 1, 0);
    if (n <= 0) { closesocket(c); return 0; }
    req[n] = '\0';

    sp = strchr(req, ' ');
    if (!sp) { closesocket(c); return 0; }
    end = strchr(sp + 1, ' ');
    if (!end) { closesocket(c); return 0; }
    *end = '\0';
    q = strchr(sp + 1, '?');
    if (q) *q = '\0';

    if (strncmp(req, "GET ", 4) == 0 && strcmp(sp + 1, "/api/probe") == 0) {
        char *query = q ? q + 1 : NULL;
        handle_probe(c, query);
        closesocket(c);
        return 0;
    }
    if (strncmp(req, "GET ", 4) == 0 && strcmp(sp + 1, "/api/quit") == 0) {
        const char *body = "bye";
        hlen = snprintf(head, sizeof(head),
            "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: %u\r\nConnection: close\r\n\r\n",
            (unsigned int)strlen(body));
        send_all(c, head, hlen);
        send_all(c, body, (int)strlen(body));
        closesocket(c);
        InterlockedExchange(&g_quit_requested, 1);
        return 0;
    }
    if (strncmp(req, "GET ", 4) == 0 && strcmp(sp + 1, "/api/vod/search") == 0) {
        handle_vod_search(c, q ? q + 1 : NULL);
        closesocket(c);
        return 0;
    }
    if (strncmp(req, "GET ", 4) == 0 && strcmp(sp + 1, "/api/vod/sources") == 0) {
        handle_vod_sources(c);
        closesocket(c);
        return 0;
    }
    if (strncmp(req, "GET ", 4) == 0 && strcmp(sp + 1, "/api/vod/proxy") == 0) {
        handle_vod_proxy(c, q ? q + 1 : NULL);
        closesocket(c);
        return 0;
    }
    if (strncmp(req, "GET ", 4) == 0 && strcmp(sp + 1, "/api/ping") == 0) {
        const char *body = win7_tls12_ready() ? "UU-Player OK" : "UU-Player OK TLS12_MISSING";
        hlen = snprintf(head, sizeof(head),
            "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: %u\r\nConnection: close\r\n\r\n",
            (unsigned int)strlen(body));
        send_all(c, head, hlen);
        send_all(c, body, (int)strlen(body));
        closesocket(c);
        return 0;
    }

    a = find_asset(sp + 1);
    if (a && strncmp(req, "GET ", 4) == 0) {
        hlen = snprintf(head, sizeof(head),
            "HTTP/1.1 200 OK\r\n"
            "Content-Type: %s\r\n"
            "Content-Length: %u\r\n"
            "Cache-Control: no-cache\r\n"
            "Connection: close\r\n\r\n",
            a->type, a->len);
        send_all(c, head, hlen);
        send_all(c, (const char *)a->data, (int)a->len);
    } else {
        const char *body = "404 Not Found";
        hlen = snprintf(head, sizeof(head),
            "HTTP/1.1 404 Not Found\r\n"
            "Content-Type: text/plain; charset=utf-8\r\n"
            "Content-Length: %u\r\n"
            "Connection: close\r\n\r\n",
            (unsigned int)strlen(body));
        send_all(c, head, hlen);
        send_all(c, body, (int)strlen(body));
    }
    closesocket(c);
    return 0;
}

static void open_browser(int port) {
    char url[128];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/", port);
    ShellExecuteA(NULL, "open", url, NULL, NULL, SW_SHOWNORMAL);
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmdLine, int nCmdShow) {
    WSADATA wsa;
    SOCKET srv, c;
    struct sockaddr_in addr;

    (void)hInst; (void)hPrev; (void)lpCmdLine; (void)nCmdShow;

    /* Single instance: binding 127.0.0.1:8099 is itself the arbiter.
       If another copy is already serving, just open the browser and exit. */
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return 1;
    srv = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (srv == INVALID_SOCKET) { WSACleanup(); return 1; }
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(PLAYER_PORT);
    if (bind(srv, (struct sockaddr *)&addr, sizeof(addr)) != 0 ||
        listen(srv, 16) != 0) {
        /* 8099 already owned: another instance is serving.
           Open the browser for the existing instance, then exit without spawning
           a second server process. */
        closesocket(srv);
        WSACleanup();
        open_browser(PLAYER_PORT);
        return 0;
    }

    touch_activity();
    open_browser(PLAYER_PORT);

    while (!InterlockedCompareExchange(&g_quit_requested, 0, 0)) {
        struct client_arg *arg;
        HANDLE th;
        fd_set fds;
        struct timeval tv;
        int idle_ms;

        idle_ms = (int)(GetTickCount() - (DWORD)g_last_activity);
        if (idle_ms >= IDLE_EXIT_MS) break;   /* idle 180s -> exit */

        FD_ZERO(&fds);
        FD_SET(srv, &fds);
        tv.tv_sec = 2;
        tv.tv_usec = 0;
        if (select(0, &fds, NULL, NULL, &tv) <= 0) continue;   /* timeout or error */

        c = accept(srv, NULL, NULL);
        if (c == INVALID_SOCKET) break;
        arg = (struct client_arg *)malloc(sizeof(*arg));
        if (!arg) { closesocket(c); continue; }
        arg->c = c;
        th = CreateThread(NULL, THREAD_STACK, client_thread, arg, 0, NULL);
        if (!th) {
            closesocket(c);
            free(arg);
        } else {
            CloseHandle(th);   /* do not leak the thread handle */
        }
    }
    closesocket(srv);
    WSACleanup();
    return 0;
}
