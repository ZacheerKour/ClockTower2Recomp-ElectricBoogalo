// disc_scan.h -- find and identify copies of Clock Tower II on this computer.
//
// Reads only what it needs from each candidate (the ISO 9660 volume and
// SYSTEM.CNF) to learn which game and version it is, and computes the same
// disc fingerprint the game checks (psxrecomp's disc_toc_fingerprint).
// Our own code, MIT licensed.
#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace ct2 {

namespace fs = std::filesystem;

// The version this port is built from.
inline constexpr const char* kSerial = "SLUS_006.95";
inline constexpr const char* kExpectedFingerprint =
    "06459f9300b341e0851bdf8c09224ef7b22138cf8591ad19276f39000d40e154";

enum class Container { Cue, RawImage, Chd, Zip };

enum class Verdict {
    Verified,      // Clock Tower II (USA), same disc layout as the known dump
    UsaOtherDump,  // Clock Tower II (USA), a dump we can't fully compare
    Incomplete,    // Clock Tower II (USA) as a 2048-byte .iso: movies/voices missing
    OtherVersion,  // another game or version with "clock" in its name or volume
    Unreadable,    // looked like a disc image but could not be read
};

struct DiscInfo {
    fs::path path;             // what the player has: .cue, .bin/.iso/.img, .chd or .zip
    Container container = Container::Cue;
    std::string zip_entry;     // for zips: the disc file inside (a .cue, image or .chd)
    std::string serial;        // e.g. SLUS_006.95 (empty if unknown)
    std::string volume;        // ISO 9660 volume id
    std::string fingerprint;   // empty when it cannot be computed
    std::uint64_t bytes = 0;   // size on disk
    Verdict verdict = Verdict::Unreadable;
    std::string detail;        // short reason, for the status box
};

// Identify one file. Returns false when the file is not a disc image at all
// (wrong extension, a .bin that belongs to a .cue, too small...).
bool identify(const fs::path& file, DiscInfo& out);

// Sectors (2048 bytes each) of a file in the disc's first folder, not from inside a zip.
bool read_disc_file(const DiscInfo& d, const std::string& name, std::uint32_t first, std::uint32_t count,
                    std::vector<std::uint8_t>& out);

// True for the extensions we look at.
bool is_candidate_extension(const fs::path& p);

// Searches folders on a worker thread; the UI polls snapshot().
class Scanner {
public:
    struct Root { fs::path dir; int depth; };
    void start(std::vector<Root> roots);
    void stop();                       // waits for the worker
    bool running() const { return running_.load(); }
    int folders_seen() const { return folders_.load(); }
    std::vector<DiscInfo> snapshot() const;
    ~Scanner() { stop(); }

private:
    void run(std::vector<Root> roots);
    void walk(const fs::path& dir, int depth);
    std::atomic<bool> running_{false};
    std::atomic<bool> cancel_{false};
    std::atomic<int> folders_{0};
    mutable std::mutex mu_;
    std::vector<DiscInfo> found_;
    std::vector<fs::path> seen_;       // canonical paths already reported
    std::thread thread_;
};

// Unpack the disc files of a zip into dest_dir/<zip name>/. Progress goes to
// done/total (bytes). On success out_disc is the .cue (or image/.chd) to boot.
bool unpack_zip(const DiscInfo& zip, const fs::path& dest_dir,
                std::atomic<std::uint64_t>& done, std::atomic<std::uint64_t>& total,
                const std::atomic<bool>& cancel, fs::path& out_disc, std::string& error);

// Sort: playable first (Verified, UsaOtherDump, Incomplete), then the rest.
void sort_discs(std::vector<DiscInfo>& discs);
bool playable(const DiscInfo& d);

}  // namespace ct2
