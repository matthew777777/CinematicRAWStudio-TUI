// SPDX-License-Identifier: Apache-2.0
//
// Interactive terminal UI: file browser, media pool, preview (terminal
// graphics or half blocks), playback, scopes, per-take grades and presets,
// export settings and a render queue.
#include "Tui.h"

#include "ClipSummary.h"
#include "Export.h"
#include "Grade.h"
#include "Graphics.h"
#include "Lite.h"
#include "Thumbnail.h"

#include <ftxui/component/component.hpp>
#include <ftxui/component/event.hpp>
#include <ftxui/component/mouse.hpp>
#include <ftxui/component/screen_interactive.hpp>
#include <ftxui/dom/canvas.hpp>
#include <ftxui/dom/elements.hpp>
#include <ftxui/screen/box.hpp>
#include <ftxui/screen/terminal.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <map>
#include <mutex>
#include <optional>
#include <thread>

namespace fs = std::filesystem;
using namespace ftxui;
using Clock = std::chrono::steady_clock;

namespace craw::tui {
namespace {

struct QueueItem {
    std::string input, name;
    ExportOptions options;
    enum class State { Pending, Running, Done, Failed, Cancelled } state = State::Pending;
    size_t done = 0, total = 0;
    Clock::time_point started;
    std::string message;
};

const char* stateName(QueueItem::State s) {
    switch (s) {
        case QueueItem::State::Pending: return "pending";
        case QueueItem::State::Running: return "rendering";
        case QueueItem::State::Done: return "done";
        case QueueItem::State::Failed: return "failed";
        default: return "cancelled";
    }
}

constexpr double kFpsPresets[] = {0, 23.976, 24, 25, 29.97, 30, 48, 50, 59.94, 60};
constexpr double kDenoiseSteps[] = {0, 0.5, 1, 1.5};
constexpr uint32_t kKittyImage = 4242;
enum class Scope { Off, Histogram, Waveform, Count };

std::string ffmpegHint() {
#if defined(_WIN32)
    return "ffmpeg not found: only CinemaDNG export. Install it: winget install Gyan.FFmpeg";
#elif defined(__APPLE__)
    return "ffmpeg not found: only CinemaDNG export. Install it: brew install ffmpeg";
#else
    return "ffmpeg not found: only CinemaDNG export. Install the ffmpeg package (e.g. sudo apt install ffmpeg)";
#endif
}

std::string clockTime(double s) {
    char b[32];
    const int t = static_cast<int>(s + 0.5);
    if (t >= 3600) std::snprintf(b, sizeof b, "%d:%02d:%02d", t / 3600, t / 60 % 60, t % 60);
    else std::snprintf(b, sizeof b, "%d:%02d", t / 60, t % 60);
    return b;
}

Element halfBlocks(const Thumbnail& t) {
    Elements rows;
    for (uint32_t y = 0; y + 1 < t.height; y += 2) {
        Elements cells;
        for (uint32_t x = 0; x < t.width; ++x) {
            const uint8_t* a = &t.rgb[(size_t(y) * t.width + x) * 3];
            const uint8_t* b = &t.rgb[(size_t(y + 1) * t.width + x) * 3];
            cells.push_back(text("▀") | color(Color::RGB(a[0], a[1], a[2])) | bgcolor(Color::RGB(b[0], b[1], b[2])));
        }
        rows.push_back(hbox(std::move(cells)));
    }
    return vbox(std::move(rows));
}

// Braille scopes: 2 x 4 dots per cell.
Element scopeElement(const ScopeData& s, Scope kind, int cols, int rows) {
    const int w = cols * 2, h = rows * 4;
    auto c = Canvas(w, h);
    if (kind == Scope::Histogram) {
        static const Color kc[3] = {Color::RGB(230, 80, 80), Color::RGB(80, 220, 80), Color::RGB(90, 140, 255)};
        uint32_t peak = 1;
        for (int ch = 0; ch < 3; ++ch)  // the end bins, which clipping inflates, do not set the scale
            for (int v = 1; v < 255; ++v) peak = std::max(peak, s.histogram[ch][v]);
        for (int ch = 0; ch < 3; ++ch)
            for (int x = 0; x < w; ++x) {
                uint32_t n = 0;
                for (int v = x * 256 / w; v < std::max(x * 256 / w + 1, (x + 1) * 256 / w); ++v) n = std::max(n, s.histogram[ch][v]);
                if (!n) continue;
                const int top = h - 1 - static_cast<int>(std::min(1.0, double(n) / peak) * (h - 1));
                c.DrawPointLine(x, h - 1, x, top, kc[ch]);
            }
    } else if (kind == Scope::Waveform) {
        uint32_t peak = 1;
        for (uint32_t v : s.waveform) peak = std::max(peak, v);
        for (int x = 0; x < w && x < static_cast<int>(s.columns); ++x)
            for (int v = 0; v < 256; ++v) {
                const uint32_t n = s.waveform[size_t(x) * 256 + v];
                if (!n) continue;
                const int level = 90 + static_cast<int>(165 * std::sqrt(double(n) / peak));
                c.DrawPoint(x, h - 1 - v * (h - 1) / 255, true, Color::RGB(level / 2, level, level / 2));
            }
        for (int x = 0; x < w; x += 4) c.DrawPoint(x, h - 1 - 235 * (h - 1) / 255, true, Color::RGB(140, 70, 70));
    }
    return canvas(std::move(c));
}

template <typename E>
E cycle(E v, int step) {
    const int n = static_cast<int>(E::Count);
    return static_cast<E>(((static_cast<int>(v) + step) % n + n) % n);
}

}  // namespace

int runTui(const std::string& startDir, const std::vector<std::string>& preload, const std::string& outputDir,
           Graphics graphics) {
    auto screen = ScreenInteractive::Fullscreen();

    // ---- browser ----
    fs::path cwd = fs::absolute(startDir.empty() ? fs::current_path() : fs::path(startDir));
    std::vector<std::string> browserEntries;
    std::vector<fs::path> browserPaths;
    int browserSel = 0;
    auto refreshBrowser = [&] {
        browserEntries.clear();
        browserPaths.clear();
        browserEntries.push_back("../");
        browserPaths.push_back(cwd.parent_path());
        std::vector<fs::directory_entry> dirs, files;
        std::error_code ec;
        for (const auto& e : fs::directory_iterator(cwd, fs::directory_options::skip_permission_denied, ec)) {
            const auto name = e.path().filename().string();
            if (name.empty() || name[0] == '.') continue;
            if (e.is_directory(ec)) dirs.push_back(e);
            else if (e.path().extension() == ".craw" || e.path().extension() == ".CRAW") files.push_back(e);
        }
        auto byName = [](const auto& a, const auto& b) { return a.path().filename() < b.path().filename(); };
        std::sort(dirs.begin(), dirs.end(), byName);
        std::sort(files.begin(), files.end(), byName);
        for (const auto& d : dirs) { browserEntries.push_back(d.path().filename().string() + "/"); browserPaths.push_back(d.path()); }
        for (const auto& f : files) { browserEntries.push_back(f.path().filename().string()); browserPaths.push_back(f.path()); }
        browserSel = std::min<int>(browserSel, static_cast<int>(browserEntries.size()) - 1);
    };
    refreshBrowser();

    // ---- settings and grades ----
    const auto profiles = availableProfiles();
    int profileIdx = 0;
    for (size_t i = 0; i < profiles.size(); ++i)
        if (std::string(profiles[i]->id) == "prores4444") profileIdx = static_cast<int>(i);
    DevelopSettings dev;  // export settings; its grade fields follow the selected take
    int fpsIdx = 0;
    // Grade sliders (FTXUI edits floats) of the selected take; copied into `dev` every frame.
    float gEv = 0, gTemp = 0, gTint = 0, gContrast = 1, gSat = 1, gHigh = 0, gShadow = 0, gBlacks = 0, gDenoise = 0;
    auto setSliders = [&](const Grade& g) {
        gEv = float(g.exposure); gTemp = float(g.temperature); gTint = float(g.tint); gContrast = float(g.contrast);
        gSat = float(g.saturation); gHigh = float(g.highlights); gShadow = float(g.shadows); gBlacks = float(g.blacks);
        gDenoise = float(g.denoise);
    };
    auto syncGrade = [&] {
        dev.exposureEv = gEv; dev.temperature = gTemp; dev.tint = gTint; dev.contrast = gContrast;
        dev.saturation = gSat; dev.highlights = gHigh; dev.shadows = gShadow; dev.blacks = gBlacks; dev.denoise = gDenoise;
    };
    std::string status = ffmpegAvailable() ? "ready" : ffmpegHint();
    std::map<std::string, Grade> grades;  // saved grade of each take seen this session
    std::string gradeTake;                // the take the sliders belong to
    std::optional<Grade> clipboard;
    auto gradeOf = [&](const std::string& take) {
        if (auto it = grades.find(take); it != grades.end()) return it->second;
        Grade g;
        loadGrade(take, g);
        grades[take] = g;
        return g;
    };
    auto storeGrade = [&](const std::string& take, const Grade& g) {
        if (take.empty() || gradeOf(take) == g) return;
        try {
            saveGrade(take, g);
            grades[take] = g;
        } catch (const std::exception& e) {
            status = std::string("grade not saved: ") + e.what();
        }
    };

    // ---- media pool ----
    std::vector<ClipSummary> pool;
    std::vector<bool> checked;
    std::vector<std::string> poolEntries;
    int poolSel = 0;
    auto refreshPool = [&] {
        poolEntries.clear();
        for (size_t i = 0; i < pool.size(); ++i) {
            const bool graded = pool[i].error.empty() && !gradeOf(pool[i].path).neutral();
            poolEntries.push_back(std::string(checked[i] ? "[x] " : "[ ] ") + pool[i].name + (graded ? "  ◆" : "") +
                                  (!pool[i].error.empty() ? "  (unreadable)" : pool[i].rawLite ? "  (RAW Lite: u converts)" : ""));
        }
    };
    size_t previewFrame = 0;
    // Saves the sliders to the take they belong to, then loads the selected take's grade.
    auto followSelection = [&] {
        const std::string sel = poolSel >= 0 && poolSel < static_cast<int>(pool.size()) ? pool[poolSel].path : "";
        if (sel == gradeTake) return;
        syncGrade();
        storeGrade(gradeTake, Grade::of(dev));
        gradeTake = sel;
        if (!sel.empty()) setSliders(gradeOf(sel));
        syncGrade();
        refreshPool();
    };
    auto import = [&](const std::string& path) {
        for (const auto& p : pool)
            if (p.path == path) return;
        pool.push_back(ClipSummary::load(path));
        checked.push_back(false);
        poolSel = static_cast<int>(pool.size()) - 1;
        previewFrame = 0;
        followSelection();
    };
    for (const auto& p : preload) import(fs::absolute(p).string());
    std::string outDir = outputDir.empty() ? (cwd / "craw-export").string() : outputDir;
    bool showBrowser = true, showHelp = false, showSavePreset = false, showLoadPreset = false;
    Scope scope = Scope::Off;

    // ---- RAW Lite conversion ----
    std::thread liteWorker;
    std::atomic<bool> converting{false};

    // ---- render queue ----
    std::mutex qm;
    std::vector<QueueItem> queue;
    std::atomic<bool> rendering{false}, cancel{false};
    std::thread worker;

    // ---- preview: a background worker, latest request wins; it also plays ----
    struct ThumbRequest { std::string path; size_t frame; DevelopSettings settings; uint32_t w, h; bool even; uint64_t gen; };
    std::mutex tm;  // guards everything down to playFps
    std::condition_variable tcv;
    std::optional<ThumbRequest> pendingThumb;
    Thumbnail thumb;
    uint64_t thumbGen = 0, imageGen = 0;  // imageGen: bumps with every new preview image
    bool thumbStop = false, playing = false;
    Clock::time_point playStart;
    size_t playStartFrame = 0, playShown = 0;
    double playFps = 0;  // measured presentation rate
    std::string thumbKey;
    // All cores: a render in progress only slows down; the preview is what is being watched.
    const unsigned previewThreads = std::max(2u, std::thread::hardware_concurrency());
    std::thread thumbWorker([&] {
        Previewer previewer;
        std::optional<ThumbRequest> last;
        for (;;) {
            ThumbRequest r;
            {
                std::unique_lock l(tm);
                for (;;) {
                    if (thumbStop) return;
                    if (pendingThumb) {
                        r = *pendingThumb;
                        pendingThumb.reset();
                        break;
                    }
                    if (playing && last && thumb.frames > 0) {
                        // Real time: develop the frame due now, skipping any that are late.
                        const double fps = thumb.fps > 0 ? thumb.fps : 30;
                        const auto now = Clock::now();
                        size_t due = playStartFrame + static_cast<size_t>(std::chrono::duration<double>(now - playStart).count() * fps);
                        if (due >= thumb.frames) {  // loop
                            playStart = now;
                            playStartFrame = due = 0;
                            playShown = 0;
                        }
                        if (due == last->frame) {  // early: wait for the next frame's time
                            tcv.wait_until(l, playStart + std::chrono::duration_cast<Clock::duration>(
                                                              std::chrono::duration<double>((due + 1 - playStartFrame) / fps)));
                            continue;
                        }
                        r = *last;
                        r.frame = due;
                        r.gen = thumbGen;
                        break;
                    }
                    tcv.wait(l);
                }
            }
            Thumbnail t = previewer.render(r.path, r.frame, r.settings, r.w, r.h, r.even, previewThreads);
            {
                std::lock_guard l(tm);
                if (r.gen == thumbGen) {
                    thumb = std::move(t);
                    ++imageGen;
                    if (playing) {
                        const double el = std::chrono::duration<double>(Clock::now() - playStart).count();
                        playFps = el > 0.25 ? ++playShown / el : (++playShown, 0.0);
                    }
                }
                last = r;
            }
            screen.PostEvent(Event::Custom);
        }
    });

    // Preview size in cells: about 40 % of the terminal width, in the take's aspect ratio.
    const CellSize cell = graphics == Graphics::Blocks ? CellSize{1, 2} : cellSize();
    int previewCols = 56, previewRows = 16;
    // `otherRows`: the terminal rows everything but the picture needs. The
    // aspect ratio comes from the take, never from the last preview: a preview
    // rounded to whole cells would change the box and request another preview.
    auto layoutPreview = [&](const ClipSummary* take, int otherRows) {
        const auto term = Terminal::Size();
        const double aspect = take && take->width > 0 && take->height > 0 ? double(take->height) / take->width : 9.0 / 16;
        previewCols = std::clamp(term.dimx * 2 / 5, 40, 160);
        previewRows = std::max(4, static_cast<int>(previewCols * aspect * cell.width / cell.height + 0.5));
        const int maxRows = std::max(4, term.dimy - otherRows);
        if (previewRows > maxRows) {
            previewRows = maxRows;
            previewCols = std::max(20, static_cast<int>(maxRows / aspect * cell.height / cell.width));
        }
    };
    auto previewPixels = [&](uint32_t& w, uint32_t& h) {
        if (graphics == Graphics::Blocks) { w = previewCols; h = previewRows * 2; return; }
        w = std::min<uint32_t>(previewCols * cell.width, 1280);
        h = std::min<uint32_t>(previewRows * cell.height, 960);
    };
    auto maybeRequestThumb = [&] {
        if (poolSel < 0 || poolSel >= static_cast<int>(pool.size()) || !pool[poolSel].error.empty()) return;
        uint32_t w, h;
        previewPixels(w, h);
        char key[640];
        std::snprintf(key, sizeof key, "%s|%s|%ux%u|%d%d|%.3f%.1f%.1f%.2f%.2f%.2f%.2f%.3f%.2f|%d%d%d", pool[poolSel].path.c_str(),
                      playing ? "play" : std::to_string(previewFrame).c_str(), w, h, static_cast<int>(dev.gamut),
                      static_cast<int>(dev.transfer), dev.exposureEv, dev.temperature, dev.tint, dev.contrast, dev.saturation,
                      dev.highlights, dev.shadows, dev.blacks, dev.denoise, dev.lensCorrection, dev.clipHighlights,
                      dev.hotPixelCorrection);
        if (thumbKey == key) return;
        thumbKey = key;
        std::lock_guard l(tm);
        // During playback a settings change continues from the frame on screen.
        const size_t frame = playing && thumb.frames ? thumb.frame : previewFrame;
        pendingThumb = ThumbRequest{pool[poolSel].path, frame, dev, w, h, graphics == Graphics::Blocks, ++thumbGen};
        tcv.notify_one();
    };
    auto setPlaying = [&](bool on) {
        std::lock_guard l(tm);
        if (on == playing) return;
        playing = on;
        playFps = 0;
        playShown = 0;
        if (on) {
            playStart = Clock::now();
            playStartFrame = thumb.frames && previewFrame + 1 < thumb.frames ? previewFrame : 0;
        } else if (thumb.frames) {
            previewFrame = thumb.frame;
        }
        tcv.notify_one();
    };

    auto enqueue = [&](const ClipSummary& c) {
        if (!c.error.empty()) return;
        QueueItem it;
        it.input = c.path;
        it.name = c.name;
        it.options.input = c.path;
        it.options.outputDir = outDir;
        it.options.profile = profiles[profileIdx];
        it.options.develop = dev;
        if (c.path != gradeTake) gradeOf(c.path).applyTo(it.options.develop);  // each take keeps its own grade
        it.options.fpsOverride = kFpsPresets[fpsIdx];
        it.total = c.frames;
        std::lock_guard l(qm);
        queue.push_back(it);
    };
    auto startRender = [&] {
        if (rendering) return;
        if (worker.joinable()) worker.join();
        rendering = true;
        cancel = false;
        worker = std::thread([&] {
            for (;;) {
                size_t idx = SIZE_MAX;
                ExportOptions opt;
                {
                    std::lock_guard l(qm);
                    for (size_t i = 0; i < queue.size(); ++i)
                        if (queue[i].state == QueueItem::State::Pending) { idx = i; break; }
                    if (idx == SIZE_MAX || cancel) break;
                    queue[idx].state = QueueItem::State::Running;
                    queue[idx].started = Clock::now();
                    opt = queue[idx].options;
                }
                screen.PostEvent(Event::Custom);
                Clock::time_point lastPost;
                const auto res = runExport(opt, [&](size_t done, size_t total) {
                    { std::lock_guard l(qm); queue[idx].done = done; queue[idx].total = total; }
                    if (Clock::now() - lastPost > std::chrono::milliseconds(100)) {  // at most 10 redraws a second
                        lastPost = Clock::now();
                        screen.PostEvent(Event::Custom);
                    }
                }, &cancel);
                {
                    std::lock_guard l(qm);
                    auto& q = queue[idx];
                    q.state = res.ok ? QueueItem::State::Done : cancel ? QueueItem::State::Cancelled : QueueItem::State::Failed;
                    char buf[64];
                    std::snprintf(buf, sizeof buf, " (%.1f s, %.1f fps)", res.seconds, res.seconds > 0 ? res.frames / res.seconds : 0.0);
                    q.message = res.ok ? res.output + buf : res.message;
                }
                screen.PostEvent(Event::Custom);
            }
            rendering = false;
            screen.PostEvent(Event::Custom);
        });
    };

    // ---- components ----
    MenuOption browserOpt;
    browserOpt.on_enter = [&] {
        if (browserSel < 0 || browserSel >= static_cast<int>(browserPaths.size())) return;
        const fs::path p = browserPaths[browserSel];
        std::error_code ec;
        if (fs::is_directory(p, ec)) {
            cwd = p;
            browserSel = 0;
            refreshBrowser();
        } else {
            setPlaying(false);
            import(p.string());
            status = "imported " + p.filename().string();
        }
    };
    auto browser = Menu(&browserEntries, &browserSel, browserOpt);
    MenuOption poolOpt;
    poolOpt.on_change = [&] {
        setPlaying(false);
        previewFrame = 0;
        followSelection();
    };
    auto poolMenu = Menu(&poolEntries, &poolSel, poolOpt);
    auto sliders = Container::Vertical({
        Slider("Exposure   ", &gEv, -4.f, 4.f, 0.1f),
        Slider("Temperature", &gTemp, -100.f, 100.f, 2.f),
        Slider("Tint       ", &gTint, -100.f, 100.f, 2.f),
        Slider("Contrast   ", &gContrast, 0.5f, 2.f, 0.02f),
        Slider("Saturation ", &gSat, 0.f, 2.f, 0.02f),
        Slider("Highlights ", &gHigh, -1.f, 1.f, 0.02f),
        Slider("Shadows    ", &gShadow, -1.f, 1.f, 0.02f),
        Slider("Blacks     ", &gBlacks, -0.05f, 0.05f, 0.001f),
        Slider("Denoise    ", &gDenoise, 0.f, 2.f, 0.1f),
    });
    bool gradeMode = false;
    auto panes = Container::Horizontal({browser, poolMenu, Maybe(sliders, &gradeMode)});

    // ---- preset dialogs ----
    std::string presetName;
    InputOption nameOpt;
    nameOpt.multiline = false;
    nameOpt.on_enter = [&] {
        syncGrade();
        try {
            savePreset(presetName, Grade::of(dev));
            status = "saved preset \"" + presetName + "\"";
            showSavePreset = false;
        } catch (const std::exception& e) {
            status = e.what();
        }
    };
    auto nameInput = Input(&presetName, "name", nameOpt);
    auto saveDialog = Renderer(nameInput, [&] {
        return window(text(" Save this grade as a preset "),
                      vbox({hbox({text("Name: "), nameInput->Render() | size(WIDTH, EQUAL, 32)}),
                            text("Enter saves, Esc cancels") | dim}));
    });
    std::vector<std::string> presets;
    int presetSel = 0;
    MenuOption presetOpt;
    presetOpt.on_enter = [&] {
        if (presetSel < 0 || presetSel >= static_cast<int>(presets.size())) return;
        Grade g;
        if (loadPreset(presets[presetSel], g)) {
            setSliders(g);
            status = "applied preset \"" + presets[presetSel] + "\"";
        }
        showLoadPreset = false;
    };
    auto presetMenu = Menu(&presets, &presetSel, presetOpt);
    auto loadDialog = Renderer(presetMenu, [&] {
        Element body = presets.empty() ? text("No presets yet: S saves the current grade as one.") | dim
                                       : presetMenu->Render() | vscroll_indicator | frame | size(HEIGHT, LESS_THAN, 12);
        return window(text(" Apply a preset to this take "), vbox({body, text("Enter applies, Esc closes") | dim})) |
               size(WIDTH, GREATER_THAN, 40);
    });

    Thumbnail shown;  // the preview on screen (UI thread's copy)
    double fpsNow = 0;
    bool isPlaying = false;
    auto settingsRows = [&] {
        char ev[32];
        std::snprintf(ev, sizeof ev, "%+.2f EV", dev.exposureEv);
        char fps[32];
        if (kFpsPresets[fpsIdx] > 0) std::snprintf(fps, sizeof fps, "%.3g fps", kFpsPresets[fpsIdx]);
        else std::snprintf(fps, sizeof fps, "clip rate");
        char dn[64];
        if (dev.denoise > 0) std::snprintf(dn, sizeof dn, "%.1f%s", dev.denoise, shown.noiseModel ? "" : " (take has no noise model)");
        else std::snprintf(dn, sizeof dn, "off");
        return vbox({
            hbox({text("codec      [c] "), text(profiles[profileIdx]->label) | bold}),
            hbox({text("frame rate [f] "), text(fps) | bold}),
            hbox({text("gamut      [g] "), text(gamutName(dev.gamut)) | bold}),
            hbox({text("transfer   [t] "), text(transferName(dev.transfer)) | bold}),
            hbox({text("exposure [e/E] "), text(ev) | bold}),
            hbox({text("denoise    [n] "), text(dn) | bold}),
            hbox({text("lens corr  [l] "), text(dev.lensCorrection ? "on" : "off") | bold}),
            hbox({text("highlights [y] "), text(dev.clipHighlights ? "neutral clip" : "raw") | bold}),
            hbox({text("resolution [h] "), text(dev.halfResolution ? "half (2x2 superpixel)" : "full (DualGreen)") | bold}),
            hbox({text("output         "), text(outDir) | dim}),
        });
    };

    // Terminal images are written after FTXUI has drawn the frame, into the
    // preview box. Kitty keeps its image under the text (sent again only when
    // it changes); iTerm2 and Sixel images are drawn again after every frame,
    // because FTXUI rewrites every cell.
    Box previewBox, seekBox;
    bool imageVisible = false;
    uint64_t sentGen = 0;
    bool kittyShown = false;
    std::string encoded;  // iTerm2 / Sixel escape of the current image
    auto paintImage = [&] {
        const bool show = imageVisible && !showHelp && !showSavePreset && !showLoadPreset;
        std::string out;
        if (!show) {
            if (graphics == Graphics::Kitty && kittyShown) {
                out = "\033_Ga=d,d=i,i=" + std::to_string(kKittyImage) + ",q=2\033\\";  // keeps the image data
                kittyShown = false;
            }
        } else {
            Thumbnail img;
            uint64_t gen;
            {
                std::lock_guard l(tm);
                gen = imageGen;
                if (gen != sentGen) img = thumb;
            }
            const int cols = previewBox.x_max - previewBox.x_min + 1, rows = previewBox.y_max - previewBox.y_min + 1;
            if (gen != sentGen && img.width) {
                if (graphics == Graphics::Kitty) out += kittyTransmit(kKittyImage, img.rgb.data(), img.width, img.height);
                else if (graphics == Graphics::Iterm) encoded = itermImage(encodePng(img.rgb.data(), img.width, img.height), cols, rows);
                else encoded = encodeSixel(img.rgb.data(), img.width, img.height);
                sentGen = gen;
            }
            if (sentGen && cols > 0 && rows > 0) {
                out += kSaveCursor + cursorTo(previewBox.x_min, previewBox.y_min);
                out += graphics == Graphics::Kitty ? kittyPlace(kKittyImage, cols, rows) : encoded;
                out += kRestoreCursor;
                kittyShown = graphics == Graphics::Kitty;
            }
        }
        if (!out.empty()) std::cout << out << std::flush;
    };

    auto renderer = Renderer(panes, [&] {
        syncGrade();
        if (!gradeTake.empty() && Grade::of(dev) != gradeOf(gradeTake)) {
            storeGrade(gradeTake, Grade::of(dev));
            refreshPool();
        }
        {
            std::lock_guard l(tm);
            shown = thumb;
            fpsNow = playFps;
            isPlaying = playing;
        }
        if (isPlaying && shown.frames) previewFrame = shown.frame;
        const bool hasTake = poolSel >= 0 && poolSel < static_cast<int>(pool.size());
        Elements meta;
        if (hasTake)
            for (const auto& [k, v] : pool[poolSel].rows())
                meta.push_back(hbox({text(k) | size(WIDTH, EQUAL, 13) | dim, text(v)}));
        else
            meta.push_back(text("No take selected.") | dim);
        // Scopes take the Clip pane's place, at the same height.
        const int middleRows = static_cast<int>(meta.size());
        size_t queueRows;
        {
            std::lock_guard l(qm);
            queueRows = std::max<size_t>(1, queue.size());
        }
        // Title, status, help, queue window; preview borders, frame line, seek bar;
        // middle and lower windows with their borders.
        const int otherRows = 3 + 2 + static_cast<int>(queueRows) + 4 + middleRows + 2 + (gradeMode ? 12 : 10) + 2;
        layoutPreview(hasTake ? &pool[poolSel] : nullptr, otherRows);
        maybeRequestThumb();

        // Preview, its frame line and the seek bar.
        Element picture;
        imageVisible = false;
        if (!hasTake) picture = text("Import .craw takes from the browser (Enter).") | dim;
        else if (!shown.error.empty()) picture = text("preview: " + shown.error) | dim;
        else if (shown.width == 0) picture = text("developing preview…") | dim;
        else if (graphics == Graphics::Blocks) picture = halfBlocks(shown);
        else {
            picture = filler() | reflect(previewBox);
            imageVisible = true;
        }
        picture = picture | size(WIDTH, EQUAL, previewCols) | size(HEIGHT, EQUAL, previewRows);
        const size_t frames = std::max<size_t>(1, shown.frames);
        char info[160];
        std::snprintf(info, sizeof info, "%s %zu/%zu  %s / %s", isPlaying ? "▶" : "❚❚", shown.frame + 1, frames,
                      clockTime(shown.fps > 0 ? shown.frame / shown.fps : 0).c_str(),
                      clockTime(shown.fps > 0 ? frames / shown.fps : 0).c_str());
        char perf[64] = "";
        if (isPlaying && fpsNow > 0) std::snprintf(perf, sizeof perf, "  %.1f of %.3g fps", fpsNow, shown.fps);
        else if (shown.developMs > 0) std::snprintf(perf, sizeof perf, "  %.0f ms", shown.developMs);
        const float pos = shown.frames > 1 ? float(shown.frame) / float(shown.frames - 1) : 0.f;
        Elements previewParts = {picture, hbox({text(info), text(perf) | dim, filler(), text(graphicsName(graphics)) | dim}),
                                 gauge(pos) | reflect(seekBox) | color(Color::GrayLight)};
        Element middle = window(text(" Clip "), vbox(meta));
        if (scope != Scope::Off) {
            Element body = text("no preview yet") | dim;
            std::string title = scope == Scope::Histogram ? " Histogram (RGB) " : " Waveform (luma) ";
            if (shown.width) {
                const ScopeData sd = computeScopes(shown, static_cast<uint32_t>(previewCols * 2));
                char clip[96];
                std::snprintf(clip, sizeof clip, "clipped %.1f %%  crushed %.1f %%  (s: next scope)",
                              100.0 * sd.clipped / std::max(1u, sd.pixels), 100.0 * sd.crushed / std::max(1u, sd.pixels));
                body = vbox({scopeElement(sd, scope, previewCols, std::max(2, middleRows - 1)), text(clip) | dim});
            }
            middle = window(text(title), body | size(HEIGHT, EQUAL, middleRows));
        }

        Elements q;
        {
            std::lock_guard l(qm);
            if (queue.empty()) q.push_back(text("empty — select takes (Space) and press a / A") | dim);
            for (const auto& it : queue) {
                const float f = it.total ? float(it.done) / it.total : 0.f;
                std::string eta;
                if (it.state == QueueItem::State::Running && it.done > 0 && it.total > it.done) {
                    const double el = std::chrono::duration<double>(Clock::now() - it.started).count();
                    eta = ", " + clockTime(el / it.done * (it.total - it.done)) + " left";
                }
                q.push_back(hbox({text(it.name) | size(WIDTH, EQUAL, 34), text(" " + std::string(it.options.profile->id) + " ") | dim,
                                  gauge(f) | size(WIDTH, EQUAL, 24), text(" " + std::string(stateName(it.state)) + eta + " "),
                                  text(it.message) | dim}));
            }
        }
        auto browserPane = window(text(" Browser: " + cwd.string() + " "), browser->Render() | vscroll_indicator | frame);
        auto poolPane = window(text(" Media pool (◆ graded) "), poolMenu->Render() | vscroll_indicator | frame);
        auto gradePane = window(text(" Grade of this take (G closes, 0 resets) "), vbox({sliders->Render(),
            text("arrows adjust, ↑↓ move; saved with the take") | dim,
            text("C copy  P paste to marked  S save preset  L presets") | dim}));
        auto right = vbox({window(text(" Preview "), vbox(std::move(previewParts))), middle,
                           gradeMode ? gradePane : window(text(" Export "), settingsRows())});
        const int rightWidth = std::max(60, previewCols + 2);
        Element top = showBrowser ? hbox({browserPane | flex, poolPane | flex, right | size(WIDTH, EQUAL, rightWidth)})
                                  : hbox({poolPane | flex, right | size(WIDTH, EQUAL, rightWidth)});
        Element help = text(
            " Enter open  Space mark  a/A queue  v render  p play  , . < > frame  s scopes  G grade  C/P copy/paste  "
            "S/L presets  c f g t e E n l y h settings  b browser  ? help  q quit");
        Element main = vbox({text(" Cinematic RAW Studio — craw-tui ") | bold | center, top | flex,
                             window(text(rendering ? " Render queue (rendering) " : " Render queue "), vbox(q)),
                             text(" " + status) | dim, help | dim});
        if (showHelp) {
            auto box = window(text(" Help "), vbox({
                text("Browser: Enter opens folders and imports .craw takes into the media pool."),
                text("Media pool: Space marks takes; a queues marked takes (or this one), A queues all."),
                text("v starts rendering the queue, x cancels after the current frame."),
                text("u converts a RAW Lite take to a normal one beside it (needs FFmpeg)."),
                text("p plays and pauses at the take's frame rate (late frames are skipped)."),
                text(", . step a frame, < > jump 10 %; click the bar under the preview to seek."),
                text("s cycles the scopes: histogram, waveform, off."),
                text("G grade: exposure, temperature, tint, contrast, saturation, highlights,"),
                text("  shadows, blacks, denoise. Each take keeps its own grade (◆), saved beside"),
                text("  it as take.craw.grade.json and used by export. 0 resets it."),
                text("C copies the grade, P pastes it onto marked takes (or this one)."),
                text("S saves the grade as a named preset, L applies a preset."),
                text("c codec, f frame rate, g gamut, t transfer, e/E exposure -/+ 1/3 EV,"),
                text("n denoise (uses the take's noise model), l lens shading,"),
                text("y highlight clipping, h half resolution."),
                text("CinemaDNG export is lossless; video codecs are rendered by FFmpeg."),
                text("Preview: " + std::string(graphicsName(graphics)) + " (craw-tui --graphics kitty|iterm|sixel|blocks)."),
                text("? closes help."),
            }));
            main = dbox({main, box | clear_under | center});
        }
        if (graphics != Graphics::Blocks) screen.Post([&] { paintImage(); });
        return main;
    });

    auto withDialogs = Modal(Modal(renderer, saveDialog, &showSavePreset), loadDialog, &showLoadPreset);
    auto app = CatchEvent(withDialogs, [&](Event e) {
        if (showSavePreset || showLoadPreset) {
            if (e == Event::Escape) { showSavePreset = showLoadPreset = false; return true; }
            return false;  // typing goes to the dialog
        }
        if (e.is_mouse()) {
            const auto& m = e.mouse();
            if (m.button == Mouse::Left && m.motion == Mouse::Pressed && seekBox.Contain(m.x, m.y) && shown.frames > 1) {
                const int span = std::max(1, seekBox.x_max - seekBox.x_min);
                setPlaying(false);
                previewFrame = std::min(shown.frames - 1,
                                        static_cast<size_t>(double(m.x - seekBox.x_min) / span * (shown.frames - 1) + 0.5));
                return true;
            }
            return false;
        }
        if (e == Event::Character('q')) {
            cancel = true;
            screen.Exit();
            return true;
        }
        if (e == Event::Character('?')) { showHelp = !showHelp; return true; }
        if (e == Event::Character('b')) { showBrowser = !showBrowser; if (!showBrowser) poolMenu->TakeFocus(); return true; }
        if (e == Event::Character(' ') && poolMenu->Focused() && poolSel < static_cast<int>(pool.size())) {
            checked[poolSel] = !checked[poolSel];
            refreshPool();
            return true;
        }
        if (e == Event::Character('a')) {
            int n = 0;
            for (size_t i = 0; i < pool.size(); ++i)
                if (checked[i]) { enqueue(pool[i]); ++n; }
            if (n == 0 && poolSel < static_cast<int>(pool.size())) { enqueue(pool[poolSel]); n = 1; }
            status = "queued " + std::to_string(n) + " take(s)";
            return true;
        }
        if (e == Event::Character('A')) {
            for (const auto& c : pool) enqueue(c);
            status = "queued all takes";
            return true;
        }
        if (e == Event::Character('v') || e == Event::Character('R')) { startRender(); status = "rendering"; return true; }
        if (e == Event::Character('u')) {
            if (poolSel < 0 || poolSel >= static_cast<int>(pool.size())) return true;
            if (!pool[poolSel].rawLite) { status = "only RAW Lite takes need converting"; return true; }
            if (converting.exchange(true)) { status = "one conversion at a time"; return true; }
            if (liteWorker.joinable()) liteWorker.join();
            status = "converting " + pool[poolSel].name + " (needs FFmpeg)";
            liteWorker = std::thread([&, take = pool[poolSel].path] {
                const auto r = convertLite(take);
                screen.Post([&, r] {
                    if (r.ok) { import(r.output); refreshPool(); refreshBrowser(); }
                    status = r.ok ? "converted: " + fs::path(r.output).filename().string() : "not converted: " + r.message;
                    converting = false;
                });
                screen.PostEvent(Event::Custom);
            });
            return true;
        }
        if (e == Event::Character('x')) { cancel = true; status = "cancelling after the current frame"; return true; }
        if (e == Event::Character('p')) { setPlaying(!isPlaying); return true; }
        if (e == Event::Character('s')) { scope = cycle(scope, 1); return true; }
        if (e == Event::Character('c')) { profileIdx = (profileIdx + 1) % static_cast<int>(profiles.size()); return true; }
        if (e == Event::Character('g')) { dev.gamut = cycle(dev.gamut, 1); return true; }
        if (e == Event::Character('t')) { dev.transfer = cycle(dev.transfer, 1); return true; }
        if (e == Event::Character('e')) { gEv -= 1.f / 3; return true; }
        if (e == Event::Character('E')) { gEv += 1.f / 3; return true; }
        if (e == Event::Character('n')) {
            size_t i = 0;
            while (i < std::size(kDenoiseSteps) && kDenoiseSteps[i] <= gDenoise + 1e-3) ++i;
            gDenoise = float(i < std::size(kDenoiseSteps) ? kDenoiseSteps[i] : 0);
            if (gDenoise > 0 && shown.width && !shown.noiseModel) status = "this take records no noise model: denoise has no effect";
            return true;
        }
        if (e == Event::Character('f')) { fpsIdx = (fpsIdx + 1) % static_cast<int>(std::size(kFpsPresets)); return true; }
        if (e == Event::Character('G')) {
            gradeMode = !gradeMode;
            if (gradeMode) sliders->TakeFocus(); else poolMenu->TakeFocus();
            return true;
        }
        if (e == Event::Character('0') && gradeMode) { setSliders(Grade{}); return true; }
        if (e == Event::Character('C')) {
            syncGrade();
            clipboard = Grade::of(dev);
            status = "copied the grade";
            return true;
        }
        if (e == Event::Character('P')) {
            if (!clipboard) { status = "nothing copied yet: C copies a grade"; return true; }
            int n = 0;
            for (size_t i = 0; i < pool.size(); ++i)
                if (checked[i] && pool[i].error.empty()) {
                    if (pool[i].path == gradeTake) setSliders(*clipboard);
                    else storeGrade(pool[i].path, *clipboard);
                    ++n;
                }
            if (n == 0 && !gradeTake.empty()) { setSliders(*clipboard); n = 1; }
            refreshPool();
            status = "pasted the grade onto " + std::to_string(n) + " take(s)";
            return true;
        }
        if (e == Event::Character('S')) { presetName.clear(); showSavePreset = true; nameInput->TakeFocus(); return true; }
        if (e == Event::Character('L')) {
            presets = listPresets();
            presetSel = 0;
            showLoadPreset = true;
            presetMenu->TakeFocus();
            return true;
        }
        if (poolSel >= 0 && poolSel < static_cast<int>(pool.size())) {
            const size_t n = std::max<size_t>(1, shown.frames ? shown.frames : pool[poolSel].frames);
            const size_t jump = std::max<size_t>(1, n / 10);
            auto seek = [&](size_t f) { setPlaying(false); previewFrame = f; return true; };
            if (e == Event::Character('.')) return seek(std::min(previewFrame + 1, n - 1));
            if (e == Event::Character(',')) return seek(previewFrame > 0 ? previewFrame - 1 : 0);
            if (e == Event::Character('>')) return seek(std::min(previewFrame + jump, n - 1));
            if (e == Event::Character('<')) return seek(previewFrame > jump ? previewFrame - jump : 0);
        }
        if (e == Event::Character('l')) { dev.lensCorrection = !dev.lensCorrection; return true; }
        if (e == Event::Character('y')) { dev.clipHighlights = !dev.clipHighlights; return true; }
        if (e == Event::Character('h')) { dev.halfResolution = !dev.halfResolution; return true; }
        return false;
    });

    screen.Loop(app);
    syncGrade();
    storeGrade(gradeTake, Grade::of(dev));
    if (graphics == Graphics::Kitty) std::cout << kittyDelete(kKittyImage) << std::flush;
    cancel = true;
    if (converting) std::cout << "finishing the RAW Lite conversion..." << std::endl;
    if (liteWorker.joinable()) liteWorker.join();
    if (worker.joinable()) worker.join();
    {
        std::lock_guard l(tm);
        thumbStop = true;
    }
    tcv.notify_all();
    thumbWorker.join();
    return 0;
}

}  // namespace craw::tui
