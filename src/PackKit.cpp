#include "PackKit.h"

#include "BedrockVanilla.h"

#include <Windows.h>
#include <zlib.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <format>
#include <fstream>
#include <mutex>
#include <random>
#include <sstream>
#include <tuple>

namespace tessera::studio {

std::string u8(fs::path const& p) {
    auto const s = p.generic_u8string();
    return std::string(s.begin(), s.end());
}
fs::path pathOf(std::string const& s) { return fs::path(std::u8string(s.begin(), s.end())); }

std::optional<std::string> readFile(fs::path const& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return std::nullopt;
    std::ostringstream s;
    s << in.rdbuf();
    return s.str();
}

namespace {

constexpr wchar_t const* kTempEnd = L".tessera-tmp";
std::string              gWriteError;

// `code`: what the system said, asked for before anything else could change it.
bool writeFailed(DWORD code) {
    gWriteError.clear();
    wchar_t* text = nullptr;
    if (code && FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, code, 0,
                               reinterpret_cast<wchar_t*>(&text), 0, nullptr)) {
        std::wstring w = text;
        while (!w.empty() && (w.back() == L'\r' || w.back() == L'\n' || w.back() == L' ')) w.pop_back();
        gWriteError = u8(fs::path(w));
    }
    if (text) LocalFree(text);
    return false;
}

fs::path tempBeside(fs::path const& p) {
    static std::atomic<unsigned> count{0};
    return p.parent_path() / (p.filename().native() + L"." + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(++count) + kTempEnd);
}

// The finished file takes the other's place. A program that holds the old one open without letting it be replaced
// (some picture editors) gets it written into instead, as before.
bool takePlace(fs::path const& temp, fs::path const& p) {
    DWORD error = 0;
    for (int i = 0; i < 4; ++i) {
        if (MoveFileExW(temp.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
        error = GetLastError();
        if (error != ERROR_SHARING_VIOLATION && error != ERROR_ACCESS_DENIED) break;
        if (DWORD const a = GetFileAttributesW(p.c_str()); a != INVALID_FILE_ATTRIBUTES && (a & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_DIRECTORY))) break;
        Sleep(15); // (virus scanners look at new files for a moment)
    }
    bool const done = error == ERROR_SHARING_VIOLATION && CopyFileW(temp.c_str(), p.c_str(), FALSE);
    DeleteFileW(temp.c_str());
    return done || writeFailed(error);
}

} // namespace

std::string writeError() { return gWriteError; }

bool isTempFile(fs::path const& p) { return p.native().ends_with(kTempEnd); }

bool writeFile(fs::path const& file, std::string const& data) {
    std::error_code ec;
    fs::path const  p = fs::is_symlink(file, ec) ? fs::weakly_canonical(file, ec) : file; // (a link stays one)
    if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);
    fs::path const temp = tempBeside(p);
    HANDLE const   h    = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return writeFailed(GetLastError());
    DWORD error = 0;
    for (size_t at = 0; at < data.size() && !error;) {
        DWORD const want = DWORD(std::min<size_t>(data.size() - at, 1u << 26));
        DWORD       put  = 0;
        if (!WriteFile(h, data.data() + at, want, &put, nullptr)) error = GetLastError();
        else if (put != want) error = ERROR_DISK_FULL;
        at += put;
    }
    if (!error && !FlushFileBuffers(h)) error = GetLastError();
    CloseHandle(h);
    if (error) {
        DeleteFileW(temp.c_str());
        return writeFailed(error);
    }
    return takePlace(temp, p);
}

namespace {

class DirAssets : public java::Assets {
public:
    explicit DirAssets(fs::path root) : mRoot(std::move(root)) {
        std::error_code ec;
        // Names cut from the paths themselves: fs::relative asks the disk about every folder on the way, for every file.
        for (auto it = fs::recursive_directory_iterator(mRoot, ec); it != fs::recursive_directory_iterator(); it.increment(ec))
            if (!ec && it->is_regular_file() && !isTempFile(it->path())) mFiles.push_back(u8(it->path().lexically_relative(mRoot)));
        std::sort(mFiles.begin(), mFiles.end());
    }
    std::optional<std::string> read(std::string const& path) const override {
        if (path.find("..") != std::string::npos) return std::nullopt;
        return readFile(mRoot / pathOf(path));
    }
    std::vector<std::string> list(std::string const& prefix) const override {
        std::vector<std::string> out;
        for (auto it = std::lower_bound(mFiles.begin(), mFiles.end(), prefix); it != mFiles.end() && it->starts_with(prefix); ++it)
            out.push_back(*it);
        return out;
    }

private:
    fs::path                 mRoot;
    std::vector<std::string> mFiles;
};

class RootedAssets : public java::Assets {
public:
    RootedAssets(std::unique_ptr<java::Assets> inner, std::string root) : mInner(std::move(inner)), mRoot(std::move(root)) {}
    std::optional<std::string> read(std::string const& path) const override { return mInner->read(mRoot + path); }
    std::vector<std::string>   list(std::string const& prefix) const override {
        auto out = mInner->list(mRoot + prefix);
        for (auto& p : out) p = p.substr(mRoot.size());
        return out;
    }

private:
    std::unique_ptr<java::Assets> mInner;
    std::string                   mRoot;
};

// Remembers textures asked for and not found.
class Recorder : public java::Assets {
public:
    explicit Recorder(java::Assets const& inner) : mInner(inner) {}
    std::optional<std::string> read(std::string const& path) const override {
        auto r = mInner.read(path);
        if (!r && path.starts_with("assets/minecraft/textures/") && path.ends_with(".png")) {
            std::lock_guard lock(mMutex);
            mMissed.insert(path);
        }
        return r;
    }
    std::vector<std::string> readAll(std::string const& path) const override { return mInner.readAll(path); }
    std::vector<std::string> list(std::string const& prefix) const override { return mInner.list(prefix); }
    std::set<std::string>    missed() const {
        std::lock_guard lock(mMutex);
        return mMissed;
    }

private:
    java::Assets const&           mInner;
    mutable std::mutex            mMutex;
    mutable std::set<std::string> mMissed;
};

bool isPackRoot(fs::path const& d) {
    std::error_code ec;
    return fs::exists(d / "assets", ec) || fs::exists(d / "manifest.json", ec);
}

std::string packTitle(java::Assets const& pack, std::string const& fallback) {
    if (auto m = pack.read("manifest.json"))
        if (auto j = Json::parse(*m, nullptr, false, true); j.is_object() && j.contains("header") && j["header"].is_object()) {
            std::string const n = valueOr(j["header"], "name", std::string{});
            if (!n.empty() && !n.starts_with("pack.")) return n;
        }
    return fallback;
}

} // namespace

std::optional<java::Image> packBedrockTexture(java::Assets const& pack, std::string const& javaName) {
    std::string const dir = javaName.starts_with("item/") ? "textures/items/" : "textures/blocks/";
    return java::bedrockAsJava(javaName, [&](std::string const& name) -> std::optional<java::Image> {
        auto bytes = pack.read(dir + name + ".png");
        return bytes ? java::decodePng(*bytes) : std::nullopt;
    });
}

namespace {

constexpr int  kDir[6][3]   = {{0, -1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}, {-1, 0, 0}, {1, 0, 0}};
char const*    kFaceName[6] = {"down", "up", "north", "south", "west", "east"};

Quad cubeFace(int dir, java::Image const* tex) {
    Quad q;
    q.tex = tex;
    q.dir = dir;
    std::array<std::array<float, 3>, 4> c;
    switch (dir) {
    case 1: c = {{{0, 1, 0}, {1, 1, 0}, {1, 1, 1}, {0, 1, 1}}}; break;
    case 0: c = {{{0, 0, 1}, {1, 0, 1}, {1, 0, 0}, {0, 0, 0}}}; break;
    case 2: c = {{{1, 1, 0}, {0, 1, 0}, {0, 0, 0}, {1, 0, 0}}}; break;
    case 3: c = {{{0, 1, 1}, {1, 1, 1}, {1, 0, 1}, {0, 0, 1}}}; break;
    case 4: c = {{{0, 1, 0}, {0, 1, 1}, {0, 0, 1}, {0, 0, 0}}}; break;
    default: c = {{{1, 1, 1}, {1, 1, 0}, {1, 0, 0}, {1, 0, 1}}}; break;
    }
    static constexpr float uv[8] = {0, 0, 1, 0, 1, 1, 0, 1};
    for (size_t k = 0; k < 4; ++k) {
        for (size_t a = 0; a < 3; ++a) q.p[k * 3 + a] = c[k][a];
        q.uv[k * 2]     = uv[k * 2];
        q.uv[k * 2 + 1] = uv[k * 2 + 1];
    }
    return q;
}

int unrotate(int dir, int rx, int ry) {
    int v[3] = {kDir[dir][0], kDir[dir][1], kDir[dir][2]};
    for (int i = 0; i < ry; ++i) {
        int const x = v[0];
        v[0] = v[2], v[2] = -x;
    }
    for (int i = 0; i < rx; ++i) {
        int const y = v[1];
        v[1] = -v[2], v[2] = y;
    }
    for (int d = 0; d < 6; ++d)
        if (kDir[d][0] == v[0] && kDir[d][1] == v[1] && kDir[d][2] == v[2]) return d;
    return dir;
}

std::string baseName(std::string s) {
    if (auto h = s.find('#'); h != std::string::npos) s.resize(h);
    return s;
}

class ZipWriter {
public:
    explicit ZipWriter(fs::path const& path) : mOut(path, std::ios::binary) {}
    bool ok() const { return bool(mOut); }
    void add(std::string const& name, std::string const& data) {
        uLong const crc = crc32(0L, reinterpret_cast<Bytef const*>(data.data()), uInt(data.size()));
        std::string packed;
        uint16_t    method = 0;
        if (data.size() > 64) {
            z_stream z{};
            deflateInit2(&z, 9, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY);
            packed.resize(deflateBound(&z, uLong(data.size())));
            z.next_in   = reinterpret_cast<Bytef*>(const_cast<char*>(data.data()));
            z.avail_in  = uInt(data.size());
            z.next_out  = reinterpret_cast<Bytef*>(packed.data());
            z.avail_out = uInt(packed.size());
            deflate(&z, Z_FINISH);
            packed.resize(z.total_out);
            deflateEnd(&z);
            if (packed.size() < data.size()) method = 8;
        }
        std::string const& body   = method ? packed : data;
        uint32_t const     offset = uint32_t(mOut.tellp());
        put32(0x04034b50), put16(20), put16(0x0800), put16(method), put16(0), put16(kDate);
        put32(uint32_t(crc)), put32(uint32_t(body.size())), put32(uint32_t(data.size())), put16(uint16_t(name.size())), put16(0);
        mOut.write(name.data(), std::streamsize(name.size()));
        mOut.write(body.data(), std::streamsize(body.size()));
        mCentral.push_back({name, uint32_t(crc), uint32_t(body.size()), uint32_t(data.size()), method, offset});
    }
    // Whether all of it reached the disk.
    bool finish() {
        uint32_t const start = uint32_t(mOut.tellp());
        for (auto const& e : mCentral) {
            put32(0x02014b50), put16(20), put16(20), put16(0x0800), put16(e.method), put16(0), put16(kDate);
            put32(e.crc), put32(e.csize), put32(e.size), put16(uint16_t(e.name.size())), put16(0), put16(0), put16(0), put16(0), put32(0);
            put32(e.offset);
            mOut.write(e.name.data(), std::streamsize(e.name.size()));
        }
        uint32_t const size = uint32_t(mOut.tellp()) - start;
        put32(0x06054b50), put16(0), put16(0), put16(uint16_t(mCentral.size())), put16(uint16_t(mCentral.size())), put32(size), put32(start), put16(0);
        mOut.close();
        return !mOut.fail();
    }

private:
    static constexpr uint16_t kDate = (46 << 9) | (11 << 5) | 29;
    struct Entry {
        std::string name;
        uint32_t    crc, csize, size;
        uint16_t    method;
        uint32_t    offset;
    };
    void put16(uint16_t v) {
        char b[2] = {char(v & 0xFF), char(v >> 8)};
        mOut.write(b, 2);
    }
    void put32(uint32_t v) {
        char b[4] = {char(v & 0xFF), char((v >> 8) & 0xFF), char((v >> 16) & 0xFF), char(v >> 24)};
        mOut.write(b, 4);
    }
    std::ofstream      mOut;
    std::vector<Entry> mCentral;
};

Json manifest(std::string const& name, std::string const& description) {
    return {{"format_version", 2},
            {"header",
             {{"name", name},
              {"description", description},
              {"uuid", newUuid()},
              {"version", {1, 0, 0}},
              {"min_engine_version", {1, 21, 0}}}},
            {"modules", Json::array({{{"type", "resources"}, {"uuid", newUuid()}, {"version", {1, 0, 0}}}})}};
}

} // namespace

std::optional<OpenedPack> openPack(fs::path const& path, OpenError& error) {
    OpenedPack pack;
    pack.path  = path;
    pack.label = u8(path.filename());
    std::error_code ec;
    if (fs::is_directory(path, ec)) {
        fs::path root = path;
        if (!isPackRoot(root))
            for (auto const& e : fs::directory_iterator(path, ec))
                if (e.is_directory() && isPackRoot(e.path())) {
                    root = e.path();
                    break;
                }
        if (!isPackRoot(root)) {
            error = OpenError::NoPackRoot;
            return std::nullopt;
        }
        pack.folder = root;
        pack.assets = std::make_unique<DirAssets>(root);
    } else {
        if (!fs::is_regular_file(path, ec)) {
            error = OpenError::NotFound;
            return std::nullopt;
        }
        auto zip = std::make_unique<java::ZipAssets>(path, "");
        if (!zip->ok()) {
            error = OpenError::NotZip;
            return std::nullopt;
        }
        std::string root;
        bool        found = false;
        for (auto const& name : zip->list("")) {
            size_t at = name.find("assets/minecraft/");
            if (at == std::string::npos && name.ends_with("manifest.json")) at = name.size() - 13;
            if (at != std::string::npos && (at == 0 || name[at - 1] == '/') && (!found || at < root.size())) {
                root  = name.substr(0, at);
                found = true;
            }
        }
        if (!found) {
            error = OpenError::NoPackRoot;
            return std::nullopt;
        }
        pack.assets = root.empty() ? std::unique_ptr<java::Assets>(std::move(zip)) : std::make_unique<RootedAssets>(std::move(zip), root);
    }
    pack.title = packTitle(*pack.assets, pack.label);
    error      = OpenError::None;
    return pack;
}

std::unique_ptr<java::ZipAssets> openVanilla(fs::path& jar) {
    fs::path appData;
    if (char const* a = std::getenv("APPDATA")) appData = fs::path(a);
    jar = java::findJavaClientJar(appData / ".minecraft");
    if (jar.empty()) return nullptr;
    auto z = std::make_unique<java::ZipAssets>(jar);
    if (!z->ok()) return nullptr;
    return z;
}

Baked bakePack(java::Assets const& pack, java::Assets const* vanilla, BedrockVanilla const* game, std::atomic<bool> const* stop) {
    Recorder                packRec(pack);
    std::optional<Recorder> vanillaRec;
    if (vanilla) vanillaRec.emplace(*vanilla);
    Baked             b;
    std::mutex        m;
    java::BakeOptions options;
    options.pack               = &packRec;
    options.vanilla            = vanillaRec ? &*vanillaRec : nullptr;
    options.packBedrockTexture = [&](std::string const& name) {
        auto img = packBedrockTexture(pack, name);
        if (img) {
            std::lock_guard lock(m);
            b.fromBedrock.insert(name);
        }
        return img;
    };
    std::set<std::string> gameMissed;
    if (game)
        options.fallbackTexture = [&](std::string const& name) {
            auto img = game->texture(name);
            std::lock_guard lock(m);
            (img ? b.fromGame : gameMissed).insert(name);
            return img;
        };
    if (stop) options.progress = [stop](size_t, size_t) {
        if (*stop) throw BakeStopped{};
    };
    auto const start = std::chrono::steady_clock::now();
    b.result         = java::bake(options);
    b.ms             = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    for (auto const& p : (vanillaRec ? vanillaRec->missed() : packRec.missed())) {
        std::string name = p.substr(std::string("assets/minecraft/textures/").size());
        name.resize(name.size() - 4);
        if (!b.fromBedrock.contains(name) && (!game || gameMissed.contains(name))) b.missingTextures.insert(name);
    }
    for (auto const& name : gameMissed)
        if (!b.fromBedrock.contains(name)) b.missingTextures.insert(name);
    if (!b.result.rulesJson.empty())
        if (auto doc = Json::parse(b.result.rulesJson, nullptr, false); doc.is_object() && doc.contains("rules") && doc["rules"].is_array())
            b.rules = std::move(doc["rules"]);
    return b;
}

std::vector<Quad> ruleQuads(Json const& rule, std::map<std::string, java::Image> const& textures, uint32_t blockTint) {
    auto texOf = [&](std::string const& name) -> java::Image const* {
        auto it = textures.find(baseName(name));
        return it == textures.end() ? nullptr : &it->second;
    };
    std::vector<Quad> quads;
    if (auto g = rule.find("geometry"); g != rule.end() && g->is_array()) {
        for (auto const& jq : *g) {
            Quad q;
            q.tex = texOf(jq.value("t", std::string{}));
            if (!jq.contains("p") || !jq.contains("uv")) continue;
            auto const& p = jq["p"];
            auto const& u = jq["uv"];
            if (!p.is_array() || p.size() != 12 || !u.is_array() || u.size() != 8) continue;
            for (size_t i = 0; i < 12; ++i) q.p[i] = p[i].get<float>();
            for (size_t i = 0; i < 8; ++i) q.uv[i] = u[i].get<float>();
            q.dir = jq.value("d", -1);
            if (int const tc = jq.value("tc", -1); tc >= 0) q.tint = uint32_t(tc);
            else if (jq.value("ti", -1) >= 0) q.tint = blockTint;
            quads.push_back(q);
        }
        return quads;
    }
    auto rep = rule.find("replace");
    if (rep == rule.end() || !rep->is_object() || rep->empty()) return quads;
    int rx = 0, ry = 0;
    if (auto r = rule.find("rotation"); r != rule.end() && r->is_object()) {
        rx = ((r->value("x", 0) / 90) % 4 + 4) % 4;
        ry = ((r->value("y", 0) / 90) % 4 + 4) % 4;
    }
    for (int d = 0; d < 6; ++d) {
        int const          own  = unrotate(d, rx, ry); // the model's face that looks this way once turned
        std::string const  want = std::string("*:") + kFaceName[own];
        java::Image const* tex  = nullptr;
        if (auto it = rep->find(want); it != rep->end() && it->is_string()) tex = texOf(it->get<std::string>());
        else
            for (auto const& [k, v] : rep->items())
                if (k.starts_with(want + "@") && v.is_string()) tex = texOf(v.get<std::string>());
        if (!tex) continue;
        Quad q = cubeFace(own, tex); // its picture turns with it
        for (size_t v = 0; v < 4; ++v) {
            float *x = &q.p[v * 3], *y = x + 1, *z = x + 2;
            for (int i = 0; i < rx; ++i) std::tie(*y, *z) = std::pair{*z, 1 - *y};
            for (int i = 0; i < ry; ++i) std::tie(*x, *z) = std::pair{1 - *z, *x};
        }
        q.dir = d;
        quads.push_back(q);
    }
    return quads;
}

std::string whenText(Json const& rule) {
    std::string s;
    if (auto w = rule.find("when"); w != rule.end() && w->is_object())
        for (auto const& [k, v] : w->items()) {
            if (!s.empty()) s += ", ";
            std::string key = k;
            if (key.starts_with("minecraft:")) key = key.substr(10);
            s += key + "=" + (v.is_string() ? v.get<std::string>() : v.dump());
        }
    return s;
}

std::string newUuid() {
    std::random_device      rd;
    std::mt19937_64         g((uint64_t(rd()) << 32) ^ rd());
    std::array<uint8_t, 16> b{};
    for (auto& x : b) x = uint8_t(g());
    b[6] = uint8_t((b[6] & 0x0F) | 0x40);
    b[8] = uint8_t((b[8] & 0x3F) | 0x80);
    std::string s;
    for (size_t i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) s += '-';
        s += std::format("{:02x}", b[i]);
    }
    return s;
}

bool createPack(fs::path const& dir, std::string const& name, std::string const& description) {
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (!fs::exists(dir / "manifest.json", ec) && !writeFile(dir / "manifest.json", manifest(name, description).dump(2))) return false;
    for (char const* f : {"assets/minecraft/blockstates", "assets/minecraft/models/block", "assets/minecraft/models/item",
                          "assets/minecraft/items", "assets/minecraft/textures/block", "assets/minecraft/textures/item",
                          "assets/minecraft/optifine/ctm", "assets/minecraft/optifine/cit"})
        fs::create_directories(dir / f, ec);
    return fs::is_directory(dir / "assets" / "minecraft", ec);
}

bool exportMcpack(fs::path const& folder, fs::path const& out, std::string const& name, size_t& files, std::vector<std::string>& unreadable) {
    std::error_code                                ec;
    fs::path const                                 own = out.lexically_normal();
    std::vector<std::pair<std::string, fs::path>> list;
    for (auto it = fs::recursive_directory_iterator(folder, ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec || !it->is_regular_file()) continue;
        if (isTempFile(it->path()) || it->path().lexically_normal() == own) continue; // (an earlier export inside the pack's folder)
        std::string const rel = u8(it->path().lexically_relative(folder));
        std::string       fn  = u8(it->path().filename());
        std::transform(fn.begin(), fn.end(), fn.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        if (fn == "desktop.ini" || fn == "thumbs.db" || fn == ".ds_store" || rel.starts_with(".git/")) continue;
        list.emplace_back(rel, it->path());
    }
    std::sort(list.begin(), list.end());
    fs::path const temp = tempBeside(out); // (an earlier export stays whole until this one is)
    ZipWriter      zip(temp);
    if (!zip.ok()) return writeFailed(GetLastError());
    bool hasManifest = false;
    for (auto const& [rel, p] : list) hasManifest |= rel == "manifest.json";
    if (!hasManifest) zip.add("manifest.json", manifest(name, "Tessera").dump(2));
    files = 0;
    for (auto const& [rel, p] : list)
        if (auto data = readFile(p); data && data->size() == fs::file_size(p, ec) && !ec) zip.add(rel, *data), ++files;
        else unreadable.push_back(rel);
    bool const written = zip.finish();
    if (written && unreadable.empty()) return takePlace(temp, out);
    DWORD const error = GetLastError();
    fs::remove(temp, ec);
    return writeFailed(unreadable.empty() ? (error ? error : ERROR_DISK_FULL) : 0);
}

} // namespace tessera::studio
