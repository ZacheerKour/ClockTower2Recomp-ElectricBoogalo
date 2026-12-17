// Clock Tower II PC launcher: finds the player's own disc (.zip, .cue/.bin,
// .chd, .iso), checks it is Clock Tower II (USA), unpacks a zip once, and
// starts the game with it. Drawn in the style of the game's title menu.
// Our own code, MIT licensed. Contains no game data.
#include "disc_scan.h"
#include "movie_frame.h"
#include "text.h"
#include "textures.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <sstream>
#include <thread>

#include "font_data.h"   // generated: kCinzel, kGaramond (SIL Open Font License)

#ifndef CT2_GAME_EXE
#define CT2_GAME_EXE "Clock_Tower_II_-_The_Struggle_Within"
#endif

namespace ct2 {
namespace {

constexpr const char* kReport = "psx_last_run_report.json";      // the toolkit writes it where the game runs
constexpr float kW = 640.f, kH = 480.f;        // layout units (4:3, like the game)

// Colours measured from the game's own menus.
// The title menu's blues, lifted a little: a TV's gamma shows them brighter than a PC monitor does.
const Rgba kSelTop = rgb(132, 132, 236), kSelBot = rgb(62, 62, 160);     // title menu, chosen row
const Rgba kDimTop = rgb(72, 72, 146), kDimBot = rgb(36, 36, 92);        // title menu, other rows
const Rgba kOffTop = rgb(36, 36, 64), kOffBot = rgb(20, 20, 40);         // greyed
const Rgba kFootTop = rgb(86, 86, 170), kFootBot = rgb(60, 60, 130);      // prompts

// A folder as the player knows it: under the home folder it reads ~/Downloads/...
static std::string show_dir(const fs::path& dir) {
    const char* home = SDL_GetUserFolder(SDL_FOLDER_HOME);
    const std::string d = dir.u8string();
    if (!home) return d;
    std::string h = fs::u8path(home).lexically_normal().u8string();
    while (h.size() > 1 && (h.back() == '/' || h.back() == '\\')) h.pop_back();
    if (d.size() > h.size() && d.compare(0, h.size(), h) == 0 && (d[h.size()] == '/' || d[h.size()] == '\\'))
        return "~" + d.substr(h.size());
    return d;
}
const Rgba kBorder = rgb(16, 165, 165);                                  // pause window
const Rgba kCyan = rgb(0, 255, 255), kShadow = rgb(0, 49, 156);
const Rgba kYellow = rgb(255, 255, 0), kWhite = rgb(255, 255, 255), kGrey = rgb(150, 150, 150);
const Rgba kBar = rgb(110, 0, 0);

enum class Device { Keyboard, Mouse, Pad };
enum class Screen { Main, Discs, Ask, Unpack };

std::string lowercase(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

struct Settings {
    std::string disc;
    bool fullscreen = false;
    void load(const fs::path& p) {
        std::ifstream f(p);
        std::string line;
        while (std::getline(f, line)) {
            const std::size_t eq = line.find('=');
            if (eq == std::string::npos) continue;
            const std::string k = line.substr(0, eq), v = line.substr(eq + 1);
            if (k == "disc") disc = v;
            else if (k == "fullscreen") fullscreen = v == "1";
        }
    }
    void save(const fs::path& p) const {
        std::ofstream f(p, std::ios::trunc);
        f << "# Clock Tower II PC launcher. The disc you play from, remembered.\n";
        f << "disc=" << disc << "\n";
        f << "fullscreen=" << (fullscreen ? 1 : 0) << "\n";
    }
};

struct Options {
    std::vector<fs::path> search;
    bool default_search = true;
    bool list = false;
    bool play = false;
    fs::path shot;
    fs::path disc;
    fs::path game;
    std::vector<std::string> passthrough;
};

class App {
public:
    explicit App(Options o) : opt_(std::move(o)) {}
    int run();
    int list_only();

private:
    // ---- setup / discs
    std::vector<Scanner::Root> roots() const;
    void rescan();
    void refresh_discs();
    const DiscInfo* chosen() const;
    void choose(const fs::path& p);
    void offer_file(const fs::path& p);
    void play();
    void launch(const fs::path& disc);
    void start_unpack();
    void start_textures(bool download);
    void start_game(const fs::path& disc);
    fs::path game_path() const;
    void back_up_cards();
    void watch_game();

    // ---- input
    void handle(const SDL_Event& e);
    void move(int d);
    void confirm();
    void back();
    void pad_repeat(double now);

    // ---- drawing
    void layout();
    void draw();
    void load_art();
    void draw_background(double t);
    void draw_logo();
    void draw_main();
    void draw_discs();
    void draw_ask();
    void draw_unpack();
    void draw_status_box(float y);
    void draw_prompts();
    void title_row(const std::string& s, float cx, float y, float px, float glow, bool enabled, bool centred,
                   float x_left = 0.f);
    void window_box(float x, float y, float w, float h);
    void shadow_text(Font& f, float px, const std::string& s, float x, float y, Rgba c);
    void fill(float x, float y, float w, float h, Rgba c);
    void tri(float x0, float y0, float x1, float y1, float x2, float y2, Rgba c);
    void quad_line(float x0, float y0, float x1, float y1, float w, Rgba c);
    enum class Mark { Cross, Circle, None };
    void disc_icon(float cx, float cy, float r, Mark mark);
    float X(float x) const { return ox_ + x * s_; }
    float Y(float y) const { return oy_ + y * s_; }
    float P(float px) const { return px * s_; }
    void say(const std::string& msg, double secs = 6.0, const std::string& detail = "");
    void hit(int row, float x, float y, float w, float h);

    Options opt_;
    SDL_Window* win_ = nullptr;
    SDL_Renderer* ren_ = nullptr;
    SDL_Texture* art_ = nullptr;                  // from the chosen disc
    fs::path art_from_;
    float art_light_ = 0;
    bool scanned_ = false;                        // the search was over before this frame's list was read
    SDL_Process* game_ = nullptr;                 // running; our window is hidden meanwhile
    Font serif_, book_;
    fs::path exe_dir_, ini_;
    Settings set_;
    Scanner scan_;
    std::vector<DiscInfo> discs_;
    fs::path chosen_path_;
    bool user_chose_ = false;

    Screen screen_ = Screen::Main;
    int sel_ = 0, list_sel_ = 0, list_top_ = 0, ask_sel_ = 1;
    std::vector<float> glow_;
    Device device_ = Device::Keyboard;
    SDL_Gamepad* pad_ = nullptr;
    int pad_dir_ = 0;
    double pad_next_ = 0;
    float mx_ = -1, my_ = -1;
    struct Hit { int row; SDL_FRect r; };
    std::vector<Hit> hits_;

    float s_ = 1, ox_ = 0, oy_ = 0;
    int out_w_ = 0, out_h_ = 0;
    double fade_ = 1.0;           // 1 = black
    double fade_to_ = 0.0;
    std::function<void()> after_fade_;
    bool quit_ = false;

    std::string msg_, msg_detail_;
    double msg_until_ = 0;

    // file dialog results arrive on another thread
    std::mutex dlg_mu_;
    std::vector<fs::path> dlg_files_;
    bool dlg_failed_ = false;                     // no file browser on this system

    // unpacking
    std::thread unpack_thread_;
    std::atomic<bool> unpack_running_{false}, unpack_cancel_{false};
    std::atomic<std::uint64_t> unpack_done_{0}, unpack_total_{0};
    std::mutex unpack_mu_;
    bool unpack_ok_ = false;
    bool unpack_finished_ = false;
    fs::path unpack_out_;
    std::string unpack_err_;

    // AI Textures: the same thread and screens, on the way to starting the game
    enum class Job { Disc, Textures };
    Job job_ = Job::Disc;                         // what the Ask and Unpack screens are about
    Progress tex_;
    fs::path next_disc_;                          // to start once the textures are done
    double start_at_ = 0;                         // a failure stays readable until then, then the game starts
};

// ---------------------------------------------------------------- discs

std::vector<Scanner::Root> App::roots() const {
    std::vector<Scanner::Root> r;
    if (!opt_.disc.empty()) r.push_back({opt_.disc, 0});
    else if (!set_.disc.empty()) r.push_back({fs::u8path(set_.disc), 0});
    for (const fs::path& p : opt_.search) r.push_back({p, 3});
    if (!opt_.default_search) return r;
    r.push_back({exe_dir_, 2});
    // A source build lives in build/<mode>/: also look in the project's disc/ folder.
    {
        const fs::path dir = exe_dir_.lexically_normal().parent_path();   // SDL's base path ends in a separator
        for (const fs::path& up : {dir.parent_path(), dir.parent_path().parent_path()}) {
            std::error_code ec;
            if (!up.empty() && fs::is_directory(up / "disc", ec)) { r.push_back({up / "disc", 1}); break; }
        }
    }
    const SDL_Folder folders[] = {SDL_FOLDER_DOWNLOADS, SDL_FOLDER_DESKTOP, SDL_FOLDER_DOCUMENTS};
    const char* fallback[] = {"Downloads", "Desktop", "Documents"};
    const int depths[] = {3, 2, 3};
    const char* home_dir = SDL_GetUserFolder(SDL_FOLDER_HOME);
    for (int i = 0; i < 3; ++i) {
        if (const char* f = SDL_GetUserFolder(folders[i])) r.push_back({fs::u8path(f), depths[i]});
        else if (home_dir) r.push_back({fs::u8path(home_dir) / fallback[i], depths[i]});   // no XDG entry
    }
    if (const char* home = home_dir) {
        r.push_back({fs::u8path(home), 0});
        for (const char* sub : {"Games", "games", "ROMs", "roms", "Roms", "PSX", "psx", "Emulation", "emulation"})
            r.push_back({fs::u8path(home) / sub, 3});
    }
    return r;
}

void App::rescan() {
    scan_.start(roots());
}

const DiscInfo* App::chosen() const {
    for (const DiscInfo& d : discs_)
        if (d.path == chosen_path_) return &d;
    return nullptr;
}

void App::refresh_discs() {
    std::vector<DiscInfo> now = scan_.snapshot();
    // Keep files the player picked with Browse or dropped on the window.
    for (const DiscInfo& d : discs_)
        if (std::none_of(now.begin(), now.end(), [&](const DiscInfo& n) { return n.path == d.path; }))
            now.push_back(d);
    sort_discs(now);
    discs_ = std::move(now);
    const DiscInfo* c = chosen();
    if (!user_chose_ && (!c || !playable(*c))) {
        // Remembered disc first, then the best one found.
        for (const DiscInfo& d : discs_)
            if (playable(d) && d.path == fs::u8path(set_.disc)) { chosen_path_ = d.path; return; }
        for (const DiscInfo& d : discs_)
            if (playable(d)) { chosen_path_ = d.path; return; }
        if (!c && !discs_.empty()) chosen_path_ = discs_.front().path;
    }
}

void App::choose(const fs::path& p) {
    chosen_path_ = p;
    user_chose_ = true;
    const DiscInfo* c = chosen();
    if (c && playable(*c)) {
        set_.disc = p.u8string();
        set_.save(ini_);
    }
}

void App::offer_file(const fs::path& p) {
    DiscInfo d;
    if (!identify(p, d)) {
        std::error_code ec;
        if (fs::is_directory(p, ec)) {
            opt_.search.insert(opt_.search.begin(), p);
            rescan();
            say("Looking in " + p.filename().u8string());
            return;
        }
        say("That file is not a disc image Clock Tower II can use");
        return;
    }
    if (std::none_of(discs_.begin(), discs_.end(), [&](const DiscInfo& x) { return x.path == d.path; }))
        discs_.push_back(d);
    sort_discs(discs_);
    if (!playable(d)) {
        say(d.verdict == Verdict::OtherVersion ? "That is not the USA version this port needs"
                                               : "That disc is not Clock Tower II (USA)");
        return;
    }
    choose(d.path);
    screen_ = Screen::Main;
    sel_ = 0;
    say("Disc chosen", 3.0);
}

void App::play() {
    const DiscInfo* d = chosen();
    if (!d || !playable(*d)) return;
    if (d->verdict == Verdict::Incomplete) {
        job_ = Job::Disc;
        screen_ = Screen::Ask;
        ask_sel_ = 1;
        return;
    }
    if (d->container == Container::Zip) { start_unpack(); return; }
    launch(d->path);
}

void App::start_unpack() {
    const DiscInfo* d = chosen();
    if (!d || unpack_running_) return;
    job_ = Job::Disc;
    screen_ = Screen::Unpack;
    unpack_cancel_ = false;
    unpack_done_ = 0;
    unpack_total_ = d->bytes;
    {
        std::lock_guard<std::mutex> lock(unpack_mu_);
        unpack_finished_ = false;
        unpack_ok_ = false;
        unpack_err_.clear();
    }
    unpack_running_ = true;
    if (unpack_thread_.joinable()) unpack_thread_.join();
    const DiscInfo copy = *d;
    const fs::path dest = exe_dir_ / "disc";
    unpack_thread_ = std::thread([this, copy, dest]() {
        fs::path out;
        std::string err;
        bool ok = false;
        try {
            ok = unpack_zip(copy, dest, unpack_done_, unpack_total_, unpack_cancel_, out, err);
        } catch (const std::exception&) {
            ok = false;
            err = "Could not unpack this zip";
        }
        std::lock_guard<std::mutex> lock(unpack_mu_);
        unpack_ok_ = ok;
        unpack_out_ = out;
        unpack_err_ = err;
        unpack_finished_ = true;
        unpack_running_ = false;
    });
}

fs::path App::game_path() const {
    fs::path game = opt_.game.empty() ? exe_dir_ / CT2_GAME_EXE : opt_.game;
#ifdef _WIN32
    if (game.extension() != ".exe") game += ".exe";
#endif
    return game;
}

// The way to the game: with AI Textures on, the textures come first. Whatever happens there, the game starts.
void App::launch(const fs::path& disc) {
    const fs::path dir = game_path().parent_path();
    std::error_code ec;
    if (!ai_textures_on(dir) || !fs::exists(game_path(), ec)) { start_game(disc); return; }
    next_disc_ = disc;
    if (have_upscaler(dir)) { start_textures(false); return; }
    job_ = Job::Textures;
    screen_ = Screen::Ask;
    ask_sel_ = 1;
}

void App::start_textures(bool download) {
    if (unpack_running_) return;
    job_ = Job::Textures;
    screen_ = Screen::Unpack;
    tex_.cancel = false;
    tex_.download = download;
    tex_.done = tex_.total = 0;
    {
        std::lock_guard<std::mutex> lock(unpack_mu_);
        unpack_finished_ = false;
    }
    unpack_running_ = true;
    if (unpack_thread_.joinable()) unpack_thread_.join();
    unpack_thread_ = std::thread([this, download, dir = game_path().parent_path()]() {
        std::string err;
        bool ok = false;
        try {
            ok = (!download || fetch_upscaler(dir, tex_, err)) && enlarge_textures(dir, tex_, err);
        } catch (const std::exception&) {
            err = "The textures could not be enlarged";
        }
        std::lock_guard<std::mutex> lock(unpack_mu_);
        unpack_ok_ = ok;
        unpack_err_ = err;
        unpack_finished_ = true;
        unpack_running_ = false;
    });
}

void App::start_game(const fs::path& disc) {
    screen_ = Screen::Main;
    const fs::path game = game_path();
    std::error_code ec;
    if (!fs::exists(game, ec)) {
        say("The game is missing: " + game.filename().u8string());
        return;
    }
    set_.disc = disc.u8string();
    set_.save(ini_);
    fade_to_ = 1.0;
    after_fade_ = [this, game, disc]() {
        std::vector<std::string> args = {game.u8string(), "--no-launcher", "--disc", disc.u8string()};
        args.insert(args.end(), opt_.passthrough.begin(), opt_.passthrough.end());
        std::vector<const char*> argv;
        for (const std::string& a : args) argv.push_back(a.c_str());
        argv.push_back(nullptr);
        SDL_PropertiesID props = SDL_CreateProperties();
        SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, argv.data());
        // Not "background": SDL then never tells how the game ended.
        for (const char* io : {SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER,
                               SDL_PROP_PROCESS_CREATE_STDERR_NUMBER})
            SDL_SetNumberProperty(props, io, SDL_PROCESS_STDIO_NULL);
        const std::string wd = exe_dir_.u8string();
        SDL_SetStringProperty(props, SDL_PROP_PROCESS_CREATE_WORKING_DIRECTORY_STRING, wd.c_str());
        back_up_cards();
        std::error_code gone;
        fs::remove(exe_dir_ / kReport, gone);     // the game writes a new one when it ends
        game_ = SDL_CreateProcessWithProperties(props);
        SDL_DestroyProperties(props);
        if (!game_) {
            fade_to_ = 0.0;
            say(std::string("Could not start the game: ") + SDL_GetError());
            return;
        }
        if (pad_) SDL_CloseGamepad(pad_);         // the controller is the game's now
        pad_ = nullptr;
        pad_dir_ = 0;
        SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
        SDL_HideWindow(win_);
    };
}

// The game's two memory cards, as they were before this start: saves/backup/<date>/, the last ten that differ.
void App::back_up_cards() {
    // memcard_dir in game.toml counts from that file: the repository's in a build made there, else the one beside us.
    std::error_code none;
    const fs::path repo = (exe_dir_ / "../..").lexically_normal();
    const fs::path saves = (fs::exists(repo / "game.toml", none) && fs::exists(repo / "psxrecomp", none) ? repo : exe_dir_) / "saves";
    const fs::path all = saves / "backup";
    const auto bytes = [](const fs::path& p) {
        std::ifstream f(p, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(f), {});
    };
    const std::string cards[] = {bytes(saves / "card1.mcd"), bytes(saves / "card2.mcd")};
    if (cards[0].empty() && cards[1].empty()) return;
    std::error_code ec;
    std::vector<fs::path> old;
    for (fs::directory_iterator it(all, ec), end; !ec && it != end; it.increment(ec)) old.push_back(it->path());
    std::sort(old.begin(), old.end());
    if (!old.empty() && bytes(old.back() / "card1.mcd") == cards[0] && bytes(old.back() / "card2.mcd") == cards[1]) return;
    SDL_Time now = 0;
    SDL_DateTime t{};
    SDL_GetCurrentTime(&now);
    SDL_TimeToDateTime(now, &t, true);
    char name[32];
    std::snprintf(name, sizeof name, "%04d-%02d-%02d %02d.%02d.%02d", t.year, t.month, t.day, t.hour, t.minute, t.second);
    fs::create_directories(all / name, ec);
    for (int i = 0; i < 2; ++i) {
        const fs::path to = all / name / (i ? "card2.mcd" : "card1.mcd");
        std::ofstream f(to, std::ios::binary);
        if (!cards[i].empty() && !f.write(cards[i].data(), std::streamsize(cards[i].size())).flush()) return;   // keep the older ones
    }
    for (std::size_t i = 0; i + 9 < old.size(); ++i) fs::remove_all(old[i], ec);
}

// When the game ends well, so do we. Otherwise come back and say so.
void App::watch_game() {
    int code = 0;
    if (!SDL_WaitProcess(game_, false, &code)) return;
    SDL_DestroyProcess(game_);
    game_ = nullptr;
    if (code == 0) { quit_ = true; return; }
    SDL_InitSubSystem(SDL_INIT_GAMEPAD);
    SDL_ShowWindow(win_);
    SDL_RaiseWindow(win_);
    fade_to_ = 0.0;
    char text[96];
    std::snprintf(text, sizeof text, "The game stopped with an error (0x%08X)", unsigned(code));
    std::error_code ec;
    say(text, 3600.0, fs::exists(exe_dir_ / kReport, ec) ? std::string("Report: ") + kReport + ", next to this launcher" : "");
    SDL_Log("%s. %s", msg_.c_str(), msg_detail_.c_str());
}

// ---------------------------------------------------------------- input

void App::say(const std::string& msg, double secs, const std::string& detail) {
    msg_ = msg;
    msg_detail_ = detail;
    msg_until_ = SDL_GetTicks() / 1000.0 + secs;
}

// One step wraps round like the game's menus; a jump (page, Home, End) stops at the ends.
static int step(int cur, int d, int n) {
    if (d == 1 || d == -1) return ((cur + d) % n + n) % n;
    return std::clamp(cur + d, 0, n - 1);
}

void App::move(int d) {
    if (screen_ == Screen::Main) {
        sel_ = step(sel_, d, 5);
    } else if (screen_ == Screen::Discs) {
        if (discs_.empty()) return;
        list_sel_ = std::clamp(list_sel_ + d, 0, int(discs_.size()) - 1);
    } else if (screen_ == Screen::Ask) {
        ask_sel_ = step(ask_sel_, d, 2);
    }
}

void App::confirm() {
    if (fade_to_ > 0.5) return;
    if (screen_ == Screen::Main) {
        switch (sel_) {
        case 0: play(); break;
        case 1:
            screen_ = Screen::Discs;
            list_sel_ = 0;
            for (std::size_t i = 0; i < discs_.size(); ++i)
                if (discs_[i].path == chosen_path_) list_sel_ = int(i);
            break;
        case 2: rescan(); say("Searching again", 3.0); break;
        case 3: {
            static const SDL_DialogFileFilter filters[] = {
                {"Clock Tower II disc (zip, cue, chd, bin, iso)", "zip;cue;chd;bin;iso;img"},
                {"All files", "*"}};
            const std::string start = (exe_dir_ / "disc").u8string();
            SDL_ShowOpenFileDialog(
                [](void* ud, const char* const* files, int) {
                    auto* self = static_cast<App*>(ud);
                    std::lock_guard<std::mutex> lock(self->dlg_mu_);
                    if (!files) self->dlg_failed_ = true;          // error, not a cancel
                    else if (files[0]) self->dlg_files_.push_back(fs::u8path(files[0]));
                },
                this, win_, filters, 2, start.c_str(), false);
            break;
        }
        case 4:
            fade_to_ = 1.0;
            after_fade_ = [this]() { quit_ = true; };
            break;
        }
    } else if (screen_ == Screen::Discs) {
        if (discs_.empty()) { screen_ = Screen::Main; return; }
        const DiscInfo& d = discs_[std::size_t(list_sel_)];
        if (!playable(d)) {
            say(d.verdict == Verdict::OtherVersion ? "This port needs the USA version (SLUS-00695)" : d.detail);
            return;
        }
        choose(d.path);
        screen_ = Screen::Main;
        sel_ = 0;
    } else if (screen_ == Screen::Ask) {
        if (job_ == Job::Textures) {
            if (ask_sel_ == 0) start_textures(true);
            else start_game(next_disc_);
        } else if (ask_sel_ == 0) {
            screen_ = Screen::Main;
            if (const DiscInfo* d = chosen()) launch(d->path);
        } else {
            screen_ = Screen::Main;
        }
    } else if (start_at_ > 0) {
        start_at_ = 1;                            // read it, go on
    }
}

void App::back() {
    if (fade_to_ > 0.5) return;
    switch (screen_) {
    case Screen::Main:
        if (sel_ != 4) sel_ = 4;
        else confirm();
        break;
    case Screen::Discs: screen_ = Screen::Main; break;
    case Screen::Ask: screen_ = Screen::Main; break;
    case Screen::Unpack:
        if (start_at_ > 0) start_at_ = 1;
        unpack_cancel_ = tex_.cancel = true;
        break;
    }
}

void App::hit(int row, float x, float y, float w, float h) {
    hits_.push_back({row, {X(x), Y(y), P(w), P(h)}});
}

void App::handle(const SDL_Event& e) {
    switch (e.type) {
    case SDL_EVENT_QUIT: quit_ = true; break;
    case SDL_EVENT_KEY_DOWN: {
        device_ = Device::Keyboard;
        const SDL_Keycode k = e.key.key;
        if ((k == SDLK_RETURN && (e.key.mod & SDL_KMOD_ALT)) || k == SDLK_F11) {
            set_.fullscreen = !set_.fullscreen;
            SDL_SetWindowFullscreen(win_, set_.fullscreen);
            set_.save(ini_);
            break;
        }
        if (k == SDLK_UP || k == SDLK_W) move(-1);
        else if (k == SDLK_DOWN || k == SDLK_S) move(1);
        else if (k == SDLK_PAGEUP) move(-6);
        else if (k == SDLK_PAGEDOWN) move(6);
        else if (k == SDLK_HOME) move(-1000);
        else if (k == SDLK_END) move(1000);
        else if (!e.key.repeat && (k == SDLK_RETURN || k == SDLK_KP_ENTER || k == SDLK_SPACE)) confirm();
        else if (!e.key.repeat && (k == SDLK_ESCAPE || k == SDLK_BACKSPACE)) back();
        break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
        SDL_Event c = e;
        SDL_ConvertEventToRenderCoordinates(ren_, &c);
        const bool first = mx_ < 0;               // the window just appeared under the pointer
        if (std::fabs(c.motion.x - mx_) + std::fabs(c.motion.y - my_) < 1.5f) break;
        mx_ = c.motion.x;
        my_ = c.motion.y;
        if (first) break;
        device_ = Device::Mouse;
        for (const Hit& h : hits_) {
            const SDL_FPoint pt{mx_, my_};
            if (!SDL_PointInRectFloat(&pt, &h.r)) continue;
            if (screen_ == Screen::Main) sel_ = h.row;
            else if (screen_ == Screen::Discs) list_sel_ = h.row;
            else if (screen_ == Screen::Ask) ask_sel_ = h.row;
        }
        break;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
        SDL_Event c = e;
        SDL_ConvertEventToRenderCoordinates(ren_, &c);
        device_ = Device::Mouse;
        if (c.button.button == SDL_BUTTON_RIGHT) { back(); break; }
        if (c.button.button != SDL_BUTTON_LEFT) break;
        const SDL_FPoint pt{c.button.x, c.button.y};
        for (const Hit& h : hits_) {
            if (!SDL_PointInRectFloat(&pt, &h.r)) continue;
            if (screen_ == Screen::Main) sel_ = h.row;
            else if (screen_ == Screen::Discs) list_sel_ = h.row;
            else if (screen_ == Screen::Ask) ask_sel_ = h.row;
            confirm();
            break;
        }
        break;
    }
    case SDL_EVENT_MOUSE_WHEEL:
        device_ = Device::Mouse;
        if (screen_ == Screen::Discs) move(e.wheel.y > 0 ? -1 : 1);
        break;
    case SDL_EVENT_GAMEPAD_ADDED:
        if (!pad_) pad_ = SDL_OpenGamepad(e.gdevice.which);
        if (pad_ && SDL_IsJoystickVirtual(e.gdevice.which)) device_ = Device::Pad;   // the test pad above
        break;
    case SDL_EVENT_GAMEPAD_REMOVED:
        if (pad_ && SDL_GetGamepadID(pad_) == e.gdevice.which) {
            SDL_CloseGamepad(pad_);
            pad_ = nullptr;
            if (device_ == Device::Pad) device_ = Device::Keyboard;
        }
        break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN: {
        if (!pad_ || SDL_GetGamepadID(pad_) != e.gbutton.which) {
            if (pad_) SDL_CloseGamepad(pad_);
            pad_ = SDL_OpenGamepad(e.gbutton.which);
        }
        device_ = Device::Pad;
        const double now = SDL_GetTicks() / 1000.0;
        switch (e.gbutton.button) {
        case SDL_GAMEPAD_BUTTON_DPAD_UP: move(-1); pad_dir_ = -1; pad_next_ = now + 0.4; break;
        case SDL_GAMEPAD_BUTTON_DPAD_DOWN: move(1); pad_dir_ = 1; pad_next_ = now + 0.4; break;
        case SDL_GAMEPAD_BUTTON_SOUTH: case SDL_GAMEPAD_BUTTON_START: confirm(); break;
        case SDL_GAMEPAD_BUTTON_EAST: case SDL_GAMEPAD_BUTTON_BACK: back(); break;
        default: break;
        }
        break;
    }
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        if (e.gbutton.button == SDL_GAMEPAD_BUTTON_DPAD_UP || e.gbutton.button == SDL_GAMEPAD_BUTTON_DPAD_DOWN)
            pad_dir_ = 0;
        break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        if (e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTY) {
            const int dir = e.gaxis.value < -16000 ? -1 : e.gaxis.value > 16000 ? 1 : 0;
            const double now = SDL_GetTicks() / 1000.0;
            if (dir != 0 && dir != pad_dir_) { device_ = Device::Pad; move(dir); pad_next_ = now + 0.4; }
            pad_dir_ = dir;
        }
        break;
    case SDL_EVENT_DROP_FILE:
        if (e.drop.data) offer_file(fs::u8path(e.drop.data));
        break;
    default: break;
    }
}

void App::pad_repeat(double now) {
    if (pad_dir_ != 0 && now >= pad_next_) {
        move(pad_dir_);
        pad_next_ = now + 0.09;
    }
}

// ---------------------------------------------------------------- drawing helpers

void App::fill(float x, float y, float w, float h, Rgba c) {
    SDL_SetRenderDrawColorFloat(ren_, c.r, c.g, c.b, c.a);
    const SDL_FRect r{X(x), Y(y), P(w), P(h)};
    SDL_RenderFillRect(ren_, &r);
}

void App::tri(float x0, float y0, float x1, float y1, float x2, float y2, Rgba c) {
    const SDL_FColor fc{c.r, c.g, c.b, c.a};
    SDL_Vertex v[3] = {{{X(x0), Y(y0)}, fc, {}}, {{X(x1), Y(y1)}, fc, {}}, {{X(x2), Y(y2)}, fc, {}}};
    SDL_RenderGeometry(ren_, nullptr, v, 3, nullptr, 0);
}

void App::quad_line(float x0, float y0, float x1, float y1, float w, Rgba c) {
    const float dx = x1 - x0, dy = y1 - y0, len = std::max(0.001f, std::sqrt(dx * dx + dy * dy));
    const float nx = -dy / len * w * 0.5f, ny = dx / len * w * 0.5f;
    tri(x0 + nx, y0 + ny, x1 + nx, y1 + ny, x1 - nx, y1 - ny, c);
    tri(x0 + nx, y0 + ny, x1 - nx, y1 - ny, x0 - nx, y0 - ny, c);
}

void App::shadow_text(Font& f, float px, const std::string& s, float x, float y, Rgba c) {
    f.draw(ren_, P(px), s, X(x) + P(1.2f), Y(y) + P(1.2f), kShadow, kShadow);
    f.draw(ren_, P(px), s, X(x), Y(y), c, c);
}

// Pause-menu style window: dark, see-through, teal border.
void App::window_box(float x, float y, float w, float h) {
    fill(x, y, w, h, rgb(6, 6, 10, 0.86f));
    const float t = 1.4f;
    fill(x, y, w, t, kBorder);
    fill(x, y + h - t, w, t, kBorder);
    fill(x, y, t, h, kBorder);
    fill(x + w - t, y, t, h, kBorder);
}

void App::title_row(const std::string& s, float cx, float y, float px, float glow, bool enabled, bool centred,
                    float x_left) {
    auto mix = [](Rgba a, Rgba b, float t) {
        return Rgba{a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t};
    };
    Rgba top = enabled ? mix(kDimTop, kSelTop, glow) : mix(kOffTop, kDimTop, glow * 0.6f);
    Rgba bot = enabled ? mix(kDimBot, kSelBot, glow) : mix(kOffBot, kDimBot, glow * 0.6f);
    const float tracking = P(px * 0.08f);
    const float w = serif_.width(ren_, P(px), s, tracking);
    const float x = centred ? X(cx) - w * 0.5f : X(x_left);
    serif_.draw(ren_, P(px), s, x, Y(y), top, bot, tracking);
}

// PlayStation-style face button: a ring with a cross or a circle inside.
void App::disc_icon(float cx, float cy, float r, Mark mark) {
    const int n = 28;
    for (int i = 0; i < n; ++i) {
        const float a0 = float(i) / n * 6.2831853f, a1 = float(i + 1) / n * 6.2831853f;
        quad_line(cx + std::cos(a0) * r, cy + std::sin(a0) * r, cx + std::cos(a1) * r, cy + std::sin(a1) * r,
                  1.1f, kFootTop);
    }
    if (mark == Mark::Cross) {
        const float k = r * 0.45f;
        quad_line(cx - k, cy - k, cx + k, cy + k, 1.4f, rgb(110, 150, 220));
        quad_line(cx - k, cy + k, cx + k, cy - k, 1.4f, rgb(110, 150, 220));
    } else if (mark == Mark::Circle) {
        const float k = r * 0.48f;
        for (int i = 0; i < n; ++i) {
            const float a0 = float(i) / n * 6.2831853f, a1 = float(i + 1) / n * 6.2831853f;
            quad_line(cx + std::cos(a0) * k, cy + std::sin(a0) * k, cx + std::cos(a1) * k, cy + std::sin(a1) * k,
                      1.3f, rgb(220, 100, 110));
        }
    }
}

void App::layout() {
    SDL_GetCurrentRenderOutputSize(ren_, &out_w_, &out_h_);
    s_ = std::min(out_w_ / kW, out_h_ / kH);
    ox_ = (out_w_ - kW * s_) * 0.5f;
    oy_ = (out_h_ - kH * s_) * 0.5f;
}

// The mask from the opening movie (FC.FC, 133 seconds in), read from the player's own disc each time.
void App::load_art() {
    const DiscInfo* d = chosen();
    if (!d || d->path == art_from_) return;
    art_from_ = d->path;
    if (art_) SDL_DestroyTexture(art_);
    art_ = nullptr;
    art_light_ = 0;
    std::vector<std::uint8_t> sectors;
    Picture p;
    if (!playable(*d) || !read_disc_file(*d, "FC.FC", 9990, 60, sectors) || !movie_frame(sectors, 2002, p)) return;
    art_ = SDL_CreateTexture(ren_, SDL_PIXELFORMAT_RGB24, SDL_TEXTUREACCESS_STATIC, p.w, p.h);
    if (art_) SDL_UpdateTexture(art_, nullptr, p.rgb.data(), p.w * 3);
}

// Black, a slow red glow or the picture from the disc, and a clock that keeps the real time.
void App::draw_background(double t) {
    SDL_SetRenderDrawColor(ren_, 0, 0, 0, 255);
    SDL_RenderClear(ren_);
    load_art();
    const float cx = 320, cy = 250;
    const float pulse = 0.75f + 0.25f * float(std::sin(t * 0.7));
    if (art_) {
        art_light_ = opt_.shot.empty() ? std::min(1.f, art_light_ + 0.02f) : 1.f;
        const float light = art_light_ * (0.35f + 0.1f * pulse);
        SDL_SetTextureColorModFloat(art_, light, light, light);
        const SDL_FRect to{X(120), Y(0), P(kH / 0.6f), P(kH)};   // the face right of the menu
        SDL_RenderTexture(ren_, art_, nullptr, &to);
    } else {
        const int n = 64;
        std::vector<SDL_Vertex> v;
        std::vector<int> idx;
        v.push_back({{X(cx), Y(cy)}, {48 / 255.f * pulse, 6 / 255.f, 4 / 255.f, 1.f}, {}});
        for (int i = 0; i <= n; ++i) {
            const float a = float(i) / n * 6.2831853f;
            v.push_back({{X(cx + std::cos(a) * 300), Y(cy + std::sin(a) * 240)}, {0, 0, 0, 1}, {}});
            if (i > 0) idx.insert(idx.end(), {0, i, i + 1});
        }
        SDL_RenderGeometry(ren_, nullptr, v.data(), int(v.size()), idx.data(), int(idx.size()));
    }
    const Rgba face = rgb(70, 10, 6, 0.55f * pulse);
    const float R = 150;
    for (int i = 0; i < 96; ++i) {
        const float a0 = float(i) / 96 * 6.2831853f, a1 = float(i + 1) / 96 * 6.2831853f;
        quad_line(cx + std::cos(a0) * R, cy + std::sin(a0) * R, cx + std::cos(a1) * R, cy + std::sin(a1) * R,
                  2.2f, face);
    }
    for (int i = 0; i < 12; ++i) {
        const float a = float(i) / 12 * 6.2831853f;
        const float in = i % 3 == 0 ? R - 18 : R - 10;
        quad_line(cx + std::cos(a) * in, cy + std::sin(a) * in, cx + std::cos(a) * (R - 3),
                  cy + std::sin(a) * (R - 3), i % 3 == 0 ? 3.f : 1.6f, face);
    }
    SDL_Time now = 0;
    SDL_DateTime dt{};
    SDL_GetCurrentTime(&now);
    SDL_TimeToDateTime(now, &dt, true);
    const float sec = dt.second + dt.nanosecond / 1e9f;
    const float min = dt.minute + sec / 60.f, hour = float(dt.hour % 12) + min / 60.f;
    auto hand = [&](float turns, float len, float w, Rgba c) {
        const float a = turns * 6.2831853f - 1.5707963f;
        quad_line(cx - std::cos(a) * 10, cy - std::sin(a) * 10, cx + std::cos(a) * len, cy + std::sin(a) * len, w, c);
    };
    hand(hour / 12.f, 78, 5.f, face);
    hand(min / 60.f, 118, 3.2f, face);
    hand(std::floor(sec) / 60.f, 132, 1.2f, rgb(130, 18, 10, 0.55f * pulse));
}

void App::draw_logo() {
    const float px = 30, tr = P(2.2f);
    const std::string a = "CLOCK TOWER II";
    for (int i = 0; i < 8; ++i) {
        const float ang = float(i) / 8 * 6.2831853f;
        serif_.draw(ren_, P(px), a, X(30) + std::cos(ang) * P(2.f), Y(20) + std::sin(ang) * P(2.f),
                    rgb(120, 12, 0, 0.16f), rgb(60, 6, 0, 0.16f), tr);
    }
    serif_.draw(ren_, P(px), a, X(30), Y(20), rgb(150, 22, 6), rgb(74, 8, 0), tr);
    serif_.draw(ren_, P(10.5f), "THE STRUGGLE WITHIN", X(33), Y(56), rgb(120, 18, 6), rgb(80, 10, 2), P(2.6f));
}

void App::draw_status_box(float y) {
    const float x = 64, w = 512, h = 74;
    window_box(x, y, w, h);
    shadow_text(book_, 17, "Disc", x + 14, y + 6, kYellow);
    fill(x + 14, y + 25, book_.width(ren_, P(17), "Disc") / s_, 1.1f, kYellow);
    const double now = SDL_GetTicks() / 1000.0;
    std::string l1, l2;
    Rgba c1 = kWhite;
    const DiscInfo* d = chosen();
    if (!msg_.empty() && now < msg_until_) {
        l1 = msg_;
        l2 = !msg_detail_.empty() ? msg_detail_ : d ? d->path.filename().u8string() : "";
        c1 = kCyan;
    } else if (d) {
        switch (d->verdict) {
        case Verdict::Verified: l1 = "Clock Tower II (USA) \xe2\x80\x94 verified copy"; break;
        case Verdict::UsaOtherDump: l1 = "Clock Tower II (USA) \xe2\x80\x94 " + d->detail; break;
        case Verdict::Incomplete: l1 = "Clock Tower II (USA) \xe2\x80\x94 no movies or voices in this .iso"; break;
        default: l1 = "Not playable: " + d->detail; c1 = rgb(255, 120, 120); break;
        }
        l2 = d->path.filename().u8string();
        if (d->container == Container::Zip) l2 += "  (unpacked once, the first time you play)";
    } else if (scan_.running()) {
        static const char* dots[] = {"", ".", "..", "..."};
        l1 = std::string("Looking for your copy of Clock Tower II") + dots[int(now * 2.5) % 4];
        l2 = "Searched " + std::to_string(scan_.folders_seen()) + " folders";
    } else {
        l1 = "No copy of Clock Tower II found";
        l2 = "Put your .zip, .cue/.bin or .chd in the disc folder, or choose BROWSE";
        c1 = rgb(255, 120, 120);
    }
    shadow_text(book_, 16, book_.fit(ren_, P(16), l1, P(w - 28)), x + 14, y + 30, c1);
    shadow_text(book_, 14, book_.fit(ren_, P(14), l2, P(w - 28)), x + 14, y + 50, kGrey);
    int playable_count = 0;
    for (const DiscInfo& x2 : discs_) playable_count += playable(x2) ? 1 : 0;
    if (playable_count > 1) {
        const std::string n = std::to_string(playable_count) + " copies found";
        const float tw = book_.width(ren_, P(13), n) / s_;
        shadow_text(book_, 13, n, x + w - 14 - tw, y + 8, kGrey);
    }
}

void App::draw_prompts() {
    std::string ok = "ENTER", no = "ESC";
    bool icons = false;
    if (device_ == Device::Mouse) { ok = "LEFT CLICK"; no = "RIGHT CLICK"; }
    else if (device_ == Device::Pad && pad_) {
        const SDL_GamepadButtonLabel l = SDL_GetGamepadButtonLabel(pad_, SDL_GAMEPAD_BUTTON_SOUTH);
        const SDL_GamepadButtonLabel l2 = SDL_GetGamepadButtonLabel(pad_, SDL_GAMEPAD_BUTTON_EAST);
        if (l == SDL_GAMEPAD_BUTTON_LABEL_CROSS) icons = true;
        auto name = [](SDL_GamepadButtonLabel x) -> std::string {
            switch (x) {
            case SDL_GAMEPAD_BUTTON_LABEL_A: return "A";
            case SDL_GAMEPAD_BUTTON_LABEL_B: return "B";
            case SDL_GAMEPAD_BUTTON_LABEL_X: return "X";
            case SDL_GAMEPAD_BUTTON_LABEL_Y: return "Y";
            default: return "";
            }
        };
        ok = name(l).empty() ? "A" : name(l);
        no = name(l2).empty() ? "B" : name(l2);
    }
    const std::string verb_ok = screen_ == Screen::Unpack ? "" : "SELECT";
    const std::string verb_no = screen_ == Screen::Main ? "EXIT"
                                : screen_ != Screen::Unpack ? "BACK"
                                : job_ == Job::Textures ? "PLAY WITHOUT WAITING" : "CANCEL";
    const float px = 12, y = 452, tr = P(1.2f);
    float x = 30;
    auto word = [&](const std::string& s) {
        serif_.draw(ren_, P(px), s, X(x), Y(y), kFootTop, kFootBot, tr);
        x += serif_.width(ren_, P(px), s, tr) / s_ + 7;
    };
    auto button = [&](const std::string& label, bool cross) {
        if (icons) { disc_icon(x + 7, y + 7.5f, 7, cross ? Mark::Cross : Mark::Circle); x += 19; }
        else if (device_ == Device::Pad) {             // a lettered pad: the letter in a ring
            disc_icon(x + 7, y + 7.5f, 7.5f, Mark::None);
            const float w = book_.width(ren_, P(13), label) / s_;
            book_.draw(ren_, P(13), label, X(x + 7 - w / 2), Y(y + 0.5f), rgb(200, 200, 240), rgb(150, 150, 210));
            x += 19;
        } else word(label);
    };
    if (!verb_ok.empty()) { button(ok, true); word(verb_ok); x += 12; }
    button(no, false);
    word(verb_no);
    const std::string tag = "PC LAUNCHER";
    const float tw = serif_.width(ren_, P(px), tag, tr) / s_;
    serif_.draw(ren_, P(px), tag, X(610 - tw), Y(y), kFootTop, kFootBot, tr);
}

void App::draw_main() {
    static const char* labels[] = {"PLAY", "CHANGE DISC", "SEARCH AGAIN", "BROWSE", "EXIT"};
    const DiscInfo* d = chosen();
    const bool can_play = d && playable(*d) && !unpack_running_;
    for (int i = 0; i < 5; ++i) {
        const float y = 104 + i * 44.f;
        const bool enabled = i == 0 ? can_play : i == 1 ? !discs_.empty() : true;
        title_row(labels[i], 320, y, 29, glow_[std::size_t(i)], enabled, true);
        if (i == sel_) {                          // the game's diamond marker, left of the chosen row
            const float half = serif_.width(ren_, P(29), labels[i], P(29 * 0.08f)) * 0.5f / s_;
            const float cx = 320 - half - 22, cy = y + 14;
            const Rgba c = enabled ? rgb(200, 200, 240) : rgb(90, 90, 130);
            tri(cx - 6, cy, cx, cy - 6, cx + 6, cy, c);
            tri(cx - 6, cy, cx + 6, cy, cx, cy + 6, c);
        }
        hit(i, 150, y - 4, 340, 40);
    }
    draw_status_box(334);
}

void App::draw_discs() {
    title_row("DISCS", 320, 18, 33, 1.f, true, true);
    title_row("- FOUND ON THIS PC -", 320, 62, 15, 0.35f, true, true);
    const int visible = 6;
    if (list_sel_ < list_top_) list_top_ = list_sel_;
    if (list_sel_ >= list_top_ + visible) list_top_ = list_sel_ - visible + 1;
    list_top_ = std::clamp(list_top_, 0, std::max(0, int(discs_.size()) - visible));
    if (discs_.empty()) {
        title_row(scan_.running() ? "SEARCHING..." : "NOTHING FOUND", 320, 140, 22, 0.4f, true, true);
    }
    for (int i = 0; i < visible && list_top_ + i < int(discs_.size()); ++i) {
        const int row = list_top_ + i;
        const DiscInfo& d = discs_[std::size_t(row)];
        const float y = 92 + i * 36.f;
        const bool sel = row == list_sel_;
        const float g = sel ? 1.f : 0.f;
        const bool ok = playable(d);
        auto mix = [&](Rgba a, Rgba b) { return Rgba{a.r + (b.r - a.r) * g, a.g + (b.g - a.g) * g, a.b + (b.b - a.b) * g, 1}; };
        const Rgba top = ok ? mix(kDimTop, kSelTop) : mix(kOffTop, kDimTop);
        const Rgba bot = ok ? mix(kDimBot, kSelBot) : mix(kOffBot, kDimBot);
        if (d.path == chosen_path_) {             // the game's diamond marker
            tri(30, y + 11, 36, y + 5, 42, y + 11, rgb(210, 210, 230));
            tri(30, y + 11, 42, y + 11, 36, y + 17, rgb(210, 210, 230));
        }
        const std::string name = book_.fit(ren_, P(20), d.path.filename().u8string(), P(380));
        book_.draw(ren_, P(20), name, X(50), Y(y), top, bot);
        std::string tag;
        switch (d.verdict) {
        case Verdict::Verified: tag = "VERIFIED"; break;
        case Verdict::UsaOtherDump: tag = "USA"; break;
        case Verdict::Incomplete: tag = "NO MOVIES"; break;
        case Verdict::OtherVersion: tag = "WRONG VERSION"; break;
        default: tag = "UNREADABLE"; break;
        }
        if (d.container == Container::Zip) tag = "ZIP \xc2\xb7 " + tag;
        const float tw = serif_.width(ren_, P(13), tag, P(1.f));
        serif_.draw(ren_, P(13), tag, X(612) - tw, Y(y + 5), top, bot, P(1.f));
        hit(row, 24, y - 4, 596, 32);
    }
    if (list_top_ > 0) tri(600, 86, 606, 78, 612, 86, kDimTop);
    if (list_top_ + visible < int(discs_.size())) tri(600, 310, 612, 310, 606, 318, kSelTop);
    // The highlighted copy's full location.
    const float x = 64, y = 334, w = 512, h = 74;
    window_box(x, y, w, h);
    if (!discs_.empty()) {
        const DiscInfo& d = discs_[std::size_t(list_sel_)];
        shadow_text(book_, 16, book_.fit(ren_, P(16), d.detail.empty() ? "Disc image" : d.detail, P(w - 28)), x + 14,
                    y + 10, playable(d) ? kWhite : rgb(255, 120, 120));
        shadow_text(book_, 13, book_.fit(ren_, P(13), show_dir(d.path.parent_path()), P(w - 28)), x + 14, y + 34,
                    kGrey);
        if (!d.serial.empty())
            shadow_text(book_, 13, d.serial + (d.volume.empty() ? "" : "   " + d.volume), x + 14, y + 52, kGrey);
    } else {
        shadow_text(book_, 16, "Drop a disc file on this window, or choose BROWSE.", x + 14, y + 26, kWhite);
    }
}

void App::draw_ask() {
    title_row("PLAY", 320, 18, 33, 1.f, true, true);
    const bool textures = job_ == Job::Textures;
    const float x = 80, y = 110, w = 480, h = 112;
    window_box(x, y, w, h);
    shadow_text(book_, 17, textures ? "AI Textures" : "Missing movies and voices", x + 16, y + 10, kYellow);
    // word-wrapped to the window, so it reads the same in any window size
    const std::string msg = textures
        ? "AI Textures is on in PC Settings. It needs the program Real-ESRGAN (45 MB, from "
          "github.com/xinntao/Real-ESRGAN). It runs on this PC only. The game collects its textures while "
          "you play, and they are enlarged the next time you start it."
        : "This .iso keeps only part of each sector, so the game's movies and voices are "
                            "lost. A .cue/.bin, .chd or .zip of the disc has everything.";
    std::string line;
    float ly = y + 40;
    std::size_t pos = 0;
    while (pos <= msg.size()) {
        std::size_t end = msg.find(' ', pos);
        if (end == std::string::npos) end = msg.size();
        const std::string word = msg.substr(pos, end - pos);
        const std::string next = line.empty() ? word : line + " " + word;
        if (!line.empty() && book_.width(ren_, P(17), next) > P(w - 32)) {
            shadow_text(book_, 17, line, x + 16, ly, kWhite);
            ly += 22;
            line = word;
        } else {
            line = next;
        }
        pos = end + 1;
    }
    if (!line.empty()) shadow_text(book_, 17, line, x + 16, ly, kWhite);
    const char* rows[] = {textures ? "DOWNLOAD IT" : "PLAY ANYWAY", textures ? "PLAY WITHOUT IT" : "BACK"};
    for (int i = 0; i < 2; ++i) {
        const float ry = 250 + i * 44.f;
        title_row(rows[i], 320, ry, 26, ask_sel_ == i ? 1.f : 0.f, true, true);
        hit(i, 180, ry - 4, 280, 38);
    }
}

void App::draw_unpack() {
    const bool textures = job_ == Job::Textures, megabytes = !textures || tex_.download;
    title_row(!textures ? "UNPACKING" : "AI TEXTURES", 320, 18, 33, 1.f, true, true);
    const float x = 80, y = 150, w = 480, h = 104;
    window_box(x, y, w, h);
    const DiscInfo* d = chosen();
    const std::string what = start_at_ > 0 ? msg_
                             : !textures ? (d ? d->path.filename().u8string() : "")
                             : tex_.download ? "Downloading Real-ESRGAN" : "Enlarging the textures the game collected";
    shadow_text(book_, 16, book_.fit(ren_, P(16), what, P(w - 32)), x + 16, y + 10, kWhite);
    const std::uint64_t done = textures ? tex_.done : unpack_done_, all = textures ? tex_.total : unpack_total_;
    const double frac = std::clamp(double(done) / double(std::max<std::uint64_t>(1, all)), 0.0, 1.0);
    const float bx = x + 16, by = y + 44, bw = w - 32, bh = 14;
    fill(bx, by, bw, bh, rgb(20, 0, 0));
    fill(bx, by, float(bw * frac), bh, kBar);
    fill(bx, by, float(bw * frac), bh * 0.4f, rgb(170, 20, 20));
    const std::string pct = std::to_string(int(frac * 100)) + "%   " +
                            std::to_string(megabytes ? done >> 20 : done) + " / " +
                            std::to_string(megabytes ? all >> 20 : all) + (megabytes ? " MB" : "");
    shadow_text(book_, 14, pct, x + 16, y + 68, kGrey);
    shadow_text(book_, 13, start_at_ > 0 ? "The game starts without them." : textures ? "The game starts when this is done."
                           : "Into the game's disc folder. This happens once.", x + 16, y + 132, kGrey);
}

void App::draw() {
    const double t = SDL_GetTicks() / 1000.0;
    layout();
    hits_.clear();
    draw_background(t);
    if (screen_ == Screen::Main) draw_logo();     // the game shows its logo on the title only
    switch (screen_) {
    case Screen::Main: draw_main(); break;
    case Screen::Discs: draw_discs(); break;
    case Screen::Ask: draw_ask(); break;
    case Screen::Unpack: draw_unpack(); break;
    }
    draw_prompts();
    if (!opt_.shot.empty() && scanned_) {
        SDL_Surface* s = SDL_RenderReadPixels(ren_, nullptr);
        if (s) SDL_SaveBMP(s, opt_.shot.u8string().c_str());
        SDL_DestroySurface(s);
        quit_ = true;
    }
    if (fade_ > 0.001) {
        SDL_SetRenderDrawColorFloat(ren_, 0, 0, 0, float(fade_));
        const SDL_FRect all{0, 0, float(out_w_), float(out_h_)};
        SDL_RenderFillRect(ren_, &all);
    }
    SDL_RenderPresent(ren_);
}

// ---------------------------------------------------------------- run

int App::list_only() {
    char* base = const_cast<char*>(SDL_GetBasePath());
    exe_dir_ = base ? fs::u8path(base) : fs::current_path();
    ini_ = exe_dir_ / "launcher.ini";
    set_.load(ini_);
    if (!opt_.disc.empty()) set_.disc = opt_.disc.u8string();
    scan_.start(roots());
    while (scan_.running()) SDL_Delay(50);
    int best = 1;
    for (const DiscInfo& d : scan_.snapshot()) {
        const char* v = d.verdict == Verdict::Verified ? "verified"
                        : d.verdict == Verdict::UsaOtherDump ? "usa"
                        : d.verdict == Verdict::Incomplete ? "incomplete"
                        : d.verdict == Verdict::OtherVersion ? "other-version" : "unreadable";
        std::printf("%s\t%s\t%s\t%s\n", v, d.serial.empty() ? "-" : d.serial.c_str(),
                    d.container == Container::Zip ? ("zip:" + d.zip_entry).c_str() : "-", d.path.u8string().c_str());
        if (playable(d)) best = 0;
    }
    return best;
}

int App::run() {
    char* base = const_cast<char*>(SDL_GetBasePath());
    exe_dir_ = base ? fs::u8path(base) : fs::current_path();
    ini_ = exe_dir_ / "launcher.ini";
    set_.load(ini_);
    if (!opt_.disc.empty()) set_.disc = opt_.disc.u8string();

    if (!serif_.load(kCinzel, sizeof kCinzel) || !book_.load(kGaramond, sizeof kGaramond)) return 1;
    SDL_DisplayID disp = SDL_GetPrimaryDisplay();
    SDL_Rect usable{0, 0, 1280, 960};
    SDL_GetDisplayUsableBounds(disp, &usable);
    int h = std::min(960, int(usable.h * 0.85));
    int w = h * 4 / 3;
    win_ = SDL_CreateWindow("Clock Tower II", w, h, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY |
                                                         (set_.fullscreen ? SDL_WINDOW_FULLSCREEN : 0));
    if (!win_) return 1;
    SDL_SetWindowMinimumSize(win_, 320, 240);
    ren_ = SDL_CreateRenderer(win_, nullptr);
    if (!ren_) return 1;
    SDL_SetRenderDrawBlendMode(ren_, SDL_BLENDMODE_BLEND);
    const bool vsync = SDL_SetRenderVSync(ren_, 1);

    glow_.assign(5, 0.f);
    rescan();
    double last = SDL_GetTicks() / 1000.0;
    std::uint64_t frame = 0;
    while (!quit_) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) handle(e);
        if (game_) {
            watch_game();
            SDL_Delay(100);
            continue;
        }
        const double now = SDL_GetTicks() / 1000.0;
        const double dt = std::min(0.1, now - last);
        last = now;
        pad_repeat(now);
        scanned_ = !scan_.running();        // asked once: the search can end after the list was read
        if (++frame % 10 == 0 || scanned_) refresh_discs();
        if (opt_.play && scanned_) { opt_.play = false; play(); }
        {
            std::vector<fs::path> files;
            bool failed = false;
            {
                std::lock_guard<std::mutex> lock(dlg_mu_);
                files.swap(dlg_files_);
                std::swap(failed, dlg_failed_);
            }
            for (const fs::path& f : files) offer_file(f);
            if (failed) say("No file browser here: drag the disc file onto this window", 6.0);
        }
        {
            std::lock_guard<std::mutex> lock(unpack_mu_);
            if (unpack_finished_) {
                unpack_finished_ = false;
                if (job_ == Job::Textures) {
                    if (unpack_ok_ || tex_.cancel) {
                        start_game(next_disc_);
                    } else {
                        say(unpack_err_, 6.0);
                        SDL_Log("AI Textures: %s", unpack_err_.c_str());
                        start_at_ = now + 5;
                    }
                } else if (unpack_ok_) {
                    DiscInfo d;
                    if (identify(unpack_out_, d) && playable(d)) {
                        discs_.push_back(d);
                        sort_discs(discs_);
                        chosen_path_ = d.path;
                        screen_ = Screen::Main;
                        launch(d.path);
                    } else {
                        screen_ = Screen::Main;
                        say("The unpacked disc is not Clock Tower II (USA)");
                    }
                } else {
                    screen_ = Screen::Main;
                    say(unpack_err_);
                }
            }
        }
        if (start_at_ > 0 && now >= start_at_) {
            start_at_ = 0;
            start_game(next_disc_);
        }
        for (int i = 0; i < 5; ++i) {
            const float target = (screen_ == Screen::Main && i == sel_) ? 1.f : 0.f;
            glow_[std::size_t(i)] += (target - glow_[std::size_t(i)]) * float(std::min(1.0, dt * 9.0));
        }
        const double speed = fade_to_ > fade_ ? 2.4 : 1.6;
        if (fade_ < fade_to_) fade_ = std::min(fade_to_, fade_ + dt * speed);
        else if (fade_ > fade_to_) fade_ = std::max(fade_to_, fade_ - dt * speed);
        if (fade_to_ >= 1.0 && fade_ >= 1.0 && after_fade_) {
            auto f = std::move(after_fade_);
            after_fade_ = nullptr;
            f();
        }
        draw();
        if (!vsync) SDL_Delay(16);
    }
    unpack_cancel_ = tex_.cancel = true;
    if (unpack_thread_.joinable()) unpack_thread_.join();
    scan_.stop();
    if (pad_) SDL_CloseGamepad(pad_);
    if (art_) SDL_DestroyTexture(art_);
    serif_.drop_atlases();
    book_.drop_atlases();
    SDL_DestroyRenderer(ren_);
    SDL_DestroyWindow(win_);
    return 0;
}

}  // namespace
}  // namespace ct2

int main(int argc, char** argv) {
    ct2::Options o;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--") {
            for (int j = i + 1; j < argc; ++j) o.passthrough.push_back(argv[j]);
            break;
        }
        if (a == "--disc" && i + 1 < argc) o.disc = ct2::fs::u8path(argv[++i]);
        else if (a == "--search" && i + 1 < argc) o.search.push_back(ct2::fs::u8path(argv[++i]));
        else if (a == "--no-default-search") o.default_search = false;
        else if (a == "--list") o.list = true;
        else if (a == "--play") o.play = true;
        else if (a == "--shot" && i + 1 < argc) o.shot = ct2::fs::u8path(argv[++i]);
        else if (a == "--game" && i + 1 < argc) o.game = ct2::fs::u8path(argv[++i]);
        else if (a == "--help" || a == "-h") {
            std::printf("Clock Tower II PC launcher\n"
                        "  --disc PATH           preselect this disc image (cue/bin, chd, iso)\n"
                        "  --search DIR          also look in DIR (repeatable)\n"
                        "  --no-default-search   only look where --search says\n"
                        "  --list                print the discs found and exit\n"
                        "  --play                start the game at once, when a playable disc is found\n"
                        "  --shot FILE.bmp       save a picture of the menu and exit\n"
                        "  --game PATH           the game executable to start\n"
                        "  -- ARGS...            passed on to the game\n");
            return 0;
        }
    }
    if (o.list) {
        ct2::App app(o);
        return app.list_only();
    }
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) return 1;
    // For checking the controller prompts on a machine with no controller:
    // CT2_LAUNCHER_TEST_PAD=ps or =xbox plugs in one of SDL's virtual pads.
    if (const char* test = SDL_getenv("CT2_LAUNCHER_TEST_PAD")) {
        SDL_VirtualJoystickDesc desc;
        SDL_INIT_INTERFACE(&desc);
        desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        desc.naxes = 6;
        desc.nbuttons = 15;
        const bool ps = SDL_strcmp(test, "ps") == 0;
        desc.vendor_id = ps ? 0x054c : 0x045e;     // a DualShock 4, or an Xbox One pad
        desc.product_id = ps ? 0x09cc : 0x02ea;
        desc.name = ps ? "Test PlayStation pad" : "Test Xbox pad";
        SDL_AttachVirtualJoystick(&desc);
    }
    int rc = 0;
    {
        ct2::App app(o);
        rc = app.run();
    }
    SDL_Quit();
    return rc;
}
