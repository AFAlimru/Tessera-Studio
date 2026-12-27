#include "Updater.h"

#include "PackKit.h"
#include "StudioText.h"

#include "core/java/ZipAssets.h"

#include <nlohmann/json.hpp>

#include <Windows.h>
#include <winhttp.h>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <memory>
#include <sstream>

#ifndef TESSERA_STUDIO_VERSION
#define TESSERA_STUDIO_VERSION "0.0.0"
#endif

namespace tessera::studio::update {

namespace fs = std::filesystem;

namespace {

std::wstring wide(std::string const& s) {
    if (s.empty()) return {};
    int const    n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}

fs::path exePath() {
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        DWORD const n = GetModuleFileNameW(nullptr, buf.data(), DWORD(buf.size()));
        if (n < buf.size()) {
            buf.resize(n);
            return fs::path(buf);
        }
        buf.resize(buf.size() * 2);
    }
}

bool isWeb(std::string const& s) { return s.starts_with("https://") || s.starts_with("http://"); }

struct Handle {
    HINTERNET h = nullptr;
    ~Handle() {
        if (h) WinHttpCloseHandle(h);
    }
};

// GET over https; the body goes to `sink` piece by piece.
bool httpGet(std::string const& url, std::function<void(char const*, size_t)> const& sink, std::function<void(uint64_t, uint64_t)> const& progress,
             std::string& error) {
    std::wstring const wurl = wide(url);
    URL_COMPONENTS     uc{sizeof(uc)};
    wchar_t            host[256]{}, path[4096]{};
    uc.lpszHostName = host, uc.dwHostNameLength = DWORD(std::size(host));
    uc.lpszUrlPath = path, uc.dwUrlPathLength = DWORD(std::size(path));
    wchar_t extra[4096]{};
    uc.lpszExtraInfo = extra, uc.dwExtraInfoLength = DWORD(std::size(extra));
    if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc)) return error = T().updErrAddress, false;
    Handle session{WinHttpOpen(L"TesseraStudio-Updater", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0)};
    if (!session.h) return error = T().updErrConnect, false;
    WinHttpSetTimeouts(session.h, 10000, 10000, 15000, 30000);
    Handle conn{WinHttpConnect(session.h, host, uc.nPort, 0)};
    if (!conn.h) return error = T().updErrConnect, false;
    std::wstring const target = std::wstring(path) + extra;
    Handle req{WinHttpOpenRequest(conn.h, L"GET", target.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                  uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0)};
    if (!req.h) return error = T().updErrConnect, false;
    wchar_t const* headers = L"Accept: application/vnd.github+json, application/octet-stream\r\n";
    if (!WinHttpSendRequest(req.h, headers, DWORD(-1L), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) || !WinHttpReceiveResponse(req.h, nullptr))
        return error = tr(T().updErrNoAnswer, GetLastError()), false;
    DWORD status = 0, len = sizeof(status);
    WinHttpQueryHeaders(req.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &len, WINHTTP_NO_HEADER_INDEX);
    if (status != 200) return error = tr(T().updErrHttp, status), false;
    uint64_t total = 0;
    {
        wchar_t cl[32]{};
        DWORD   cll = sizeof(cl);
        if (WinHttpQueryHeaders(req.h, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, cl, &cll, WINHTTP_NO_HEADER_INDEX)) total = _wcstoui64(cl, nullptr, 10);
    }
    uint64_t          done = 0;
    std::vector<char> buf(64 * 1024);
    for (;;) {
        DWORD got = 0;
        if (!WinHttpReadData(req.h, buf.data(), DWORD(buf.size()), &got)) return error = T().updErrBroke, false;
        if (got == 0) break;
        sink(buf.data(), got);
        done += got;
        if (progress) progress(done, total);
    }
    return true;
}

std::optional<std::string> readAll(std::string const& feedOrFile, std::string& error) {
    std::string out;
    if (isWeb(feedOrFile)) {
        if (!httpGet(feedOrFile, [&](char const* p, size_t n) { out.append(p, n); }, {}, error)) return std::nullopt;
        return out;
    }
    std::ifstream in(fs::path(wide(feedOrFile)), std::ios::binary);
    if (!in) return error = tr(T().updErrRead, feedOrFile), std::nullopt;
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

struct Ver {
    std::vector<long long>   core;
    std::vector<std::string> pre;
};
Ver parse(std::string v) {
    if (!v.empty() && (v[0] == 'v' || v[0] == 'V')) v.erase(0, 1);
    if (auto plus = v.find('+'); plus != std::string::npos) v.resize(plus);
    Ver         r;
    std::string core = v, pre;
    if (auto dash = v.find('-'); dash != std::string::npos) core = v.substr(0, dash), pre = v.substr(dash + 1);
    std::stringstream cs(core);
    for (std::string part; std::getline(cs, part, '.');) r.core.push_back(std::atoll(part.c_str()));
    while (r.core.size() < 3) r.core.push_back(0);
    std::stringstream ps(pre);
    for (std::string part; std::getline(ps, part, '.');) r.pre.push_back(part);
    return r;
}
bool numeric(std::string const& s) { return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); }); }

} // namespace

char const* currentVersion() { return TESSERA_STUDIO_VERSION; }
std::string defaultFeed() { return "https://api.github.com/repos/AFAlimru/Tessera-Studio/releases"; }

int compareVersions(std::string const& a, std::string const& b) {
    Ver const x = parse(a), y = parse(b);
    for (size_t i = 0; i < std::max(x.core.size(), y.core.size()); ++i) {
        long long const p = i < x.core.size() ? x.core[i] : 0, q = i < y.core.size() ? y.core[i] : 0;
        if (p != q) return p < q ? -1 : 1;
    }
    if (x.pre.empty() != y.pre.empty()) return x.pre.empty() ? 1 : -1; // a release is above its prereleases
    for (size_t i = 0; i < std::min(x.pre.size(), y.pre.size()); ++i) {
        std::string const &p = x.pre[i], &q = y.pre[i];
        if (p == q) continue;
        bool const np = numeric(p), nq = numeric(q);
        if (np && nq) return std::atoll(p.c_str()) < std::atoll(q.c_str()) ? -1 : 1;
        if (np != nq) return np ? -1 : 1;
        return p < q ? -1 : 1;
    }
    if (x.pre.size() != y.pre.size()) return x.pre.size() < y.pre.size() ? -1 : 1;
    return 0;
}

std::optional<std::vector<Release>> fetchReleases(std::string const& feed, std::string& error) {
    auto text = readAll(feed, error);
    if (!text) return std::nullopt;
    auto const j = nlohmann::json::parse(*text, nullptr, false);
    if (!j.is_array()) return error = T().updErrAnswer, std::nullopt;
    std::vector<Release> out;
    for (auto const& r : j) {
        if (!r.is_object() || valueOr(r, "draft", false)) continue;
        Release rel;
        rel.tag        = valueOr(r, "tag_name", std::string{});
        rel.version    = rel.tag.starts_with('v') ? rel.tag.substr(1) : rel.tag;
        rel.name       = valueOr(r, "name", rel.tag);
        rel.notes      = valueOr(r, "body", std::string{}); // null when it has no notes
        rel.page       = valueOr(r, "html_url", std::string{});
        rel.prerelease = valueOr(r, "prerelease", false);
        if (r.contains("assets") && r["assets"].is_array())
            for (auto const& a : r["assets"])
                if (valueOr(a, "name", std::string{}).ends_with("-win-x64.zip")) rel.asset = valueOr(a, "browser_download_url", std::string{});
        if (!rel.tag.empty() && !rel.asset.empty()) out.push_back(std::move(rel));
    }
    std::sort(out.begin(), out.end(), [](Release const& a, Release const& b) { return compareVersions(a.version, b.version) > 0; });
    return out;
}

std::optional<Release> newestAbove(std::vector<Release> const& all, bool prereleases, std::string const& skip) {
    for (auto const& r : all) {
        if (r.prerelease && !prereleases) continue;
        if (compareVersions(r.version, currentVersion()) <= 0) return std::nullopt; // sorted: nothing newer below
        if (r.tag == skip) continue;
        return r;
    }
    return std::nullopt;
}

bool install(Release const& r, std::function<void(uint64_t, uint64_t)> const& progress, std::string& error) {
    std::error_code ec;
    fs::path const  dir = fs::temp_directory_path(ec) / "TesseraStudioUpdate";
    fs::create_directories(dir, ec);
    fs::path const zip = dir / "update.zip";
    if (isWeb(r.asset)) {
        std::ofstream out(zip, std::ios::binary | std::ios::trunc);
        if (!out) return error = T().updErrWrite, false;
        if (!httpGet(r.asset, [&](char const* p, size_t n) { out.write(p, std::streamsize(n)); }, progress, error)) return false;
    } else {
        fs::copy_file(fs::path(wide(r.asset)), zip, fs::copy_options::overwrite_existing, ec);
        if (ec) return error = tr(T().updErrRead, r.asset), false;
        if (progress) progress(1, 1);
    }
    java::ZipAssets z(zip, "");
    if (!z.ok()) return error = T().updErrZip, false;
    std::optional<std::string> exe;
    std::vector<std::pair<std::string, std::string>> docs; // name, bytes
    for (auto const& name : z.list("")) {
        std::string n = name;
        std::replace(n.begin(), n.end(), '\\', '/');
        if (n.ends_with("/TesseraStudio.exe") || n == "TesseraStudio.exe") exe = z.read(name);
        else if (auto d = n.find("/docs/"); d != std::string::npos && n.ends_with(".md"))
            if (auto b = z.read(name)) docs.emplace_back(n.substr(d + 6), std::move(*b));
    }
    if (!exe || exe->size() < 1024) return error = T().updErrNoExe, false;
    { // the same program again would only restart forever
        std::ifstream in(exePath(), std::ios::binary);
        std::string   mine((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (mine == *exe) return error = T().updErrSame, false;
    }
    fs::path const self = exePath(), fresh = fs::path(self).concat(L".new"),
                   aside = self.parent_path() / std::format(L"TesseraStudio.old-{}.exe", GetTickCount64());
    {
        std::ofstream out(fresh, std::ios::binary | std::ios::trunc);
        out.write(exe->data(), std::streamsize(exe->size()));
        if (!out) return error = T().updErrPermission, false;
    }
    if (!MoveFileExW(self.c_str(), aside.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DWORD const moveError = GetLastError();
        fs::remove(fresh, ec);
        return error = tr(T().updErrAside, moveError), false;
    }
    if (!MoveFileExW(fresh.c_str(), self.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DWORD const moveError = GetLastError();
        MoveFileExW(aside.c_str(), self.c_str(), MOVEFILE_REPLACE_EXISTING); // put it back
        return error = tr(T().updErrPlace, moveError), false;
    }
    fs::path const docDir = self.parent_path() / "docs";
    if (!docs.empty() && fs::exists(docDir, ec))
        for (auto const& [name, bytes] : docs) {
            std::ofstream out(docDir / fs::path(wide(name)), std::ios::binary | std::ios::trunc);
            out.write(bytes.data(), std::streamsize(bytes.size()));
        }
    fs::remove(zip, ec);
    return true;
}

bool restart() {
    fs::path const      self = exePath();
    std::wstring        cmd  = GetCommandLineW();
    STARTUPINFOW        si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(self.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

void cleanupOld() {
    std::error_code ec;
    fs::path const  dir = exePath().parent_path();
    for (auto const& e : fs::directory_iterator(dir, ec)) {
        std::wstring const n = e.path().filename().wstring();
        if (n.starts_with(L"TesseraStudio.old-") && n.ends_with(L".exe")) fs::remove(e.path(), ec); // a running one stays (locked)
    }
}

} // namespace tessera::studio::update
