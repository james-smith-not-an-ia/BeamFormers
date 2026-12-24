// The scene: every setting of the application under a name, what the page shows of them, the scenes ready to open, and the
// view. A change says what it makes stale: the echoes, the image formed from them, or only how the image is looked at.
export module beamformers:scene;

import std;
import :math;
import :probe;
import :medium;
import :phantom;
import :transmit;
import :acquisition;
import :reference;

export namespace beamformers {

enum class Affects : std::uint8_t { echoes, image, view };

/// A setting: a slider, a switch (`toggle`), or a choice among `options`.
struct Setting {
    std::string_view key, label, group;
    double min{0}, max{1}, step{0}, initial{0};
    Affects affects{Affects::echoes};
    std::string_view unit{};
    bool log{false}, toggle{false};
    std::vector<std::string_view> options{};
    std::string_view when{};  ///< "key=1,2": shown while that choice has one of these values.
};

[[nodiscard]] inline const std::vector<Setting>& settings() {
    using enum Affects;
    static const std::vector<Setting> list{
        // Probe
        {"probe", "Geometry", "Probe", 0, 4, 1, 0, echoes, "", false, false, {"Linear", "Convex", "Ring", "Matrix", "Spiral"}},
        {"elements", "Elements", "Probe", 8, 256, 1, 96, echoes, "", false, false, {}, "probe=0,1,2,4"},
        {"side", "Elements per side", "Probe", 4, 16, 1, 12, echoes, "", false, false, {}, "probe=3"},
        {"frequency", "Centre frequency", "Probe", 1, 15, 0, 5, echoes, "MHz", true},
        {"bandwidth", "Bandwidth", "Probe", 20, 100, 1, 70, echoes, "%"},
        {"pitch", "Pitch", "Probe", 0.25, 3, 0, 1, echoes, "λ", false, false, {}, "probe=0,1,3,4"},
        {"radius", "Radius", "Probe", 10, 80, 0, 40, echoes, "mm", false, false, {}, "probe=1,2"},
        {"aberration", "Aberrating layer", "Probe", 0, 150, 1, 0, echoes, "ns"},
        // Transmit
        {"transmit", "Wave", "Transmit", 0, 2, 1, 0, echoes, "", false, false, {"Plane", "Diverging", "One element"}},
        {"transmits", "Transmits", "Transmit", 1, 32, 1, 7, echoes},
        {"angle", "Widest angle", "Transmit", 0, 30, 0, 12, echoes, "°", false, false, {}, "transmit=0"},
        {"behind", "Source behind", "Transmit", 0.1, 3, 0, 0.5, echoes, "ap.", false, false, {}, "transmit=1"},
        // Medium
        {"speed", "Sound speed", "Medium", 1000, 2000, 1, 1540, echoes, "m/s"},
        {"attenuation", "Attenuation", "Medium", 0, 2, 0, 0.5, echoes, "dB/cm/MHz"},
        {"noise", "Noise", "Medium", -100, -10, 1, -60, echoes, "dB"},
        {"width", "Width", "Medium", 10, 120, 1, 40, echoes, "mm"},
        {"depth", "Depth", "Medium", 10, 150, 1, 50, echoes, "mm"},
        {"tank", "Tank walls", "Medium", 0, 1, 1, 0, echoes, "", false, true},
        {"tankEcho", "Wall echo", "Medium", 0, 40, 1, 14, echoes, "dB", false, false, {}, "tank=1"},
        // Phantom
        {"phantom", "Phantom", "Phantom", 0, 5, 1, 2, echoes, "", false, false, {"Points", "Wires", "Cysts", "Vessel", "Heart", "Bubbles"}},
        {"density", "Scatterers", "Phantom", 200, 20000, 1, 3000, echoes, "", true, false, {}, "phantom=2,3,4,5"},
        {"contrast", "Contrast", "Phantom", 0, 30, 1, 12, echoes, "dB"},
        {"rate", "Motion", "Phantom", 0.1, 5, 0, 1, echoes, "", false, false, {}, "phantom=3,4,5"},
        {"seed", "Seed", "Phantom", 1, 99, 1, 1, echoes},
        // Obstacles
        {"obstacle", "Obstacle", "Obstacles", 0, 3, 1, 0, echoes, "", false, false, {"None", "Sphere", "Ribs", "Plate"}},
        {"obstacleX", "Across", "Obstacles", -50, 50, 0, 0, echoes, "mm", false, false, {}, "obstacle=1,2,3"},
        {"obstacleZ", "Depth", "Obstacles", 1, 120, 0, 14, echoes, "mm", false, false, {}, "obstacle=1,2,3"},
        {"obstacleSize", "Size", "Obstacles", 1, 30, 0, 6, echoes, "mm", false, false, {}, "obstacle=1,2,3"},
        {"opacity", "Opacity", "Obstacles", 0, 100, 1, 95, echoes, "%", false, false, {}, "obstacle=1,2,3"},
        {"obstacleEcho", "Surface echo", "Obstacles", -10, 30, 1, 6, echoes, "dB", false, false, {}, "obstacle=1,2,3"},
        // Echo simulator
        {"echo", "Echo simulator", "Echo simulator", 0, 1, 1, 0, echoes, "", false, true},
        {"echoX", "Across", "Echo simulator", -50, 50, 0, 0, echoes, "mm", false, false, {}, "echo=1"},
        {"echoZ", "Depth", "Echo simulator", 1, 120, 0, 15, echoes, "mm", false, false, {}, "echo=1"},
        {"echoDelay", "Delay", "Echo simulator", 0, 40, 0, 6, echoes, "µs", false, false, {}, "echo=1"},
        {"echoGain", "Gain", "Echo simulator", 0, 40, 1, 20, echoes, "dB", false, false, {}, "echo=1"},
        {"echoRepeats", "Answers", "Echo simulator", 1, 8, 1, 4, echoes, "", false, false, {}, "echo=1"},
        {"echoSpacing", "Between answers", "Echo simulator", 0.5, 20, 0, 4, echoes, "µs", false, false, {}, "echo=1"},
        // Beamformer
        {"algorithm", "Beamformer", "Beamformer", 0, 4, 1, 0, image, "", false, false, {"DAS", "DMAS", "CF", "PCF", "SLSC"}},
        {"window", "Apodization", "Beamformer", 0, 4, 1, 1, image, "", false, false, {"Boxcar", "Hann", "Hamming", "Tukey", "Blackman"}},
        {"fnumber", "F-number", "Beamformer", 0, 4, 0, 1.2, image},
        {"speedError", "Sound speed error", "Beamformer", -150, 150, 1, 0, image, "m/s"},
        {"gamma", "Coherence exponent", "Beamformer", 0.25, 4, 0, 1, image, "", false, false, {}, "algorithm=3"},
        {"lags", "Lags", "Beamformer", 1, 32, 1, 8, image, "", false, false, {}, "algorithm=4"},
        {"points", "Points in depth", "Beamformer", 96, 640, 16, 320, image, "", false, false, {}, "volume=0"},
        {"voxels", "Voxels in depth", "Beamformer", 32, 160, 8, 64, image, "", false, false, {}, "volume=1"},
        // Display
        {"range", "Dynamic range", "Display", 20, 100, 1, 60, view, "dB"},
        {"gain", "Gain", "Display", -30, 30, 1, 0, view, "dB"},
        {"tgc", "Depth gain", "Display", 0, 2, 0, 0.5, view, "dB/cm/MHz"},
        {"map", "Colours", "Display", 0, 4, 1, 0, view, "", false, false, {"Grey", "Aurora", "Ember", "Ice", "Signal"}},
        {"render", "Volume", "Display", 0, 1, 1, 0, view, "", false, false, {"Translucent", "Brightest"}, "volume=1"},
        {"cut", "Cut away", "Display", 0, 90, 1, 0, view, "%", false, false, {}, "volume=1"},
        {"wave", "Wavefronts", "Display", 0, 1, 1, 1, view, "", false, true, {}, "volume=0"},
        {"scope", "Channel data", "Display", 0, 1, 1, 1, view, "", false, true},
        {"timescale", "Time scale", "Display", 0.05, 2, 0, 1, view, "×", true},
        // Not shown as controls: the page has its own for them.
        {"volume", "Volume", "", 0, 1, 1, 0, echoes, "", false, true},
        {"play", "Play", "", 0, 1, 1, 0, view, "", false, true},
    };
    return list;
}

/// A scene ready to open: the settings that differ from the first ones.
struct Preset {
    std::string_view id, name, summary;
    std::vector<std::pair<std::string_view, double>> values;
};

[[nodiscard]] inline const std::vector<Preset>& presets() {
    static const std::vector<Preset> list{
        {"plane-waves", "Plane waves", "A linear array, seven plane waves compounded, cysts in speckle", {}},
        {"resolution", "Resolution", "Pairs of points closer and closer: what the aperture and the bandwidth separate",
         {{"phantom", 1}, {"transmits", 11}, {"angle", 16}, {"width", 30}, {"depth", 40}, {"attenuation", 0.3}, {"points", 448}}},
        {"sector", "Phased sector", "A small array at half a wavelength, diverging waves, a wide sector",
         {{"elements", 64}, {"pitch", 0.5}, {"frequency", 3}, {"transmit", 1}, {"transmits", 9}, {"behind", 0.4}, {"phantom", 0}, {"width", 70}, {"depth", 80}, {"fnumber", 0}, {"window", 0}}},
        {"convex", "Convex", "A curved array and its fan, through ribs",
         {{"probe", 1}, {"elements", 128}, {"frequency", 3.5}, {"radius", 45}, {"transmit", 1}, {"transmits", 9}, {"behind", 1}, {"width", 90}, {"depth", 90}, {"density", 6000},
          {"obstacle", 2}, {"obstacleZ", 9}, {"obstacleSize", 7}, {"fnumber", 1}}},
        {"ring", "Ring", "Elements all around the medium, each one transmits in turn",
         {{"probe", 2}, {"elements", 256}, {"frequency", 1.5}, {"radius", 30}, {"transmit", 2}, {"transmits", 32}, {"phantom", 2}, {"density", 2500}, {"attenuation", 0.1}, {"fnumber", 0.4}, {"range", 40}, {"gain", -6},
          {"wave", 1}}},
        {"shadow", "Shadow", "A stone that stops the sound: its echo, and the shadow behind it",
         {{"obstacle", 1}, {"obstacleZ", 18}, {"obstacleSize", 9}, {"obstacleX", -4}, {"density", 5000}, {"obstacleEcho", 10}}},
        {"aberration", "Aberration", "A layer that delays each element differently, and the coherence that tells",
         {{"aberration", 60}, {"phantom", 0}, {"algorithm", 2}, {"transmits", 9}}},
        {"echo", "Echo simulator", "A transponder in a tank of water: each pulse comes back four times",
         {{"echo", 1}, {"tank", 1}, {"phantom", 0}, {"speed", 1480}, {"attenuation", 0.002}, {"contrast", 0}, {"echoZ", 14}, {"echoX", 6}, {"noise", -70}}},
        {"matrix", "Matrix", "A matrix of 144 elements forms a volume from diverging waves",
         {{"volume", 1}, {"probe", 3}, {"side", 12}, {"frequency", 3}, {"transmit", 1}, {"transmits", 5}, {"behind", 0.6}, {"phantom", 0}, {"width", 30}, {"depth", 40}, {"fnumber", 0.8},
          {"attenuation", 0.3}, {"range", 40}}},
        {"spiral", "Sparse spiral", "As many elements, on a spiral: a larger aperture and no grating lobe",
         {{"volume", 1}, {"probe", 4}, {"elements", 144}, {"pitch", 1.6}, {"frequency", 3}, {"transmit", 1}, {"transmits", 5}, {"behind", 0.6}, {"phantom", 0}, {"width", 30}, {"depth", 40},
          {"fnumber", 0.8}, {"attenuation", 0.3}, {"range", 40}}},
        {"heart", "Beating volume", "A shell that beats, a volume formed again at each moment",
         {{"volume", 1}, {"play", 1}, {"probe", 3}, {"side", 10}, {"frequency", 2.5}, {"transmit", 1}, {"transmits", 3}, {"behind", 0.6}, {"phantom", 4}, {"density", 1500}, {"width", 36},
          {"depth", 44}, {"fnumber", 0.7}, {"attenuation", 0.2}, {"range", 36}, {"voxels", 48}}},
        {"bubbles", "Bubbles", "Bubbles rise in a tank, followed in the plane",
         {{"play", 1}, {"phantom", 5}, {"density", 1600}, {"transmits", 3}, {"speed", 1480}, {"attenuation", 0.002}, {"tank", 1}, {"elements", 64}, {"points", 224}, {"width", 36},
          {"depth", 44}, {"rate", 1.5}}},
    };
    return list;
}

struct Palette {
    std::string_view id, name;
    std::array<std::array<double, 3>, 5> stops;  ///< From nothing to the brightest echo.
};
inline constexpr int paletteSize = 256;

[[nodiscard]] inline const std::array<Palette, 5>& palettes() {
    static const std::array<Palette, 5> list{{
        {"grey", "Grey", {{{0, 0, 0}, {0.25, 0.25, 0.25}, {0.5, 0.5, 0.5}, {0.75, 0.75, 0.75}, {1, 1, 1}}}},
        {"aurora", "Aurora", {{{0.01, 0.01, 0.05}, {0.08, 0.16, 0.5}, {0.0, 0.55, 0.6}, {0.45, 0.9, 0.55}, {1.0, 1.0, 0.85}}}},
        {"ember", "Ember", {{{0.01, 0.0, 0.03}, {0.3, 0.04, 0.3}, {0.8, 0.2, 0.2}, {1.0, 0.6, 0.15}, {1.0, 0.98, 0.8}}}},
        {"ice", "Ice", {{{0.0, 0.01, 0.04}, {0.04, 0.12, 0.34}, {0.1, 0.4, 0.75}, {0.5, 0.8, 0.95}, {1, 1, 1}}}},
        {"signal", "Signal", {{{0.0, 0.02, 0.02}, {0.0, 0.25, 0.2}, {0.1, 0.6, 0.35}, {0.75, 0.9, 0.3}, {1.0, 1.0, 0.9}}}},
    }};
    return list;
}

/// The colours of a palette, R, G, B, A, of light and not of a screen.
[[nodiscard]] inline std::array<std::uint8_t, paletteSize * 4> paletteTable(const Palette& palette) {
    std::array<std::uint8_t, paletteSize * 4> table{};
    for (std::size_t i = 0; i < paletteSize; ++i) {
        const double at = static_cast<double>(i) / (paletteSize - 1) * 4.0;
        const auto low = std::min<std::size_t>(static_cast<std::size_t>(at), 3);
        const double part = at - static_cast<double>(low);
        for (std::size_t c = 0; c < 3; ++c) {
            const double value = palette.stops[low][c] * (1.0 - part) + palette.stops[low + 1][c] * part;
            table[i * 4 + c] = static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.0, 1.0) * 255.0));
        }
        table[i * 4 + 3] = 255;
    }
    return table;
}

/// The grid of points an image is formed at.
struct Grid {
    Vec3 origin, step;
    std::array<int, 3> size{1, 1, 1};

    [[nodiscard]] Vec3 at(int i, int j, int k) const { return {origin.x + step.x * i, origin.y + step.y * j, origin.z + step.z * k}; }
    [[nodiscard]] std::size_t points() const { return static_cast<std::size_t>(size[0]) * static_cast<std::size_t>(size[1]) * static_cast<std::size_t>(size[2]); }
    [[nodiscard]] GpuGrid gpu() const {
        return {{static_cast<float>(origin.x), static_cast<float>(origin.y), static_cast<float>(origin.z), 0},
                {static_cast<float>(step.x), static_cast<float>(step.y), static_cast<float>(step.z), 0},
                {size[0], size[1], size[2], 0}};
    }
};

class Scene {
   public:
    Scene() {
        for (const auto& setting : settings()) values.emplace(setting.key, setting.initial);
        rebuild();
    }

    // ---------------------------------------------------------------- settings

    [[nodiscard]] double get(std::string_view key) const {
        const auto found = values.find(key);
        return found == values.end() ? 0.0 : found->second;
    }
    [[nodiscard]] bool is(std::string_view key) const { return get(key) > 0.5; }
    [[nodiscard]] int choice(std::string_view key) const { return static_cast<int>(std::lround(get(key))); }

    /// False: no such setting. The value is brought into its range.
    bool set(std::string_view key, double value) {
        const auto setting = std::ranges::find(settings(), key, &Setting::key);
        const auto found = values.find(key);
        if (setting == settings().end() || found == values.end() || !std::isfinite(value)) return false;
        value = std::clamp(value, setting->min, setting->max);
        if (setting->step >= 1.0 || setting->toggle) value = std::round(value);
        if (value == found->second) return true;
        found->second = value;
        touch(setting->affects);
        if (key == "volume" || key == "probe" || key == "width" || key == "depth" || key == "radius") home();
        return true;
    }

    bool open(std::string_view id) {
        const auto preset = std::ranges::find(presets(), id, &Preset::id);
        if (preset == presets().end()) return false;
        for (const auto& setting : settings()) values[setting.key] = setting.initial;
        for (const auto& [key, value] : preset->values) values[key] = value;
        opened = preset->id;
        time = 0.0;
        home();
        touch(Affects::echoes);
        return true;
    }

    [[nodiscard]] std::uint64_t echoesRevision() const { return revisions[0]; }
    [[nodiscard]] std::uint64_t imageRevision() const { return revisions[1]; }
    [[nodiscard]] std::uint64_t viewRevision() const { return revisions[2]; }

    [[nodiscard]] bool volume() const { return is("volume"); }
    [[nodiscard]] bool playing() const { return is("play") && moves(static_cast<PhantomKind>(choice("phantom"))); }
    [[nodiscard]] double now() const { return time; }
    /// The time of the scene goes on. True when what echoes has moved.
    bool advance(double seconds) {
        if (!playing()) return false;
        time += seconds * get("timescale");
        return true;
    }

    // ---------------------------------------------------------------- what is acquired

    /// Everything but the scatterers, made again when a setting of the echoes changed.
    [[nodiscard]] const Acquisition& acquisition() {
        if (built != revisions[0]) rebuild();
        return base;
    }
    [[nodiscard]] const Region& region() {
        static_cast<void>(acquisition());
        return imaged;
    }
    /// What echoes at the time of the scene.
    [[nodiscard]] std::vector<Scatterer> scatterers() {
        const auto& a = acquisition();
        const ObstacleSpec obstacle = obstacleSpec();
        const TankSpec tank{is("tank"), get("tankEcho")};
        return everything(phantomSpec(), a.obstacles, obstacle, tank, echoSpec(), imaged, volume(), 0.5 * a.wavelength(), time);
    }

    [[nodiscard]] BeamSpec beam() {
        const auto& a = acquisition();
        return {allowed(static_cast<Algorithm>(choice("algorithm")), a.probe), static_cast<Window>(choice("window")), get("fnumber"), a.medium.soundSpeed + get("speedError"), get("gamma"),
                choice("lags")};
    }

    /// The grid of the image at `scale` of its full resolution.
    [[nodiscard]] Grid grid(double scale) {
        const Region& r = region();
        const Vec3 size = r.size();
        const int deep = std::max(8, static_cast<int>(std::lround((volume() ? get("voxels") : get("points")) * scale)));
        const double step = size.z / deep;
        const int across = std::clamp(static_cast<int>(std::lround(size.x / step)), 8, volume() ? 192 : 1024);
        Grid made;
        made.size = {across, volume() ? across : 1, deep};
        made.step = {size.x / across, volume() ? size.y / across : 1.0, step};
        made.origin = {r.low.x + 0.5 * made.step.x, volume() ? r.low.y + 0.5 * made.step.y : 0.0, r.low.z + 0.5 * made.step.z};
        return made;
    }

    // ---------------------------------------------------------------- the view

    void resize(std::uint32_t width, std::uint32_t height, double ratio) {
        if (width == windowWidth && height == windowHeight && ratio == pixelRatio) return;
        windowWidth = width;
        windowHeight = height;
        pixelRatio = ratio;
        touch(Affects::view);
    }
    /// What the panels of the page leave free, in pixels from each side.
    void insets(double left, double top, double right, double bottom) {
        const std::array next{left, top, right, bottom};
        if (next == margins) return;
        margins = next;
        touch(Affects::view);
    }
    void home() {
        panX = panZ = 0.0;
        zoomed = 1.0;
        yaw = 0.6;
        pitch = 0.38;
        touch(Affects::view);
    }

    /// A drag of the first button moves the plane or turns the volume; of another one, moves what can be: an obstacle, the
    /// echo simulator, else the view.
    void drag(double dx, double dy, int button) {
        if (dx == 0.0 && dy == 0.0) return;
        if (button != 1 && !volume() && (choice("obstacle") != 0 || is("echo"))) {
            const double scale = metresPerPixel() * 1000.0;
            const bool obstacle = choice("obstacle") != 0;
            set(obstacle ? "obstacleX" : "echoX", get(obstacle ? "obstacleX" : "echoX") + dx * scale);
            set(obstacle ? "obstacleZ" : "echoZ", get(obstacle ? "obstacleZ" : "echoZ") + dy * scale);
            return;
        }
        if (volume() && button == 1) {
            yaw -= dx * 0.006;
            pitch = std::clamp(pitch + dy * 0.006, -1.45, 1.45);
        } else {
            const double scale = volume() ? distance() * 2.0 * tangent / static_cast<double>(std::max(windowHeight, 1U)) : metresPerPixel();
            panX -= dx * scale;
            panZ -= dy * scale;
        }
        touch(Affects::view);
    }
    /// A step of the wheel, about the pointer in the plane.
    void zoom(double x, double y, double steps) {
        const double factor = std::exp(0.2 * steps), next = std::clamp(zoomed * factor, 0.2, 40.0);
        if (!volume()) {
            const auto [cx, cy] = focus();
            const double before = metresPerPixel(), after = before * zoomed / next;
            panX += (x - cx) * (before - after);
            panZ += (y - cy) * (before - after);
        }
        zoomed = next;
        touch(Affects::view);
    }

    /// Metres of the plane under a pixel of the window.
    [[nodiscard]] double metresPerPixel() {
        const Vec3 size = region().size();
        const double freeWidth = std::max(64.0, windowWidth - margins[0] - margins[2]), freeHeight = std::max(64.0, windowHeight - margins[1] - margins[3]);
        return std::max(size.x / freeWidth, size.z / freeHeight) * 1.1 / zoomed;
    }
    /// The middle of what the panels leave free, in pixels.
    [[nodiscard]] std::pair<double, double> focus() const {
        return {0.5 * (margins[0] + windowWidth - margins[2]), 0.5 * (margins[1] + windowHeight - margins[3])};
    }
    /// The point of the plane under a pixel of the window, in metres.
    [[nodiscard]] std::pair<double, double> pointAt(double x, double y) {
        const Vec3 middle = region().centre();
        const auto [cx, cy] = focus();
        const double scale = metresPerPixel();
        return {middle.x + panX + (x - cx) * scale, middle.z + panZ + (y - cy) * scale};
    }

    // ---------------------------------------------------------------- for the shaders

    /// The block of a frame. `drawn` is the size of the image the view is drawn at, which may be smaller than the window.
    [[nodiscard]] GpuFrame frame(const Grid& draft, const Grid& refined, int eventsUsed, int scatterers, int refinedSlabs, std::uint32_t drawnWidth, std::uint32_t drawnHeight,
                                 double seconds, float heldPeak) {
        const auto& a = acquisition();
        const BeamSpec spec = beam();
        GpuFrame f{};
        const auto put = [](float* to, double x, double y, double z, double w) {
            to[0] = static_cast<float>(x), to[1] = static_cast<float>(y), to[2] = static_cast<float>(z), to[3] = static_cast<float>(w);
        };
        put(f.medium, a.medium.soundSpeed, a.medium.nepers(a.pulse.frequency), fromDecibels(a.medium.noise) / referenceDepth, time);
        put(f.pulse, a.pulse.frequency, a.pulse.sigma, a.sampling.rate, a.sampling.start);
        f.counts[0] = static_cast<std::int32_t>(a.probe.elements.size());
        f.counts[1] = static_cast<std::int32_t>(a.events.size());
        f.counts[2] = a.sampling.samples;
        f.counts[3] = scatterers;
        f.layout[0] = static_cast<std::int32_t>(a.obstacles.size());
        f.layout[1] = eventsUsed;
        f.layout[2] = std::max(a.probe.columns, 1);
        f.layout[3] = static_cast<std::int32_t>(std::lround(time * 977.0)) + choice("seed");
        put(f.probe, a.probe.centre.x, a.probe.centre.y, a.probe.centre.z, a.probe.width);
        put(f.beam, spec.soundSpeed, 2.0 * spec.fNumber, spec.gamma, spec.lags);
        put(f.transmit, a.events.empty() ? 1.0e-3 : a.events.front().reference, a.probe.aperture, 0, 0);
        f.grids[0] = draft.gpu();
        f.grids[1] = refined.gpu();
        for (std::size_t e = 0; e < a.events.size(); ++e) put(f.events[e], a.events[e].a.x, a.events[e].a.y, a.events[e].a.z, a.events[e].r0);
        for (std::size_t i = 0; i < a.obstacles.size(); ++i) {
            const auto& o = a.obstacles[i];
            put(f.obstacles[i * 2], o.centre.x, o.centre.y, o.centre.z, o.box ? 1.0 : 0.0);
            put(f.obstacles[i * 2 + 1], o.half.x, o.half.y, o.half.z, o.opacity);
        }
        put(f.view, volume() ? 1.0 : 0.0, get("range"), get("gain"), refinedSlabs);

        const double drawnScale = windowWidth > 0 ? static_cast<double>(drawnWidth) / windowWidth : 1.0;
        const auto [cornerX, cornerZ] = pointAt(0.0, 0.0);
        put(f.plane, cornerX, cornerZ, metresPerPixel(), drawnScale);
        // The volume is seen from an eye that turns around its middle; the depth goes down the screen.
        const Vec3 middle = imaged.centre();
        const Vec3 away{std::cos(pitch) * std::sin(yaw), -std::cos(pitch) * std::cos(yaw), -std::sin(pitch)};
        const Vec3 forward = away * -1.0, right = normalized(cross(forward, Vec3{0, 0, -1})), up = cross(right, forward);
        const Vec3 target = middle + right * panX - up * panZ;
        const Vec3 eye = target + away * distance();
        put(f.eye, eye.x, eye.y, eye.z, tangent);
        put(f.right, right.x, right.y, right.z, 0);
        put(f.up, up.x, up.y, up.z, 0);
        put(f.forward, forward.x, forward.y, forward.z, 0);
        put(f.size, drawnWidth, drawnHeight, seconds, get("cut") / 100.0);
        std::ranges::copy(scopeBox, f.scope);
        // The wavefront of each transmit in turn crosses the medium in a few seconds.
        const double period = 2.4, turn = seconds / period;
        const auto shown = static_cast<std::int32_t>(static_cast<std::int64_t>(turn) % std::max<std::int64_t>(1, static_cast<std::int64_t>(a.events.size())));
        const double span = static_cast<double>(a.sampling.samples) / a.sampling.rate * 0.55;
        f.show[0] = shown;
        f.show[1] = (is("wave") && !volume() ? 1 : 0) | (is("scope") ? 2 : 0) | (a.probe.surrounds ? 4 : 0);
        f.show[2] = choice("render");
        f.show[3] = static_cast<std::int32_t>(std::clamp(static_cast<double>(std::max({refined.size[0], refined.size[1], refined.size[2]})) * 1.6, 48.0, 320.0));
        const auto [cx, cy] = focus();
        put(f.lowest, heldPeak, a.sampling.start + (turn - std::floor(turn)) * span, cx, cy);
        // The gain that makes up for the loss of the way there and back, in decibels per metre of depth.
        put(f.window, windowWidth, windowHeight, pixelRatio, a.probe.surrounds ? 0.0 : get("tgc") * 2.0 * 100.0 * a.pulse.frequency * 1.0e-6);
        return f;
    }

    /// Where the page shows the channel data, in pixels of the window; nowhere when the width is 0.
    void scope(float x, float y, float width, float height) {
        const std::array next{x, y, width, height};
        if (next == scopeBox) return;
        scopeBox = next;
        touch(Affects::view);
    }
    /// True while the image changes although nothing is touched: a wavefront crosses it.
    [[nodiscard]] bool animated() const { return is("wave") && !volume(); }

    // ---------------------------------------------------------------- for the page

    [[nodiscard]] std::string describe() const {
        std::string out = std::format(R"({{"scene":"{}","values":{{)", opened);
        bool first = true;
        for (const auto& setting : settings()) {
            out += std::format(R"({}"{}":{})", first ? "" : ",", setting.key, get(setting.key));
            first = false;
        }
        return out + "}}";
    }

    [[nodiscard]] std::string_view openedScene() const { return opened; }

   private:
    void touch(Affects affects) {
        for (auto level = static_cast<std::size_t>(affects); level < revisions.size(); ++level) ++revisions[level];
    }

    [[nodiscard]] PhantomSpec phantomSpec() const {
        return {static_cast<PhantomKind>(choice("phantom")), choice("density"), get("contrast"), get("rate"), static_cast<std::uint64_t>(choice("seed"))};
    }
    [[nodiscard]] ObstacleSpec obstacleSpec() const {
        return {static_cast<ObstacleKind>(choice("obstacle")), get("obstacleX") * 1.0e-3, get("obstacleZ") * 1.0e-3, get("obstacleSize") * 1.0e-3, get("opacity") / 100.0, get("obstacleEcho")};
    }
    [[nodiscard]] EchoSpec echoSpec() const {
        return {is("echo"), get("echoX") * 1.0e-3, get("echoZ") * 1.0e-3, get("echoDelay") * 1.0e-6, get("echoGain"), choice("echoRepeats"), get("echoSpacing") * 1.0e-6, 6.0};
    }

    [[nodiscard]] double distance() {
        const Vec3 size = region().size();
        return 0.5 * length(size) / tangent * 1.25 / zoomed;
    }

    void rebuild() {
        built = revisions[0];
        const auto kind = static_cast<ProbeKind>(choice("probe"));
        base.medium = {get("speed"), get("attenuation"), get("noise")};
        const ProbeSpec probe{kind, kind == ProbeKind::matrix ? choice("side") : choice("elements"), get("frequency") * 1.0e6, get("bandwidth") / 100.0, get("pitch"), get("radius") * 1.0e-3, 0.9};
        base.probe = build(probe, base.medium.soundSpeed);
        base.pulse = Pulse::of(probe.frequency, probe.bandwidth);

        // What is imaged: under the probe, or inside the ring.
        const double width = get("width") * 1.0e-3, depth = get("depth") * 1.0e-3;
        if (base.probe.surrounds) {
            const double half = 0.94 * probe.radius;
            imaged = {{-half, 0, probe.radius - half}, {half, 0, probe.radius + half}};
        } else {
            const double near = std::min(0.002, 0.1 * depth);
            imaged = {{-0.5 * width, 0, near}, {0.5 * width, 0, depth}};
        }
        if (volume()) {
            imaged.low.y = imaged.low.x;
            imaged.high.y = imaged.high.x;
        }

        const TransmitSpec transmit{static_cast<TransmitKind>(choice("transmit")), choice("transmits"), get("angle") * pi / 180.0, get("behind")};
        base.events = sequence(transmit, base.probe);
        const EchoSpec echo = echoSpec();
        const double later = echo.present ? echo.delay + echo.spacing * echo.repeats : 0.0;
        base.sampling = plan(base.probe, base.events, imaged, base.medium, base.pulse, later);
        // The memory of the echoes is bounded: the last transmits of a sequence too long for it are left out.
        constexpr std::size_t most = 12'000'000;
        const std::size_t each = base.probe.elements.size() * static_cast<std::size_t>(base.sampling.samples);
        if (base.events.size() * each > most) base.events.resize(std::max<std::size_t>(1, most / each));

        base.obstacles = obstaclesOf(obstacleSpec(), imaged);

        // The aberrating layer: delays that vary slowly along the probe, of the deviation asked for.
        base.delays.clear();
        if (const double deviation = get("aberration") * 1.0e-9; deviation > 0.0) {
            Random random(static_cast<std::uint64_t>(choice("seed")) + 4242);
            std::vector<double> rough(base.probe.elements.size() + 8);
            for (auto& value : rough) value = random.normal();
            double sum = 0.0;
            for (std::size_t i = 0; i < base.probe.elements.size(); ++i) {
                double mean = 0.0;
                for (std::size_t k = 0; k < 8; ++k) mean += rough[i + k];
                base.delays.push_back(mean);
                sum += mean * mean;
            }
            const double measured = std::sqrt(sum / static_cast<double>(base.delays.size()));
            for (auto& delay : base.delays) delay *= deviation / std::max(measured, 1.0e-12);
        }
    }

    std::map<std::string_view, double> values;
    std::array<std::uint64_t, 3> revisions{1, 1, 1};
    std::uint64_t built{0};
    std::string_view opened{"plane-waves"};
    Acquisition base;
    Region imaged;
    double time{0};

    std::uint32_t windowWidth{0}, windowHeight{0};
    double pixelRatio{1};
    std::array<double, 4> margins{0, 0, 0, 0};
    std::array<float, 4> scopeBox{0, 0, 0, 0};
    double panX{0}, panZ{0}, zoomed{1}, yaw{0.6}, pitch{0.38};
    static constexpr double tangent = 0.32;  ///< Of half the field of view of the volume.
};

/// What the page builds its controls from, as JSON.
[[nodiscard]] inline std::string describeCatalog() {
    std::string out = R"({"settings":[)";
    for (const auto& setting : settings()) {
        if (&setting != &settings().front()) out += ',';
        out += std::format(R"({{"key":"{}","label":"{}","group":"{}","min":{},"max":{},"step":{},"initial":{},"unit":"{}","log":{},"toggle":{},"affects":{},"when":"{}","options":[)",
                           setting.key, setting.label, setting.group, setting.min, setting.max, setting.step, setting.initial, setting.unit, setting.log, setting.toggle,
                           static_cast<int>(setting.affects), setting.when);
        for (std::size_t i = 0; i < setting.options.size(); ++i) out += std::format(R"({}"{}")", i == 0 ? "" : ",", setting.options[i]);
        out += "]}";
    }
    out += R"(],"scenes":[)";
    for (const auto& preset : presets()) {
        if (&preset != &presets().front()) out += ',';
        double volume = 0, play = 0;
        for (const auto& [key, value] : preset.values) {
            if (key == "volume") volume = value;
            if (key == "play") play = value;
        }
        out += std::format(R"({{"id":"{}","name":"{}","summary":"{}","volume":{},"play":{}}})", preset.id, preset.name, preset.summary, volume > 0.5, play > 0.5);
    }
    out += R"(],"palettes":[)";
    for (const auto& palette : palettes()) {
        if (&palette != &palettes().front()) out += ',';
        out += std::format(R"({{"id":"{}","name":"{}","colours":[)", palette.id, palette.name);
        for (std::size_t i = 0; i < palette.stops.size(); ++i) {
            // As a screen shows them: the table is of light.
            const auto shown = [&](std::size_t c) { return static_cast<int>(std::lround(std::pow(palette.stops[i][c], 1.0 / 2.2) * 255.0)); };
            out += std::format(R"-({}"rgb({},{},{})")-", i == 0 ? "" : ",", shown(0), shown(1), shown(2));
        }
        out += "]}";
    }
    return out + "]}";
}

}  // namespace beamformers
