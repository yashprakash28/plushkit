// Minimal HTTPS client on top of WinHTTP (part of Windows, nothing to install), plus the
// few text helpers the AI providers need.
#pragma once
#include <atomic>
#include <string>
#include <utility>
#include <vector>

namespace px {

struct HttpResponse {
    int status = 0;          // 0 = the request never got an answer, see `error`
    std::string body;
    std::string error;
    bool ok() const { return status >= 200 && status < 300; }
    // One line that is safe to show: status plus the start of the body.
    std::string summary() const;
};

using Headers = std::vector<std::pair<std::string, std::string>>;

HttpResponse httpRequest(const std::string& method, const std::string& url, const Headers& headers = {},
                         const std::string& body = {}, int timeoutSeconds = 120, const std::atomic<bool>* cancel = nullptr);

std::string base64Encode(const std::string& bytes);
std::string base64Decode(const std::string& text);
std::string readFile(const std::string& path);
bool writeFile(const std::string& path, const std::string& bytes);
std::wstring widen(const std::string& utf8);
std::string narrow(const std::wstring& wide);

}  // namespace px
