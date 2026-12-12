#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace rhythia3ds {

struct HttpResponse {
    bool ok = false;
    long statusCode = 0;
    std::string error;
    std::vector<std::uint8_t> body;
};

bool httpInit();
void httpExit();
HttpResponse httpPostJson(const std::string& url, const std::string& jsonBody);
HttpResponse httpGet(const std::string& url, size_t maxBytes = 32 * 1024 * 1024);

} // namespace rhythia3ds
