#include "http.h"
#include <windows.h>
#include <winhttp.h>
#include <fstream>
#include <sstream>

namespace px {

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

std::string narrow(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

std::string readFile(const std::string& path) {
    std::ifstream f(widen(path).c_str(), std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

bool writeFile(const std::string& path, const std::string& bytes) {
    std::ofstream f(widen(path).c_str(), std::ios::binary);
    f.write(bytes.data(), (std::streamsize)bytes.size());
    return (bool)f;
}

std::string HttpResponse::summary() const {
    if (status == 0) return "No answer from the service: " + error;
    // Services wrap their reason in JSON. Pull out the human sentence.
    std::string reason;
    size_t at = body.find("\"message\"");
    if (at != std::string::npos) {
        size_t q1 = body.find('"', body.find(':', at) + 1);
        size_t q2 = q1;
        while (q1 != std::string::npos && (q2 = body.find('"', q2 + 1)) != std::string::npos && body[q2 - 1] == '\\') {}
        if (q1 != std::string::npos && q2 != std::string::npos) reason = body.substr(q1 + 1, q2 - q1 - 1);
    }
    if (reason.empty()) {
        reason = body.substr(0, 200);
        for (char& c : reason)
            if (c == '\n' || c == '\r') c = ' ';
    }
    std::string hint;
    if (status == 401 || status == 403) hint = "The service refused the key. Open Settings, paste a valid key for this service and press Test. ";
    else if (status == 404) hint = "The service does not know this address or model name. Check them in Settings. ";
    else if (status == 429) hint = "The service says too many requests or no quota left. Wait a little, or check the account. ";
    else if (status >= 500) hint = "The service had a problem on its side. Try again in a moment. ";
    return hint + "(" + std::to_string(status) + (reason.empty() ? "" : ": " + reason) + ")";
}

namespace {

struct Handle {
    HINTERNET h = nullptr;
    ~Handle() { if (h) WinHttpCloseHandle(h); }
    operator HINTERNET() const { return h; }
};

std::string lastError(const char* what) {
    DWORD code = GetLastError();
    const char* hint = "";
    switch (code) {
        case ERROR_WINHTTP_TIMEOUT: hint = " (timed out)"; break;
        case ERROR_WINHTTP_NAME_NOT_RESOLVED: hint = " (server name not found: check the URL and the network)"; break;
        case ERROR_WINHTTP_CANNOT_CONNECT: hint = " (cannot connect: is the server running, is a proxy or firewall in the way?)"; break;
        case ERROR_WINHTTP_SECURE_FAILURE: hint = " (TLS certificate problem)"; break;
        case ERROR_WINHTTP_CONNECTION_ERROR: hint = " (connection dropped)"; break;
    }
    return std::string(what) + " failed, Windows error " + std::to_string(code) + hint;
}

}  // namespace

HttpResponse httpRequest(const std::string& method, const std::string& url, const Headers& headers, const std::string& body,
                         int timeoutSeconds, const std::atomic<bool>* cancel) {
    HttpResponse out;
    std::wstring wurl = widen(url);
    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof parts;
    wchar_t host[512], path[4096];
    parts.lpszHostName = host; parts.dwHostNameLength = 512;
    parts.lpszUrlPath = path; parts.dwUrlPathLength = 4096;
    if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &parts)) { out.error = "not a valid URL: " + url; return out; }
    std::wstring fullPath = path;  // WinHTTP puts the query string into the path when no extra buffer is given

    Handle session{WinHttpOpen(L"PlushStudio/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0)};
    if (!session) { out.error = lastError("WinHttpOpen"); return out; }
    int ms = timeoutSeconds * 1000;
    WinHttpSetTimeouts(session, 15000, 15000, ms, ms);
    Handle connect{WinHttpConnect(session, host, parts.nPort, 0)};
    if (!connect) { out.error = lastError("connect"); return out; }
    DWORD flags = parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0;
    Handle request{WinHttpOpenRequest(connect, widen(method).c_str(), fullPath.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags)};
    if (!request) { out.error = lastError("open request"); return out; }
    DWORD decompress = WINHTTP_DECOMPRESSION_FLAG_ALL;
    WinHttpSetOption(request, WINHTTP_OPTION_DECOMPRESSION, &decompress, sizeof decompress);
    std::wstring headerText;
    for (auto& h : headers) headerText += widen(h.first + ": " + h.second + "\r\n");
    if (!headerText.empty()) WinHttpAddRequestHeaders(request, headerText.c_str(), (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
    if (!WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, body.empty() ? WINHTTP_NO_REQUEST_DATA : (LPVOID)body.data(),
                            (DWORD)body.size(), (DWORD)body.size(), 0)) { out.error = lastError("send"); return out; }
    if (!WinHttpReceiveResponse(request, nullptr)) { out.error = lastError("receive"); return out; }
    DWORD status = 0, size = sizeof status;
    WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
    for (;;) {
        if (cancel && cancel->load()) { out.error = "cancelled"; return out; }
        DWORD available = 0;
        if (!WinHttpQueryDataAvailable(request, &available)) { out.error = lastError("read"); return out; }
        if (!available) break;
        size_t old = out.body.size();
        out.body.resize(old + available);
        DWORD got = 0;
        if (!WinHttpReadData(request, out.body.data() + old, available, &got)) { out.error = lastError("read"); return out; }
        out.body.resize(old + got);
    }
    out.status = (int)status;
    return out;
}

static const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string base64Encode(const std::string& in) {
    std::string out;
    out.reserve((in.size() + 2) / 3 * 4);
    for (size_t i = 0; i < in.size(); i += 3) {
        unsigned v = (unsigned char)in[i] << 16;
        if (i + 1 < in.size()) v |= (unsigned char)in[i + 1] << 8;
        if (i + 2 < in.size()) v |= (unsigned char)in[i + 2];
        out.push_back(kB64[(v >> 18) & 63]);
        out.push_back(kB64[(v >> 12) & 63]);
        out.push_back(i + 1 < in.size() ? kB64[(v >> 6) & 63] : '=');
        out.push_back(i + 2 < in.size() ? kB64[v & 63] : '=');
    }
    return out;
}

std::string base64Decode(const std::string& in) {
    int table[256];
    for (int& t : table) t = -1;
    for (int i = 0; i < 64; ++i) table[(unsigned char)kB64[i]] = i;
    table[(unsigned char)'-'] = 62; table[(unsigned char)'_'] = 63;  // URL-safe variant
    std::string out;
    unsigned buffer = 0;
    int bits = 0;
    for (unsigned char c : in) {
        if (table[c] < 0) continue;
        buffer = (buffer << 6) | (unsigned)table[c];
        bits += 6;
        if (bits >= 8) { bits -= 8; out.push_back((char)((buffer >> bits) & 255)); }
    }
    return out;
}

}  // namespace px
