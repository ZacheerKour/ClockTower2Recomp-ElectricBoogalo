// disc_scan.cpp -- see disc_scan.h. Our own code, MIT licensed.
#include "disc_scan.h"
#include "sha256.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>
#include <memory>
#include <sstream>

extern "C" {
#include <libchdr/chd.h>
}
#include "miniz.h"

namespace ct2 {
namespace {

constexpr std::uint64_t kMinBytes = 1u << 20;          // smaller is not a PS1 disc
constexpr std::size_t kZipPrefixLimit = 16u << 20;     // read at most this much of a zipped image

std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string upper(std::string s) {
    for (char& c : s) c = char(std::toupper(static_cast<unsigned char>(c)));
    return s;
}
// libc++'s path::string() throws for characters outside the current locale on
// Windows. Keep all path <-> display/CLI conversions in UTF-8 instead.
std::string path_u8(const fs::path& p) { return p.u8string(); }
std::string ext_of(const fs::path& p) { return lower(path_u8(p.extension())); }
std::string trim(const std::string& s) {
    std::size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}
std::uint32_t le32(const std::uint8_t* p) {
    return std::uint32_t(p[0]) | (std::uint32_t(p[1]) << 8) | (std::uint32_t(p[2]) << 16) |
           (std::uint32_t(p[3]) << 24);
}
bool mentions_clock(const std::string& s) {
    const std::string u = upper(s);
    return u.find("CLOCK") != std::string::npos || u.find("CT2") != std::string::npos;
}

// ---- sectors --------------------------------------------------------------------

// Where the 2048 user bytes sit in a stored sector, from its own header.
int user_offset(const std::uint8_t* sec, int sector_size) {
    if (sector_size == 2048) return 0;
    if (sector_size == 2336) return 8;                 // Mode 2 without sync/header
    static const std::uint8_t sync[12] = {0, 0xff, 0xff, 0xff, 0xff, 0xff,
                                          0xff, 0xff, 0xff, 0xff, 0xff, 0};
    if (std::memcmp(sec, sync, 12) != 0) return -1;
    return sec[15] == 1 ? 16 : 24;                     // Mode 1 : Mode 2 Form 1
}

class Sectors {
public:
    virtual ~Sectors() = default;
    virtual bool raw(std::uint32_t lba, std::uint8_t* out) = 0;   // sector_size() bytes
    virtual int sector_size() const = 0;
    bool user(std::uint32_t lba, std::uint8_t out[2048]) {
        std::uint8_t buf[2352];
        if (!raw(lba, buf)) return false;
        const int off = user_offset(buf, sector_size());
        if (off < 0) return false;
        std::memcpy(out, buf + off, 2048);
        return true;
    }
};

class FileSectors : public Sectors {
public:
    FileSectors(const fs::path& p, int size, std::uint64_t base = 0) : size_(size), base_(base) {
        f_.open(p, std::ios::binary);
    }
    bool ok() const { return f_.is_open(); }
    int sector_size() const override { return size_; }
    bool raw(std::uint32_t lba, std::uint8_t* out) override {
        f_.clear();
        f_.seekg(std::streamoff(base_ + std::uint64_t(lba) * size_));
        f_.read(reinterpret_cast<char*>(out), size_);
        return f_.gcount() == size_;
    }
private:
    std::ifstream f_;
    int size_;
    std::uint64_t base_;
};

// A zipped image read from its start: decompression only goes forward, so the
// first part is kept (the volume descriptor and SYSTEM.CNF are near the start).
class ZipSectors : public Sectors {
public:
    ZipSectors(mz_zip_archive* zip, mz_uint index, int size) : size_(size) {
        it_ = mz_zip_reader_extract_iter_new(zip, index, 0);
    }
    ~ZipSectors() override { if (it_) mz_zip_reader_extract_iter_free(it_); }
    bool ok() const { return it_ != nullptr; }
    int sector_size() const override { return size_; }
    bool raw(std::uint32_t lba, std::uint8_t* out) override {
        const std::size_t need = (std::size_t(lba) + 1) * size_;   // lba comes from the image and may be the last one
        if (need > kZipPrefixLimit) return false;
        while (buf_.size() < need && it_) {
            const std::size_t old = buf_.size();
            buf_.resize(old + 256 * 1024);
            const std::size_t got = mz_zip_reader_extract_iter_read(it_, buf_.data() + old, 256 * 1024);
            buf_.resize(old + got);
            if (got == 0) break;
        }
        if (buf_.size() < need) return false;
        std::memcpy(out, buf_.data() + need - size_, size_);
        return true;
    }
private:
    mz_zip_reader_extract_iter_state* it_ = nullptr;
    std::vector<std::uint8_t> buf_;
    int size_;
};

class ChdSectors : public Sectors {
public:
    explicit ChdSectors(const fs::path& p) {
        // Opened here, not by name in libchdr, so Windows paths outside the ANSI code page work.
#ifdef _WIN32
        file_ = _wfopen(p.c_str(), L"rb");
#else
        file_ = std::fopen(p.c_str(), "rb");
#endif
        if (!file_) return;
        if (chd_open_file(file_, CHD_OPEN_READ, nullptr, &chd_) != CHDERR_NONE) chd_ = nullptr;
        if (!chd_) return;
        const chd_header* h = chd_get_header(chd_);
        if (!h) return;
        unit_ = h->unitbytes ? h->unitbytes : 2448;
        hunk_bytes_ = h->hunkbytes;
        // Reject malformed headers instead of trusting them for allocation and copies.
        if (unit_ < 2352 || hunk_bytes_ < unit_ || hunk_bytes_ > (64u << 20)) return;
        per_hunk_ = hunk_bytes_ / unit_;
        if (per_hunk_ == 0) return;
        try {
            hunk_.resize(hunk_bytes_);
        } catch (const std::exception&) {
            per_hunk_ = 0;
            return;
        }
        valid_ = true;
    }
    ~ChdSectors() override {
        if (chd_) chd_close(chd_);
        if (file_) std::fclose(file_);            // chd_open_file does not take ownership
    }
    ChdSectors(const ChdSectors&) = delete;
    ChdSectors& operator=(const ChdSectors&) = delete;
    bool ok() const { return chd_ && valid_ && per_hunk_ > 0; }
    int sector_size() const override { return 2352; }
    bool raw(std::uint32_t lba, std::uint8_t* out) override {
        const std::uint32_t hunk = lba / per_hunk_;
        if (hunk != cached_) {
            if (chd_read(chd_, hunk, hunk_.data()) != CHDERR_NONE) return false;
            cached_ = hunk;
        }
        const std::size_t offset = std::size_t(lba % per_hunk_) * unit_;
        if (offset + 2352 > hunk_.size()) return false;
        std::memcpy(out, hunk_.data() + offset, 2352);
        return true;
    }
    // Tracks from the CD metadata: frames and pregap of each.
    bool tracks(std::vector<std::pair<std::uint32_t, std::uint32_t>>& out, bool& audio_any) {
        char meta[256];
        audio_any = false;
        static const char kTrackFormat[] =
            "TRACK:%d TYPE:%31s SUBTYPE:%31s FRAMES:%d PREGAP:%d PGTYPE:%31s PGSUB:%31s POSTGAP:%d";
        for (std::uint32_t i = 0;; ++i) {
            std::uint32_t len = 0, tag = 0;
            std::uint8_t flags = 0;
            if (chd_get_metadata(chd_, CDROM_TRACK_METADATA2_TAG, i, meta, sizeof meta - 1, &len, &tag, &flags) != CHDERR_NONE)
                break;
            meta[std::min<std::uint32_t>(len, sizeof meta - 1)] = 0;
            int track = 0, frames = 0, pregap = 0, postgap = 0;
            char type[32] = {}, sub[32] = {}, pgtype[32] = {}, pgsub[32] = {};
            if (std::sscanf(meta, kTrackFormat, &track, type, sub, &frames, &pregap,
                            pgtype, pgsub, &postgap) < 4)
                return false;
            if (frames < 0 || pregap < 0 || postgap < 0) return false;
            if (std::strcmp(type, "AUDIO") == 0) audio_any = true;
            out.emplace_back(std::uint32_t(frames), std::uint32_t(pregap));
        }
        return !out.empty();
    }
private:
    std::FILE* file_ = nullptr;
    chd_file* chd_ = nullptr;
    bool valid_ = false;
    std::uint32_t unit_ = 2448, hunk_bytes_ = 0, per_hunk_ = 0, cached_ = 0xffffffffu;
    std::vector<std::uint8_t> hunk_;
};

// ---- ISO 9660 ---------------------------------------------------------------------

// Where a file of the disc's first folder begins, and its size.
bool find_file(Sectors& s, const std::uint8_t pvd[2048], const std::string& wanted, std::uint32_t& lba, std::uint32_t& bytes) {
    const std::uint8_t* root = pvd + 156;
    const std::uint32_t extent = le32(root + 2), size = le32(root + 10);
    const std::uint32_t sectors = std::min<std::uint32_t>((size + 2047) / 2048, 16);
    for (std::uint32_t i = 0; i < sectors; ++i) {
        std::uint8_t dir[2048];
        if (!s.user(extent + i, dir)) return false;
        for (std::size_t off = 0; off + 34 <= 2048;) {
            const std::uint8_t len = dir[off];
            if (len < 34 || off + len > 2048) break;
            const std::uint8_t name_len = dir[off + 32];
            if (name_len > len - 33) break;
            const std::string name = upper(std::string(reinterpret_cast<char*>(dir + off + 33), name_len));
            if (name.rfind(wanted, 0) == 0) {
                lba = le32(dir + off + 2);
                bytes = le32(dir + off + 10);
                return true;
            }
            off += len;
        }
    }
    return false;
}

bool read_volume(Sectors& s, std::uint8_t pvd[2048]) {
    return s.user(16, pvd) && pvd[0] == 1 && std::memcmp(pvd + 1, "CD001", 5) == 0;
}

// Volume id and the serial from SYSTEM.CNF ("BOOT = cdrom:\SLUS_006.95;1").
void read_identity(Sectors& s, std::string& volume, std::string& serial) {
    std::uint8_t pvd[2048], cnf[2048];
    std::uint32_t lba = 0, bytes = 0;
    if (!read_volume(s, pvd)) return;
    volume = trim(std::string(reinterpret_cast<char*>(pvd + 40), 32));
    if (!find_file(s, pvd, "SYSTEM.CNF", lba, bytes) || !s.user(lba, cnf)) return;
    std::istringstream text(std::string(reinterpret_cast<char*>(cnf), std::min<std::uint32_t>(bytes, 2048)));
    std::string line;
    while (std::getline(text, line)) {
        std::string u = upper(trim(line));
        if (u.rfind("BOOT", 0) != 0 || u.rfind("BOOT2", 0) == 0) continue;
        const std::size_t eq = u.find('=');
        if (eq == std::string::npos) continue;
        std::string v = trim(u.substr(eq + 1));
        const std::size_t cut = v.find_last_of("\\:/");
        if (cut != std::string::npos) v = v.substr(cut + 1);
        const std::size_t semi = v.find(';');
        if (semi != std::string::npos) v = v.substr(0, semi);
        serial = trim(v);
        return;
    }
}

// psxrecomp's disc_toc_fingerprint for discs whose track map we know exactly.
std::string toc_fingerprint(std::uint32_t leadout,
                            const std::vector<std::pair<std::uint32_t, bool>>& starts_audio) {
    std::ostringstream toc;
    toc << "psxrecomp-toc-v1\n";
    toc << "tracks=" << (starts_audio.empty() ? 1 : starts_audio.size()) << "\n";
    toc << "leadout=" << leadout << "\n";
    for (std::size_t t = 0; t < starts_audio.size(); ++t)
        toc << "t=" << (t + 1) << ",a=" << (starts_audio[t].second ? 1 : 0)
            << ",start=" << starts_audio[t].first << ",pregap=0\n";
    const std::string s = toc.str();
    return sha256_hex(s.data(), s.size());
}

// ---- cue sheets -------------------------------------------------------------------

struct CueTrack { bool audio = false; int sector = 2352; std::uint32_t index1 = 0; bool has_gap = false; };
struct CueFile { std::string name; std::vector<CueTrack> tracks; };

std::uint32_t msf(const std::string& s) {
    int m = 0, sec = 0, f = 0;
    if (std::sscanf(s.c_str(), "%d:%d:%d", &m, &sec, &f) != 3) return 0;
    return std::uint32_t((m * 60 + sec) * 75 + f);
}

std::vector<CueFile> parse_cue(const std::string& text) {
    std::vector<CueFile> files;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        std::string t = trim(line);
        const std::string u = upper(t);
        if (u.rfind("FILE", 0) == 0) {
            CueFile f;
            const std::size_t a = t.find('"'), b = t.rfind('"');
            if (a != std::string::npos && b > a) f.name = t.substr(a + 1, b - a - 1);
            else {
                std::istringstream w(t.substr(4));
                w >> f.name;
            }
            files.push_back(f);
        } else if (u.rfind("TRACK", 0) == 0 && !files.empty()) {
            CueTrack tr;
            tr.audio = u.find("AUDIO") != std::string::npos;
            if (u.find("/2048") != std::string::npos) tr.sector = 2048;
            else if (u.find("/2336") != std::string::npos) tr.sector = 2336;
            files.back().tracks.push_back(tr);
        } else if (u.rfind("INDEX", 0) == 0 && !files.empty() && !files.back().tracks.empty()) {
            int idx = -1;
            char when[32] = {};
            if (std::sscanf(u.c_str(), "INDEX %d %31s", &idx, when) == 2) {
                if (idx == 1) files.back().tracks.back().index1 = msf(when);
                else if (idx == 0) files.back().tracks.back().has_gap = true;
            }
        } else if ((u.rfind("PREGAP", 0) == 0 || u.rfind("POSTGAP", 0) == 0) && !files.empty() &&
                   !files.back().tracks.empty()) {
            files.back().tracks.back().has_gap = true;
        }
    }
    return files;
}

// Find name next to the cue, ignoring case when the exact name is missing.
fs::path resolve_beside(const fs::path& dir, const std::string& name) {
    fs::path p;
    try {
        p = dir / fs::u8path(name);
    } catch (const std::exception&) {
        return {};
    }
    std::error_code ec;
    if (fs::exists(p, ec)) return p;
    const std::string want = lower(path_u8(fs::u8path(name).filename()));
    std::error_code dir_ec;
    for (const auto& e : fs::directory_iterator(dir, fs::directory_options::skip_permission_denied, dir_ec))
        if (lower(path_u8(e.path().filename())) == want) return e.path();
    return {};
}

void decide(DiscInfo& d, bool cooked, const std::string& name_hint) {
    if (upper(d.serial) == kSerial) {
        if (cooked) {
            d.verdict = Verdict::Incomplete;
            d.detail = "This .iso has no movies or voices";
        } else if (d.fingerprint == kExpectedFingerprint) {
            d.verdict = Verdict::Verified;
            d.detail = "Verified copy";
        } else {
            d.verdict = Verdict::UsaOtherDump;
            d.detail = d.fingerprint.empty() ? "Could not compare its layout" : "A different dump of the USA disc";
        }
    } else if (!d.serial.empty() || !d.volume.empty()) {
        if (mentions_clock(d.volume) || mentions_clock(name_hint)) {
            d.verdict = Verdict::OtherVersion;
            d.detail = d.serial.empty() ? "Not the USA version" : "Not the USA version (" + d.serial + ")";
        } else {
            d.verdict = Verdict::Unreadable;
            d.detail = "Another game";
        }
    } else {
        d.verdict = Verdict::Unreadable;
        d.detail = "Could not read this disc image";
    }
}

int detect_raw_sector_size(const fs::path& p, std::uint64_t bytes) {
    std::ifstream f(p, std::ios::binary);
    std::uint8_t head[16] = {};
    f.read(reinterpret_cast<char*>(head), 16);
    static const std::uint8_t sync[12] = {0, 0xff, 0xff, 0xff, 0xff, 0xff,
                                          0xff, 0xff, 0xff, 0xff, 0xff, 0};
    if (bytes % 2352 == 0 && std::memcmp(head, sync, 12) == 0) return 2352;
    if (bytes % 2048 == 0) return 2048;
    if (bytes % 2336 == 0) return 2336;
    if (std::memcmp(head, sync, 12) == 0) return 2352;
    return 0;
}

bool identify_cue_text(const std::string& text, const fs::path& dir, DiscInfo& d) {
    const std::vector<CueFile> files = parse_cue(text);
    if (files.empty() || files[0].tracks.empty()) return false;
    const fs::path first = resolve_beside(dir, files[0].name);
    if (first.empty()) { d.detail = "The .bin named in this .cue is missing"; return true; }
    FileSectors s(first, files[0].tracks[0].sector);
    if (s.ok()) read_identity(s, d.volume, d.serial);
    // Fingerprint only for track maps without gaps we would have to model.
    std::uint32_t total = 0;
    bool exact = true;
    std::vector<std::pair<std::uint32_t, bool>> starts;
    for (const CueFile& f : files) {
        const fs::path p = resolve_beside(dir, f.name);
        std::error_code ec;
        const std::uint64_t bytes = p.empty() ? 0 : fs::file_size(p, ec);
        if (p.empty() || ec || f.tracks.empty()) { exact = false; break; }
        d.bytes += bytes;
        for (const CueTrack& t : f.tracks) {
            if (t.has_gap) exact = false;
            starts.emplace_back(total + t.index1, t.audio);
        }
        total += std::uint32_t(bytes / std::uint64_t(f.tracks[0].sector));
    }
    // Multi-track pregap rules are not modelled: verify single-track dumps only
    // (Clock Tower II is one data track).
    if (starts.size() != 1 || starts[0].first != 0) exact = false;
    if (exact) d.fingerprint = toc_fingerprint(total, starts);
    decide(d, files[0].tracks[0].sector == 2048, path_u8(dir.filename()) + " " + files[0].name);
    return true;
}

// True when a .cue next to this image names it (the .cue is the one to list).
bool claimed_by_cue(const fs::path& image) {
    std::error_code ec;
    const std::string want = lower(path_u8(image.filename()));
    for (const auto& e : fs::directory_iterator(image.parent_path(), fs::directory_options::skip_permission_denied, ec)) {
        if (ext_of(e.path()) != ".cue") continue;
        std::ifstream f(e.path());
        std::stringstream ss;
        ss << f.rdbuf();
        try {
            for (const CueFile& cf : parse_cue(ss.str()))
                if (lower(path_u8(fs::u8path(cf.name).filename())) == want) return true;
        } catch (const std::exception&) {
            continue;
        }
    }
    return false;
}

bool identify_zip(const fs::path& file, DiscInfo& d) {
    mz_zip_archive zip{};
    if (!mz_zip_reader_init_file(&zip, file.u8string().c_str(), 0)) return false;
    struct Entry { mz_uint index; std::string name; std::uint64_t size; };
    std::vector<Entry> entries;
    const mz_uint n = mz_zip_reader_get_num_files(&zip);
    for (mz_uint i = 0; i < n && i < 4096; ++i) {
        mz_zip_archive_file_stat st;
        if (!mz_zip_reader_file_stat(&zip, i, &st) || st.m_is_directory) continue;
        entries.push_back({i, st.m_filename, st.m_uncomp_size});
    }
    auto find_ext = [&](const char* e) -> const Entry* {
        for (const Entry& x : entries) if (ext_of(fs::u8path(x.name)) == e) return &x;
        return nullptr;
    };
    auto find_base = [&](const std::string& base) -> const Entry* {
        const std::string want = lower(path_u8(fs::u8path(base).filename()));
        for (const Entry& x : entries)
            if (lower(path_u8(fs::u8path(x.name).filename())) == want) return &x;
        return nullptr;
    };
    bool any = false;
    if (const Entry* cue = find_ext(".cue")) {
        any = true;
        d.zip_entry = cue->name;
        std::size_t len = 0;
        void* p = mz_zip_reader_extract_to_heap(&zip, cue->index, &len, 0);
        const std::string text = p ? std::string(static_cast<char*>(p), len) : std::string();
        if (p) mz_free(p);
        const std::vector<CueFile> files = parse_cue(text);
        const Entry* bin = (!files.empty() && !files[0].tracks.empty()) ? find_base(files[0].name) : nullptr;
        if (bin) {
            const int sector = files[0].tracks[0].sector;
            ZipSectors s(&zip, bin->index, sector);
            if (s.ok()) read_identity(s, d.volume, d.serial);
            std::uint32_t total = 0;
            bool exact = files.size() == 1 && files[0].tracks.size() == 1 && files[0].tracks[0].index1 == 0 &&
                         !files[0].tracks[0].has_gap;
            total = std::uint32_t(bin->size / std::uint64_t(sector));
            d.bytes = bin->size;
            if (exact) d.fingerprint = toc_fingerprint(total, {{0, files[0].tracks[0].audio}});
            decide(d, sector == 2048, path_u8(file.filename()));
        } else {
            d.detail = "The .bin named in the zipped .cue is missing";
        }
    } else if (const Entry* chd = find_ext(".chd")) {
        any = true;
        d.zip_entry = chd->name;
        d.bytes = chd->size;
        if (mentions_clock(path_u8(file.filename())) || mentions_clock(chd->name)) {
            d.verdict = Verdict::UsaOtherDump;
            d.detail = "A .chd in a zip: checked after unpacking";
            d.serial.clear();
        } else {
            any = false;
        }
    } else {
        for (const char* e : {".bin", ".img", ".iso"}) {
            const Entry* img = find_ext(e);
            if (!img || img->size < kMinBytes) continue;
            any = true;
            d.zip_entry = img->name;
            d.bytes = img->size;
            // Sector size from the first bytes.
            int sector = 0;
            {
                ZipSectors probe(&zip, img->index, 2352);
                std::uint8_t head[2352];
                static const std::uint8_t sync[12] = {0, 0xff, 0xff, 0xff, 0xff, 0xff,
                                                      0xff, 0xff, 0xff, 0xff, 0xff, 0};
                if (probe.ok() && probe.raw(0, head) && std::memcmp(head, sync, 12) == 0) sector = 2352;
                else if (img->size % 2048 == 0) sector = 2048;
                else if (img->size % 2336 == 0) sector = 2336;
            }
            if (sector) {
                ZipSectors s(&zip, img->index, sector);
                if (s.ok()) read_identity(s, d.volume, d.serial);
                d.fingerprint = toc_fingerprint(std::uint32_t(img->size / std::uint64_t(sector)), {{0, false}});
            }
            decide(d, sector == 2048, path_u8(file.filename()));
            break;
        }
    }
    mz_zip_reader_end(&zip);
    if (!any) return false;
    if (d.verdict == Verdict::Unreadable && !mentions_clock(path_u8(file.filename())) &&
        upper(d.serial) != kSerial)
        return false;
    return true;
}

}  // namespace

bool is_candidate_extension(const fs::path& p) {
    const std::string e = ext_of(p);
    return e == ".cue" || e == ".bin" || e == ".img" || e == ".iso" || e == ".chd" || e == ".zip";
}

bool playable(const DiscInfo& d) {
    return d.verdict == Verdict::Verified || d.verdict == Verdict::UsaOtherDump ||
           d.verdict == Verdict::Incomplete;
}

bool identify(const fs::path& file, DiscInfo& d) {
    d = DiscInfo{};
    d.path = file;
    std::error_code ec;
    const std::uint64_t bytes = fs::file_size(file, ec);
    if (ec) return false;
    const std::string e = ext_of(file);
    try {
        if (e == ".cue") {
            if (bytes > 64 * 1024) return false;
            d.container = Container::Cue;
            std::ifstream f(file);
            std::stringstream ss;
            ss << f.rdbuf();
            if (!identify_cue_text(ss.str(), file.parent_path(), d)) return false;
        } else if (e == ".bin" || e == ".img" || e == ".iso") {
            if (bytes < kMinBytes || claimed_by_cue(file)) return false;
            d.container = Container::RawImage;
            d.bytes = bytes;
            const int sector = detect_raw_sector_size(file, bytes);
            if (!sector) return false;
            FileSectors s(file, sector);
            if (s.ok()) read_identity(s, d.volume, d.serial);
            d.fingerprint = toc_fingerprint(std::uint32_t(bytes / std::uint64_t(sector)), {{0, false}});
            decide(d, sector == 2048, path_u8(file.filename()));
        } else if (e == ".chd") {
            if (bytes < kMinBytes / 4) return false;
            d.container = Container::Chd;
            d.bytes = bytes;
            ChdSectors s(file);
            if (!s.ok()) {
                d.detail = "Could not open this .chd";
            } else {
                read_identity(s, d.volume, d.serial);
                std::vector<std::pair<std::uint32_t, std::uint32_t>> tracks;
                bool audio = false;
                if (s.tracks(tracks, audio) && tracks.size() == 1 && tracks[0].second == 0 && !audio)
                    d.fingerprint = toc_fingerprint(tracks[0].first, {{0, false}});
                decide(d, false, path_u8(file.filename()));
            }
        } else if (e == ".zip") {
            if (bytes < kMinBytes / 4) return false;
            d.container = Container::Zip;
            if (!identify_zip(file, d)) return false;
            d.bytes = bytes;
            return true;
        } else {
            return false;
        }
    } catch (const std::exception&) {
        // A malformed or unreadable image must not terminate the scanner.
        d.verdict = Verdict::Unreadable;
        d.detail = "Could not read this disc image";
        return mentions_clock(path_u8(file));
    }
    // Show other games only when the name suggests Clock Tower.
    if (d.verdict == Verdict::Unreadable && !mentions_clock(path_u8(file))) return false;
    return true;
}

bool read_disc_file(const DiscInfo& d, const std::string& name, std::uint32_t first, std::uint32_t count,
                    std::vector<std::uint8_t>& out) {
    out.clear();
    try {
        std::unique_ptr<Sectors> s;
        fs::path image = d.path;
        int sector = 2352;
        if (d.container == Container::Cue) {
            std::ifstream f(d.path);
            std::stringstream text;
            text << f.rdbuf();
            const std::vector<CueFile> files = parse_cue(text.str());
            if (files.empty() || files[0].tracks.empty()) return false;
            image = resolve_beside(d.path.parent_path(), files[0].name);
            sector = files[0].tracks[0].sector;
        } else if (d.container == Container::RawImage) {
            sector = detect_raw_sector_size(d.path, d.bytes);
        }
        if (d.container == Container::Zip || image.empty() || !sector) return false;
        if (d.container == Container::Chd) {
            auto chd = std::make_unique<ChdSectors>(d.path);
            if (!chd->ok()) return false;
            s = std::move(chd);
        } else {
            s = std::make_unique<FileSectors>(image, sector);
        }
        std::uint8_t pvd[2048];
        std::uint32_t lba = 0, bytes = 0;
        if (!read_volume(*s, pvd) || !find_file(*s, pvd, name, lba, bytes)) return false;
        const std::uint32_t last = bytes / 2048;
        if (first >= last) return false;
        count = std::min(count, last - first);
        out.resize(std::size_t(count) * 2048);
        for (std::uint32_t i = 0; i < count; ++i)
            if (!s->user(lba + first + i, out.data() + std::size_t(i) * 2048)) return false;
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

void sort_discs(std::vector<DiscInfo>& discs) {
    auto rank = [](const DiscInfo& d) {
        switch (d.verdict) {
        case Verdict::Verified: return 0;
        case Verdict::UsaOtherDump: return 1;
        case Verdict::Incomplete: return 2;
        case Verdict::OtherVersion: return 3;
        default: return 4;
        }
    };
    auto cont = [](const DiscInfo& d) { return d.container == Container::Zip ? 1 : 0; };   // unpacked first
    std::stable_sort(discs.begin(), discs.end(), [&](const DiscInfo& a, const DiscInfo& b) {
        if (rank(a) != rank(b)) return rank(a) < rank(b);
        if (cont(a) != cont(b)) return cont(a) < cont(b);
        return path_u8(a.path.filename()) < path_u8(b.path.filename());
    });
}

// ---- scanner ------------------------------------------------------------------------

void Scanner::start(std::vector<Root> roots) {
    stop();
    {
        std::lock_guard<std::mutex> lock(mu_);
        found_.clear();
        seen_.clear();
    }
    cancel_ = false;
    folders_ = 0;
    running_ = true;
    thread_ = std::thread([this, roots]() {
        try {
            run(roots);
        } catch (const std::exception&) {
            running_ = false;
        }
    });
}

void Scanner::stop() {
    cancel_ = true;
    if (thread_.joinable()) thread_.join();
    running_ = false;
}

std::vector<DiscInfo> Scanner::snapshot() const {
    std::lock_guard<std::mutex> lock(mu_);
    std::vector<DiscInfo> out = found_;
    sort_discs(out);
    return out;
}

void Scanner::run(std::vector<Root> roots) {
    const auto t0 = std::chrono::steady_clock::now();
    for (const Root& r : roots) {
        if (cancel_) break;
        std::error_code ec;
        if (fs::is_regular_file(r.dir, ec)) {               // a remembered file
            DiscInfo d;
            if (identify(r.dir, d)) {
                std::lock_guard<std::mutex> lock(mu_);
                const fs::path canon = fs::weakly_canonical(r.dir, ec);
                if (std::find(seen_.begin(), seen_.end(), canon) == seen_.end()) {
                    seen_.push_back(canon);
                    found_.push_back(d);
                }
            }
            continue;
        }
        walk(r.dir, r.depth);
        if (std::chrono::steady_clock::now() - t0 > std::chrono::seconds(30)) break;
    }
    running_ = false;
}

void Scanner::walk(const fs::path& dir, int depth) {
    if (cancel_) return;
    std::error_code ec;
    fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec);
    if (ec) return;
    ++folders_;
    std::vector<fs::path> subdirs;
    for (const auto& e : it) {
        if (cancel_) return;
        const std::string name = path_u8(e.path().filename());
        if (name.empty() || name[0] == '.' || name[0] == '$') continue;
        std::error_code ec2;
        if (e.is_symlink(ec2)) continue;                    // no loops
        if (e.is_directory(ec2)) {
            const std::string l = lower(name);
            if (l == "node_modules" || l == "windows" || l == "appdata" || l == "library" ||
                l == "build" || l == "cmakefiles" || l == "_deps" || l == "saves")
                continue;
            if (depth > 0) subdirs.push_back(e.path());
            continue;
        }
        if (!e.is_regular_file(ec2) || !is_candidate_extension(e.path())) continue;
        DiscInfo d;
        if (!identify(e.path(), d)) continue;
        std::lock_guard<std::mutex> lock(mu_);
        const fs::path canon = fs::weakly_canonical(e.path(), ec2);
        if (std::find(seen_.begin(), seen_.end(), canon) != seen_.end()) continue;
        seen_.push_back(canon);
        found_.push_back(d);
    }
    for (const fs::path& s : subdirs) walk(s, depth - 1);
}

// ---- unpacking ------------------------------------------------------------------------

// Keep a zip entry's relative folder layout, but never allow an absolute path,
// a drive letter, or a ".." component to escape the destination folder.
bool safe_zip_relpath(const std::string& raw, std::string& out) {
    std::string normalized;
    normalized.reserve(raw.size());
    for (char c : raw) normalized += c == '\\' ? '/' : c;
    if (normalized.empty() || normalized.front() == '/') return false;
    std::string result;
    std::size_t start = 0;
    while (start <= normalized.size()) {
        const std::size_t slash = normalized.find('/', start);
        const std::size_t end = slash == std::string::npos ? normalized.size() : slash;
        const std::string component = normalized.substr(start, end - start);
        if (!component.empty() && component != ".") {
            if (component == ".." || component.find(':') != std::string::npos ||
                component.find('\0') != std::string::npos)
                return false;
            if (!result.empty()) result += '/';
            result += component;
        }
        if (slash == std::string::npos) break;
        start = end + 1;
    }
    if (result.empty()) return false;
    out = result;
    return true;
}

bool file_crc32(const fs::path& p, std::uint64_t size, std::uint32_t& out) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    std::vector<char> buf(1 << 20);
    std::uint64_t total = 0;
    std::uint32_t crc = MZ_CRC32_INIT;
    for (;;) {
        f.read(buf.data(), std::streamsize(buf.size()));
        const std::streamsize got = f.gcount();
        if (got <= 0) break;
        total += std::uint64_t(got);
        if (total > size) return false;
        crc = std::uint32_t(mz_crc32(crc, reinterpret_cast<const unsigned char*>(buf.data()),
                                     std::size_t(got)));
    }
    if (total != size) return false;
    out = crc;
    return true;
}

bool unpack_zip(const DiscInfo& zipd, const fs::path& dest_dir, std::atomic<std::uint64_t>& done,
                std::atomic<std::uint64_t>& total, const std::atomic<bool>& cancel, fs::path& out_disc,
                std::string& error) {
    mz_zip_archive zip{};
    if (!mz_zip_reader_init_file(&zip, zipd.path.u8string().c_str(), 0)) {
        error = "Could not open the zip";
        return false;
    }
    struct Want { mz_uint index; std::string name; std::uint64_t size; std::uint32_t crc; };
    std::vector<Want> wants;
    const mz_uint n = mz_zip_reader_get_num_files(&zip);
    auto by_name = [&](const std::string& base) -> int {
        const std::string want = lower(path_u8(fs::u8path(base).filename()));
        for (mz_uint i = 0; i < n; ++i) {
            mz_zip_archive_file_stat st;
            if (mz_zip_reader_file_stat(&zip, i, &st) && !st.m_is_directory &&
                lower(path_u8(fs::u8path(st.m_filename).filename())) == want)
                return int(i);
        }
        return -1;
    };
    const int main_index = by_name(zipd.zip_entry);
    if (main_index < 0) { mz_zip_reader_end(&zip); error = "The disc is missing from the zip"; return false; }
    auto add = [&](int i) -> bool {
        mz_zip_archive_file_stat st{};
        if (i < 0 || !mz_zip_reader_file_stat(&zip, mz_uint(i), &st) || st.m_is_directory) return false;
        std::string rel;
        if (!safe_zip_relpath(st.m_filename, rel)) return false;
        for (const Want& w : wants)
            if (w.index == mz_uint(i) || w.name == rel) return true;   // cue repeats a file
        wants.push_back({mz_uint(i), rel, st.m_uncomp_size, std::uint32_t(st.m_crc32)});
        return true;
    };
    if (!add(main_index)) {
        mz_zip_reader_end(&zip);
        error = "The disc has an unsafe name in the zip";
        return false;
    }
    if (ext_of(fs::u8path(zipd.zip_entry)) == ".cue") {
        std::size_t len = 0;
        void* p = mz_zip_reader_extract_to_heap(&zip, mz_uint(main_index), &len, 0);
        const std::string text = p ? std::string(static_cast<char*>(p), len) : std::string();
        if (p) mz_free(p);
        try {
            for (const CueFile& f : parse_cue(text)) {
                const int i = by_name(f.name);
                if (i < 0) { mz_zip_reader_end(&zip); error = "A track named in the .cue is missing"; return false; }
                if (!add(i)) {
                    mz_zip_reader_end(&zip);
                    error = "A track has an unsafe name in the zip";
                    return false;
                }
            }
        } catch (const std::exception&) {
            mz_zip_reader_end(&zip);
            error = "The .cue in the zip has an invalid track name";
            return false;
        }
    }
    std::uint64_t need = 0;
    for (const Want& w : wants) {
        if (w.size > std::numeric_limits<std::uint64_t>::max() - need) {
            mz_zip_reader_end(&zip);
            error = "The zip is too large to unpack";
            return false;
        }
        need += w.size;
    }
    total = need;
    done = 0;
    const fs::path out = dest_dir / zipd.path.stem();
    std::error_code ec;
    bool already = true;                          // unpacked before: same size and CRC
    for (const Want& w : wants) {
        const fs::path f = out / fs::u8path(w.name);
        std::uint32_t crc = 0;
        if (!fs::is_regular_file(f, ec) || ec || fs::file_size(f, ec) != w.size || ec ||
            !file_crc32(f, w.size, crc) || crc != w.crc) {
            already = false;
            break;
        }
    }
    if (already) {
        mz_zip_reader_end(&zip);
        done = need;
        out_disc = out / fs::u8path(wants[0].name);
        return true;
    }
    const bool out_existed = fs::exists(out, ec);
    fs::create_directories(out, ec);
    // On cancel or failure, take back what this run wrote, so no half disc is left to be found.
    std::vector<fs::path> written;
    auto fail = [&](const std::string& msg) {
        mz_zip_reader_end(&zip);
        std::error_code rc;
        for (const fs::path& w : written) fs::remove(w, rc);
        if (!out_existed) fs::remove_all(out, rc);
        error = msg;
        return false;
    };
    constexpr std::uint64_t kFreeMargin = 64ull << 20;
    if (need > std::numeric_limits<std::uint64_t>::max() - kFreeMargin)
        return fail("The zip is too large to unpack");
    const fs::space_info sp = fs::space(out, ec);
    if (!ec && sp.available < need + kFreeMargin)
        return fail("Not enough free space to unpack (" + std::to_string((need >> 20) + 64) + " MB needed)");
    std::vector<char> buf(1 << 20);
    for (const Want& w : wants) {
        const fs::path final_path = out / fs::u8path(w.name);
        if (!final_path.parent_path().empty()) fs::create_directories(final_path.parent_path(), ec);
        fs::path part = final_path;
        part += fs::path(".part");
        written.push_back(part);
        std::ofstream f(part, std::ios::binary | std::ios::trunc);
        mz_zip_reader_extract_iter_state* it = mz_zip_reader_extract_iter_new(&zip, w.index, 0);
        if (!f || !it) {
            if (it) mz_zip_reader_extract_iter_free(it);
            f.close();
            return fail("Could not write to " + path_u8(out));
        }
        std::uint64_t got_all = 0;
        bool too_big = false;
        for (;;) {
            if (cancel) break;
            const std::size_t got = mz_zip_reader_extract_iter_read(it, buf.data(), buf.size());
            if (got == 0) break;
            if (got_all + got > w.size) { too_big = true; break; }
            f.write(buf.data(), std::streamsize(got));
            got_all += got;
            done += got;
        }
        const bool crc_ok = mz_zip_reader_extract_iter_free(it) != 0;
        f.close();
        if (cancel || too_big || !crc_ok || got_all != w.size || !f)
            return fail(cancel ? "Cancelled" : "The zip is damaged (" + w.name + ")");
        fs::rename(part, final_path, ec);
        if (ec) return fail("Could not finish " + path_u8(final_path));
        written.back() = final_path;
    }
    mz_zip_reader_end(&zip);
    out_disc = out / fs::u8path(wants[0].name);
    return true;
}

}  // namespace ct2
