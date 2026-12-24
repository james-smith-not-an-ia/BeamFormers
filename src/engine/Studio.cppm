// The thread that computes. It owns the scene and the renderer, and decides what each frame is made of so that the window
// answers at once whatever the device: the echoes a few transmits at a time, a draft of the image from the transmits there
// are, whose size follows what the device affords, then the image at full size, some slabs at a time.
// Every other thread posts to it: gestures, commands of the page.
export module beamformers.engine:studio;

import std;
import beamformers;
import :renderer;

export namespace beamformers::engine {

/// How far the shaders are from the reference, over the points of an image that are within 40 dB of its peak.
struct Verdict {
    std::string scene;
    std::size_t points{0};   ///< Compared.
    double worst{0};         ///< Largest difference, dB.
    double mean{0};          ///< Mean of the absolute differences, dB.
    double seconds{0};       ///< The device took, for the echoes and the image.
    double reference{0};     ///< The processor took, for the echoes and the points compared.
};

class Studio {
   public:
    Studio() = default;
    ~Studio() { stop(); }
    Studio(const Studio&) = delete;
    Studio& operator=(const Studio&) = delete;

    /// Empty when the engine runs, else why it cannot. Each image is given to `show`, on the engine's thread.
    [[nodiscard]] std::string start(std::string_view device, ShowImage show) {
        if (auto why = renderer.start(device, std::move(show)); !why.empty()) return why;
        if (renderer.software()) viewBudget = 30.0;  // a sharper view is worth more there than frames nobody gets anyway
        running = true;
        thread = std::jthread([this] { run(); });
        return {};
    }

    void stop() {
        if (!thread.joinable()) return;
        {
            const std::scoped_lock lock{mutex};
            running = false;
        }
        woken.notify_all();
        thread.join();
    }

    [[nodiscard]] Renderer& device() { return renderer; }

    /// The window lost the image it showed, or refused it: it is given again.
    void redraw() {
        change([&](Scene&) { again = true; });
    }

    void resize(std::uint32_t width, std::uint32_t height, float ratio) {
        change([&](Scene&) {
            windowWidth = width;
            windowHeight = height;
            pixelRatio = ratio;
            resized = again = true;
        });
    }

    // Gestures over the scene, in pixels of the window.

    void pointerDown(double x, double y, int button) {
        change([&](Scene&) {
            held = button;
            lastX = cursorX = x;
            lastY = cursorY = y;
        });
    }
    void pointerMove(double x, double y) {
        {
            const std::scoped_lock lock{mutex};
            cursorX = x;
            cursorY = y;
            if (held == 0) return;
            scene.drag(x - lastX, y - lastY, held);
            lastX = x;
            lastY = y;
        }
        wake();
    }
    void pointerUp() {
        const std::scoped_lock lock{mutex};
        held = 0;
    }
    void wheel(double x, double y, double amount) {
        change([&](Scene& s) { s.zoom(x, y, amount); });
    }

    // Commands of the page. False: no such thing.

    bool set(std::string_view key, double value) {
        bool known = false;
        change([&](Scene& s) { known = s.set(key, value); });
        return known;
    }
    bool open(std::string_view id) {
        bool known = false;
        change([&](Scene& s) { known = s.open(id); });
        return known;
    }
    void home() {
        change([](Scene& s) { s.home(); });
    }
    void insets(double left, double top, double right, double bottom) {
        change([&](Scene& s) { s.insets(left, top, right, bottom); });
    }
    void scope(float x, float y, float width, float height) {
        change([&](Scene& s) { s.scope(x, y, width, height); });
    }
    void panels(std::vector<Panel> list) {
        change([&](Scene&) {
            glass = std::move(list);
            again = true;
        });
    }

    [[nodiscard]] std::string describe() {
        const std::scoped_lock lock{mutex};
        return scene.describe();
    }

    /// What the page shows of the engine's work, as JSON.
    [[nodiscard]] std::string status() {
        const std::scoped_lock lock{mutex};
        const auto& a = scene.acquisition();
        const auto [x, z] = scene.pointAt(cursorX, cursorY);
        const auto [cornerX, cornerZ] = scene.pointAt(0.0, 0.0);
        const BeamSpec spec = scene.beam();
        return std::format(
            R"({{"fps":{:.1f},"simulate":{:.2f},"beamform":{:.2f},"refine":{:.1f},"view":{:.2f},"scale":{:.3f},"viewScale":{:.3f},"progress":{:.3f},"rate":{:.4g},)"
            R"("elements":{},"transmits":{},"samplesPerChannel":{},"scatterers":{},"grid":[{},{},{}],"sampling":{:.4g},"wavelength":{:.5g},"algorithm":{},"wave":{},)"
            R"("volume":{},"playing":{},"time":{:.3f},"cursor":[{:.2f},{:.2f}],"corner":[{:.4f},{:.4f}],"metresPerPixel":{:.6g},"width":{},"height":{},)"
            R"("device":"{}","software":{},"error":"{}"}})",
            framesPerSecond, simulateMs, beamformMs, refineMs, viewMs, draftScale, viewScale, progress, delaysPerSecond, a.probe.elements.size(), a.events.size(), a.sampling.samples,
            scatterersShown, fineSize[0], fineSize[1], fineSize[2], a.sampling.rate, a.wavelength() * 1000.0, static_cast<int>(spec.algorithm),
            static_cast<int>(allowed(static_cast<TransmitKind>(scene.choice("transmit")), a.probe)), scene.volume(), scene.playing(),
            scene.now(), x * 1000.0, z * 1000.0, cornerX * 1000.0, cornerZ * 1000.0, scene.metresPerPixel() * 1000.0, drawnWidth, drawnHeight, renderer.deviceName(),
            renderer.software(), failure);
    }

    /// Writes what is looked at as a PNG, without the glass nor the page. Waits for the frame that does it.
    [[nodiscard]] std::expected<void, std::string> savePicture(const std::filesystem::path& path) {
        std::future<std::expected<void, std::string>> done;
        {
            const std::scoped_lock lock{mutex};
            if (!running) return std::unexpected("the engine is stopped");
            auto& request = pictures.emplace_back();
            request.path = path;
            done = request.done.get_future();
            due = true;
        }
        woken.notify_all();
        if (done.wait_for(std::chrono::seconds{60}) != std::future_status::ready) return std::unexpected("the engine did not answer");
        return done.get();
    }

    /// True once there is nothing left to compute: the echoes, the image at full size and the view of it.
    [[nodiscard]] bool settled() {
        const std::scoped_lock lock{mutex};
        return complete;
    }

    /// Forms the image of a scene on the device and compares it with the reference, point by point. The engine must not be
    /// started: this runs on the thread that calls it, without a window. `settings` change the scene once it is open.
    [[nodiscard]] std::expected<Verdict, std::string> verify(std::string_view device, std::string_view id, std::span<const std::pair<std::string, double>> settings, std::size_t points) {
        using Clock = std::chrono::steady_clock;
        if (!rendererStarted) {
            if (auto why = renderer.start(device, {}); !why.empty()) return std::unexpected(why);
            rendererStarted = true;
        }
        if (!scene.open(id)) return std::unexpected(std::format("no such scene: {}", id));
        // A grid small enough for the processor to follow, and no noise: it is not the same on both sides.
        scene.set("points", 96);
        scene.set("voxels", 32);
        scene.set("density", std::min(scene.get("density"), 1200.0));
        for (const auto& [key, value] : settings)
            if (!scene.set(key, value)) return std::unexpected(std::format("no such setting: {}", key));
        Acquisition a = scene.acquisition();
        a.scatterers = scene.scatterers();
        const Grid grid = scene.grid(1.0);
        const BeamSpec spec = scene.beam();

        std::vector<GpuElement> elements;
        for (std::size_t i = 0; i < a.probe.elements.size(); ++i) elements.push_back(toGpu(a.probe.elements[i], a.delayOf(i)));
        std::vector<GpuScatterer> scatterers;
        for (const auto& scatterer : a.scatterers) scatterers.push_back(toGpu(scatterer));

        FramePlan plan;
        const int events = static_cast<int>(a.events.size());
        plan.frame = scene.frame(grid, grid, events, static_cast<int>(scatterers.size()), grid.size[2], 0, 0, 0.0, 0.0F);
        plan.frame.medium[2] = 0.0F;
        plan.kinds = {static_cast<int>(spec.algorithm), a.events.front().point, static_cast<int>(spec.window)};
        plan.elements = elements;
        plan.scatterers = scatterers;
        plan.volume = {static_cast<std::uint32_t>(grid.size[0]), static_cast<std::uint32_t>(grid.size[1]), static_cast<std::uint32_t>(grid.size[2])};
        plan.channelSamples = a.events.size() * a.probe.elements.size() * static_cast<std::size_t>(a.sampling.samples);
        plan.simulate = std::pair{0, events};
        plan.refine = BeamPass{true, 0, static_cast<std::uint32_t>(grid.size[2])};
        plan.newEchoes = plan.newDraft = plan.newRefined = true;
        plan.show = false;
        const auto before = Clock::now();
        const auto drawn = renderer.render(plan);
        if (!drawn) return std::unexpected(drawn.error());
        Verdict verdict{std::string{id}};
        verdict.seconds = std::chrono::duration<double>(Clock::now() - before).count();
        const auto image = renderer.readImage(true);
        if (!image) return std::unexpected(image.error());

        // The reference, at points spread over the grid.
        const auto start = Clock::now();
        const Channels channels = simulate(a);
        const double peak = decibels(static_cast<double>(drawn->refinedPeak));
        Random random(11);
        double sum = 0.0;
        for (std::size_t n = 0; n < points * 8 && verdict.points < points; ++n) {
            const std::array at{static_cast<int>(random.uniform() * grid.size[0]), static_cast<int>(random.uniform() * grid.size[1]), static_cast<int>(random.uniform() * grid.size[2])};
            const std::size_t index = (static_cast<std::size_t>(at[2]) * static_cast<std::size_t>(grid.size[1]) + static_cast<std::size_t>(at[1])) * static_cast<std::size_t>(grid.size[0]) +
                                      static_cast<std::size_t>(at[0]);
            const double wanted = decibels(beamform(a, channels, spec, grid.at(at[0], at[1], at[2]), events));
            if (wanted < peak - 40.0) continue;
            const double difference = std::abs(static_cast<double>((*image)[index]) - wanted);
            verdict.worst = std::max(verdict.worst, difference);
            sum += difference;
            ++verdict.points;
        }
        verdict.mean = verdict.points > 0 ? sum / static_cast<double>(verdict.points) : 0.0;
        verdict.reference = std::chrono::duration<double>(Clock::now() - start).count();
        return verdict;
    }

   private:
    struct PictureRequest {
        std::filesystem::path path;
        std::promise<std::expected<void, std::string>> done;
    };

    void wake() {
        {
            const std::scoped_lock lock{mutex};
            due = true;
        }
        woken.notify_all();
    }

    template <typename Change>
    void change(Change&& apply) {
        {
            const std::scoped_lock lock{mutex};
            apply(scene);
            due = true;
        }
        woken.notify_all();
    }

    void run() {
        using Clock = std::chrono::steady_clock;
        const auto started = Clock::now();
        auto lastShown = started - shortestFrame, cycleStarted = started, lastFrame = started;
        std::uint64_t echoesOf = 0, imageOf = 0, viewOf = 0;
        int paletteOf = -1;
        double sceneTime = -1.0;
        int eventsDone = 0, eventsPerFrame = 1;
        std::uint32_t refinedSlabs = 0, bandSlabs = 4;
        bool viewFull = false, cycleDone = false;
        float heldPeak = 0.0F, lastPeak = 0.0F;
        double cycleSimulate = 0.0, refining = 0.0, smoothedInterval = 0.05, lastViewMs = 8.0;
        std::vector<GpuElement> elements;
        std::vector<GpuScatterer> scatterers;
        std::vector<Panel> framePanels;
        Grid draftGrid, fineGrid;
        std::array<std::uint8_t, paletteSize * 4> table{};

        for (;;) {
            FramePlan plan;
            std::optional<PictureRequest> picture;
            bool uploadPalette = false, drafted = false, refined = false, simulated = false, finalView = false;
            std::uint32_t width = 0, height = 0;
            {
                std::unique_lock lock{mutex};
                const auto stale = [&] { return scene.echoesRevision() != echoesOf || scene.imageRevision() != imageOf || scene.viewRevision() != viewOf; };
                const auto working = [&] {
                    return stale() || eventsDone < static_cast<int>(scene.acquisition().events.size()) || scene.playing() || scene.animated() || !complete || !pictures.empty() || resized ||
                           again;
                };
                if (!working() && !due) woken.wait_for(lock, std::chrono::milliseconds{250}, [&] { return due || !running; });
                // Faster than any screen would be work for nothing. The wait comes first, so that the image is of the latest gesture.
                woken.wait_until(lock, lastShown + shortestFrame, [&] { return !running; });
                if (!running) break;
                due = false;
                if (resized) {
                    renderer.resize(windowWidth, windowHeight);
                    resized = false;
                }
            }
            // The images are made again here, outside the lock: gestures are not kept waiting.
            if (const auto extent = renderer.extent()) {
                std::tie(width, height) = *extent;
            } else {
                const std::scoped_lock lock{mutex};
                failure = extent.error();
            }
            const auto now = Clock::now();
            if (width == 0 || height == 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds{50});
                continue;
            }
            {
                const std::scoped_lock lock{mutex};
                const bool sized = width != drawnWidth || height != drawnHeight;
                drawnWidth = width;
                drawnHeight = height;
                scene.resize(width, height, pixelRatio);
                const double elapsed = std::chrono::duration<double>(now - started).count();

                // The time of a scene that plays goes on once its image is formed: an image is of one moment.
                if (scene.playing() && cycleDone) {
                    scene.advance(std::min(std::chrono::duration<double>(now - cycleStarted).count(), 0.25));
                    cycleStarted = now;
                    cycleDone = false;
                } else if (!scene.playing()) {
                    cycleStarted = now;
                    heldPeak = 0.0F;
                }

                const Acquisition& a = scene.acquisition();
                const int events = static_cast<int>(a.events.size());
                const bool echoesChanged = scene.echoesRevision() != echoesOf, moved = scene.now() != sceneTime;
                if (echoesChanged) {
                    elements.clear();
                    for (std::size_t i = 0; i < a.probe.elements.size(); ++i) elements.push_back(toGpu(a.probe.elements[i], a.delayOf(i)));
                    plan.elements = elements;
                    plan.newEchoes = true;
                    eventsPerFrame = std::max(1, eventsPerFrame / 2);
                }
                if (echoesChanged || moved) {
                    scatterers.clear();
                    for (const auto& scatterer : scene.scatterers()) scatterers.push_back(toGpu(scatterer));
                    plan.scatterers = scatterers;
                    scatterersShown = scatterers.size();
                    sceneTime = scene.now();
                    eventsDone = 0;
                    cycleSimulate = 0.0;
                }
                if (eventsDone < events) {
                    // While it plays, an image is of all its transmits: a part of them would flicker.
                    const int count = std::min(scene.playing() ? events : eventsPerFrame, events - eventsDone);
                    plan.simulate = std::pair{eventsDone, eventsDone + count};
                    eventsDone += count;
                    simulated = true;
                }

                const bool imageChanged = scene.imageRevision() != imageOf;
                fineGrid = scene.grid(1.0);
                fineSize = fineGrid.size;
                const auto depth = static_cast<std::uint32_t>(fineGrid.size[2]);
                if (simulated || imageChanged) {
                    draftGrid = scene.grid(draftScale);
                    plan.draft = BeamPass{false, 0, static_cast<std::uint32_t>(draftGrid.size[2])};
                    plan.newDraft = true;
                    refinedSlabs = 0;
                    refining = 0.0;
                    drafted = true;
                } else if (!scene.playing() && eventsDone >= events && refinedSlabs < depth) {
                    const std::uint32_t end = std::min(depth, refinedSlabs + std::max(1U, bandSlabs));
                    plan.refine = BeamPass{true, refinedSlabs, end};
                    plan.newRefined = refinedSlabs == 0;
                    refinedSlabs = end;
                    refined = true;
                }
                const bool formed = eventsDone >= events && (scene.playing() || refinedSlabs >= depth);
                const bool viewChanged = scene.viewRevision() != viewOf || sized;
                echoesOf = scene.echoesRevision();
                imageOf = scene.imageRevision();
                viewOf = scene.viewRevision();

                // What is looked at is drawn again when it changed; at rest, once more at the size of the window.
                finalView = formed && !viewChanged && !drafted && !refined && !viewFull && !scene.animated();
                plan.view = drafted || refined || viewChanged || scene.animated() || finalView;
                // A picture is drawn at the size of the window, whatever it takes.
                const double scale = !pictures.empty() ? 1.0 : finalView ? std::clamp(viewScale * std::sqrt(250.0 / std::max(lastViewMs, 1.0)), viewScale, 1.0) : viewScale;
                plan.viewWidth = std::max(16U, static_cast<std::uint32_t>(std::lround(width * scale)));
                plan.viewHeight = std::max(16U, static_cast<std::uint32_t>(std::lround(height * scale)));
                if (plan.view) viewFull = finalView || scale >= 1.0;
                if (scene.animated() || scene.playing()) viewFull = true;  // it moves: no finer image comes

                const BeamSpec spec = scene.beam();
                plan.kinds = {static_cast<int>(spec.algorithm), !a.events.empty() && a.events.front().point, static_cast<int>(spec.window)};
                plan.frame = scene.frame(draftGrid, fineGrid, eventsDone, static_cast<int>(scatterers.size()), static_cast<int>(refinedSlabs), plan.viewWidth, plan.viewHeight, elapsed,
                                         heldPeak);
                plan.volume = {static_cast<std::uint32_t>(fineGrid.size[0]), static_cast<std::uint32_t>(fineGrid.size[1]), depth};
                plan.channelSamples = a.events.size() * a.probe.elements.size() * static_cast<std::size_t>(a.sampling.samples);
                plan.pixelRatio = pixelRatio;
                plan.seconds = elapsed;

                if (scene.choice("map") != paletteOf) {
                    paletteOf = scene.choice("map");
                    table = paletteTable(palettes()[static_cast<std::size_t>(std::clamp(paletteOf, 0, 4))]);
                    uploadPalette = true;
                    plan.view = true;
                }
                const bool shownAgain = std::exchange(again, false);
                if (shownAgain) framePanels = glass;
                if (!pictures.empty()) {
                    picture = std::move(pictures.front());
                    pictures.pop_front();
                    viewFull = false;  // the next image of the window is drawn again, with its glass
                }
                progress = events == 0 ? 1.0 : 0.3 * eventsDone / events + 0.7 * (scene.playing() ? 1.0 : static_cast<double>(refinedSlabs) / depth);
                complete = formed && viewFull && (!plan.view || scene.animated() || scene.playing());
                if (!plan.simulate && !plan.draft && !plan.refine && !plan.view && !shownAgain && !picture) continue;
                if (scene.playing() && eventsDone >= events) cycleDone = true;
            }

            if (uploadPalette) renderer.setPalette(table);
            plan.panels = framePanels;
            if (picture) {
                plan.panels = {};
                plan.view = true;
                plan.show = false;  // the glass is missing: the window gets its image from the next frame
            }
            Picture taken;
            const auto drawn = renderer.render(plan, picture ? &taken : nullptr);
            if (plan.show) lastShown = Clock::now();

            if (picture) {
                if (!drawn)
                    picture->done.set_value(std::unexpected(drawn.error()));
                else if (taken.rgba.empty())
                    picture->done.set_value(std::unexpected("the window has no size yet"));
                else
                    picture->done.set_value(writePng(picture->path, taken.width, taken.height, taken.rgba));
            }

            if (!drawn) std::this_thread::sleep_for(std::chrono::milliseconds{200});  // asked again a little later, not in a loop
            const std::scoped_lock lock{mutex};
            if (!drawn) {
                failure = drawn.error();
                echoesOf = 0;
                continue;
            }
            failure.clear();
            if (picture || drawn->missed) again = true;

            const double interval = std::chrono::duration<double>(Clock::now() - lastFrame).count();
            lastFrame = Clock::now();
            smoothedInterval += (std::clamp(interval, 1.0e-4, 1.0) - smoothedInterval) * 0.15;
            framesPerSecond = 1.0 / smoothedInterval;

            // Each stage follows the device: fewer transmits, a smaller draft, thinner slabs when a frame took too long.
            if (simulated) {
                const int count = plan.simulate->second - plan.simulate->first;
                cycleSimulate += drawn->simulate;
                if (eventsDone >= static_cast<int>(plan.frame.counts[1])) simulateMs = cycleSimulate;
                const double each = std::max(drawn->simulate, 0.05) / count;
                eventsPerFrame = std::clamp(static_cast<int>(simulateBudget / each), 1, maxEvents);
            }
            if (drafted) {
                beamformMs = drawn->beamform;
                const double points = static_cast<double>(draftGrid.points());
                delaysPerSecond = points * plan.frame.layout[1] * plan.frame.counts[0] / std::max(drawn->beamform * 1.0e-3, 1.0e-6);
                // A grid at a scale has that scale squared points in a plane, cubed in a volume.
                const double order = fineGrid.size[1] > 1 ? 3.0 : 2.0;
                const double ideal = draftScale * std::pow(draftBudget / std::max(drawn->beamform, 0.05), 1.0 / order);
                if (ideal < draftScale * 0.88)
                    draftScale = std::max(0.125, std::min(draftScale - 0.125, std::ceil(ideal * 8.0) / 8.0));
                else if (ideal > draftScale * 1.3)
                    draftScale = std::min(1.0, draftScale + 0.125);
                // The first slabs of the full image are sized from what the draft cost.
                const double perSlab = drawn->beamform / std::max(1, draftGrid.size[2]) * static_cast<double>(fineGrid.size[0]) * fineGrid.size[1] /
                                       (static_cast<double>(draftGrid.size[0]) * draftGrid.size[1]);
                bandSlabs = static_cast<std::uint32_t>(std::clamp(refineBudget / std::max(perSlab, 0.01), 1.0, static_cast<double>(fineGrid.size[2])));
                lastPeak = drawn->draftPeak;
                if (scene.playing()) heldPeak = std::max(heldPeak * 0.92F, lastPeak * 0.8F);
            }
            if (refined) {
                refining += drawn->beamform;
                if (refinedSlabs >= static_cast<std::uint32_t>(fineGrid.size[2])) refineMs = refining;
                const double ideal = static_cast<double>(bandSlabs) * refineBudget / std::max(drawn->beamform, 0.05);
                bandSlabs = static_cast<std::uint32_t>(std::clamp(std::min(ideal, 4.0 * static_cast<double>(bandSlabs)), 1.0, static_cast<double>(fineGrid.size[2])));
            }
            if (plan.view && !finalView && !picture) {
                viewMs = lastViewMs = std::max(drawn->view, 0.05);
                if (viewMs > viewBudget * 1.3)
                    viewScale = std::max(0.25, viewScale - 0.125);
                else if (viewMs < viewBudget * 0.45)
                    viewScale = std::min(1.0, viewScale + 0.125);
            }
        }
    }

    static constexpr std::chrono::microseconds shortestFrame{6900};  ///< Between two images given to the window: 144 a second.
    static constexpr double simulateBudget = 24.0;  ///< Milliseconds the echoes may take in a frame.
    static constexpr double draftBudget = 16.0;     ///< And the draft of the image.
    static constexpr double refineBudget = 28.0;    ///< And the slabs of the image at full size: the page stays as fluid.
    double viewBudget = 9.0;                         ///< And what is looked at; more on a device that is a processor.

    Renderer renderer;
    bool rendererStarted{false};
    std::jthread thread;

    std::mutex mutex;
    std::condition_variable woken;
    bool running{false};
    bool due{true};
    Scene scene;
    std::vector<Panel> glass;
    bool again{false};  ///< The image is to be shown again: the glass moved, or the window lost it.
    std::deque<PictureRequest> pictures;
    std::uint32_t windowWidth{0}, windowHeight{0};
    float pixelRatio{1};
    bool resized{false};
    // A drag in progress.
    int held{0};
    double lastX{0}, lastY{0}, cursorX{0}, cursorY{0};
    // What the last frames were.
    std::uint32_t drawnWidth{0}, drawnHeight{0};
    std::array<int, 3> fineSize{1, 1, 1};
    std::size_t scatterersShown{0};
    double draftScale{0.5}, viewScale{1.0};
    double simulateMs{0}, beamformMs{0}, refineMs{0}, viewMs{0}, framesPerSecond{0}, progress{0}, delaysPerSecond{0};
    bool complete{false};
    std::string failure;
};

}  // namespace beamformers::engine
