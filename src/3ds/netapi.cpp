#include "netapi.hpp"

#include <3ds.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace rhythia3ds {
namespace {

bool g_httpInited = false;

std::string resultHex(Result r) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "0x%08lx", static_cast<unsigned long>(r));
    return buf;
}

bool isRedirect(long status) {
    return (status >= 301 && status <= 303) || status == 307 || status == 308;
}

HttpResponse performRequest(HTTPC_RequestMethod method, const std::string& initialUrl,
                            const std::string* postBody, size_t maxBytes) {
    HttpResponse resp;
    if (!httpInit()) {
        resp.error = "httpcInit failed";
        return resp;
    }

    std::string url = initialUrl;
    for (int hop = 0; hop <= 5; ++hop) {
        httpcContext context;
        u32 useProxy = (method == HTTPC_METHOD_GET) ? 1 : 0;
        Result rc = httpcOpenContext(&context, method, url.c_str(), useProxy);
        if (R_FAILED(rc)) {
            resp.error = "httpcOpenContext failed " + resultHex(rc) + " url=" + url;
            return resp;
        }
        httpcSetSSLOpt(&context, SSLCOPT_DisableVerify);
        httpcSetKeepAlive(&context, HTTPC_KEEPALIVE_ENABLED);
        httpcAddRequestHeaderField(&context, "User-Agent", "Rhythia3DS/1.0 (Nintendo 3DS)");
        if (method == HTTPC_METHOD_POST) {
            httpcAddRequestHeaderField(&context, "Content-Type", "application/json");
            if (postBody) {
                rc = httpcAddPostDataRaw(&context, reinterpret_cast<const u32*>(postBody->data()),
                                         static_cast<u32>(postBody->size()));
                if (R_FAILED(rc)) {
                    httpcCloseContext(&context);
                    resp.error = "httpcAddPostDataRaw failed " + resultHex(rc);
                    return resp;
                }
            }
        }

        rc = httpcBeginRequest(&context);
        if (R_FAILED(rc)) {
            httpcCloseContext(&context);
            resp.error = "httpcBeginRequest failed " + resultHex(rc) + " url=" + url;
            return resp;
        }

        u32 status = 0;
        rc = httpcGetResponseStatusCode(&context, &status);
        if (R_FAILED(rc)) {
            httpcCloseContext(&context);
            resp.error = "httpcGetResponseStatusCode failed " + resultHex(rc);
            return resp;
        }
        resp.statusCode = static_cast<long>(status);

        if (isRedirect(resp.statusCode)) {
            char location[4096];
            location[0] = '\0';
            rc = httpcGetResponseHeader(&context, "Location", location, sizeof(location) - 1);
            httpcCloseContext(&context);
            if (R_FAILED(rc) || location[0] == '\0' || hop == 5) {
                resp.error = "redirect without Location (status " + std::to_string(resp.statusCode) + ")";
                return resp;
            }
            url = location;
            continue;
        }

        std::vector<std::uint8_t> body;
        u8* buf = static_cast<u8*>(std::malloc(0x1000));
        if (!buf) {
            httpcCloseContext(&context);
            resp.error = "out of memory";
            return resp;
        }
        size_t size = 0;
        bool tooLarge = false;
        while (true) {
            u32 readsize = 0;
            rc = httpcDownloadData(&context, buf + size, 0x1000, &readsize);
            size += readsize;
            if (rc == static_cast<s32>(HTTPC_RESULTCODE_DOWNLOADPENDING)) {
                if (size > maxBytes) {
                    tooLarge = true;
                    break;
                }
                u8* grown = static_cast<u8*>(std::realloc(buf, size + 0x1000));
                if (!grown) {
                    std::free(buf);
                    httpcCloseContext(&context);
                    resp.error = "out of memory";
                    return resp;
                }
                buf = grown;
                continue;
            }
            break;
        }
        httpcCloseContext(&context);
        if (tooLarge) {
            std::free(buf);
            resp.error = "response exceeds max size";
            return resp;
        }
        if (R_FAILED(rc)) {
            std::free(buf);
            resp.error = "httpcDownloadData failed " + resultHex(rc) +
                         " after " + std::to_string(size) + " bytes";
            return resp;
        }
        if (size > 0) body.assign(buf, buf + size);
        std::free(buf);
        resp.body = std::move(body);
        if (resp.statusCode != 200) {
            resp.error = "HTTP status " + std::to_string(resp.statusCode);
            return resp;
        }
        resp.ok = true;
        return resp;
    }
    resp.error = "too many redirects";
    return resp;
}

} // namespace

bool httpInit() {
    if (g_httpInited) return true;
    Result rc = httpcInit(4 * 1024 * 1024);
    g_httpInited = R_SUCCEEDED(rc);
    return g_httpInited;
}

void httpExit() {
    if (g_httpInited) {
        httpcExit();
        g_httpInited = false;
    }
}

HttpResponse httpPostJson(const std::string& url, const std::string& jsonBody) {
    return performRequest(HTTPC_METHOD_POST, url, &jsonBody, 4 * 1024 * 1024);
}

HttpResponse httpGet(const std::string& url, size_t maxBytes) {
    return performRequest(HTTPC_METHOD_GET, url, nullptr, maxBytes);
}

} // namespace rhythia3ds
