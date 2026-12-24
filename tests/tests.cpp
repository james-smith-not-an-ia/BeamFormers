// The tests of the core: what the reference computes against what acoustics says. No framework: a failed check is printed
// with its line, and the program returns how many failed.
import std;
import beamformers;

using namespace beamformers;

namespace {

int failures = 0, checks = 0;

void check(bool held, std::string_view what, std::source_location where = std::source_location::current()) {
    ++checks;
    if (held) return;
    ++failures;
    std::println("FAILED line {}: {}", where.line(), what);
}
void near(double value, double wanted, double tolerance, std::string_view what, std::source_location where = std::source_location::current()) {
    check(std::abs(value - wanted) <= tolerance, std::format("{}: {} is not {} within {}", what, value, wanted, tolerance), where);
}

/// A linear array in water without loss nor noise, one plane wave: the simplest acquisition.
Acquisition simple(int elements = 64, double pitch = 1.0) {
    Acquisition a;
    a.medium = {1500.0, 0.0, -300.0};
    const ProbeSpec spec{ProbeKind::linear, elements, 5.0e6, 0.7, pitch, 0.04, 0.9};
    a.probe = build(spec, a.medium.soundSpeed);
    a.pulse = Pulse::of(spec.frequency, spec.bandwidth);
    a.events = sequence({TransmitKind::plane, 1, 0.0, 0.5}, a.probe);
    return a;
}
void listen(Acquisition& a, const Region& region, double later = 0.0) { a.sampling = plan(a.probe, a.events, region, a.medium, a.pulse, later); }

const Region plane{{-0.02, 0, 0.002}, {0.02, 0, 0.05}};

/// The brightest point of the image along a line, and its width at half the height.
struct Peak {
    double at{0}, value{0}, width{0};
};
Peak along(const Acquisition& a, const Channels& channels, const BeamSpec& spec, Vec3 from, Vec3 to, int steps = 400) {
    std::vector<double> line;
    for (int i = 0; i <= steps; ++i) line.push_back(beamform(a, channels, spec, from + (to - from) * (static_cast<double>(i) / steps), channels.events));
    const auto top = std::ranges::max_element(line);
    const auto index = top - line.begin();
    auto low = index, high = index;
    while (low > 0 && line[static_cast<std::size_t>(low)] > 0.5 * *top) --low;
    while (high < steps && line[static_cast<std::size_t>(high)] > 0.5 * *top) ++high;
    const double unit = length(to - from) / steps;
    // The crossings of half the height, between two points.
    const auto crossing = [&](std::ptrdiff_t outside, std::ptrdiff_t inside) {
        const double a0 = line[static_cast<std::size_t>(outside)], a1 = line[static_cast<std::size_t>(inside)];
        return static_cast<double>(outside) + static_cast<double>(inside - outside) * (0.5 * *top - a0) / (a1 - a0);
    };
    return {static_cast<double>(index) * unit, *top, (crossing(high, high - 1) - crossing(low, low + 1)) * unit};
}

void probes() {
    const double c = 1540.0, wavelength = c / 5.0e6;
    const auto linear = build({ProbeKind::linear, 64, 5.0e6, 0.7, 1.0, 0.04, 0.9}, c);
    check(linear.elements.size() == 64, "a linear probe has its elements");
    near(linear.elements[1].position.x - linear.elements[0].position.x, wavelength, 1e-12, "the pitch of a linear probe");
    near(linear.elements.front().position.x + linear.elements.back().position.x, 0.0, 1e-12, "a linear probe is centred");
    near(linear.aperture, 63 * wavelength, 1e-12, "the aperture of a linear probe");

    const auto convex = build({ProbeKind::convex, 96, 3.5e6, 0.7, 1.0, 0.045, 0.9}, c);
    for (const auto& element : convex.elements) {
        near(length(element.position - Vec3{0, 0, -0.045}), 0.045, 1e-12, "a convex element is on its arc");
        near(length(element.normal), 1.0, 1e-12, "a normal has length one");
    }
    const auto ring = build({ProbeKind::ring, 128, 2.0e6, 0.7, 1.0, 0.03, 0.9}, c);
    check(ring.surrounds, "a ring surrounds the medium");
    for (const auto& element : ring.elements) near(dot(normalized(ring.centre - element.position), element.normal), 1.0, 1e-12, "a ring element looks at the centre");

    const auto matrix = build({ProbeKind::matrix, 12, 3.0e6, 0.7, 1.0, 0.04, 0.9}, c);
    check(matrix.elements.size() == 144 && matrix.columns == 12 && matrix.planar, "a matrix is a square of elements");
    const auto spiral = build({ProbeKind::spiral, 144, 3.0e6, 0.7, 1.6, 0.04, 0.9}, c);
    double closest = 1.0;
    for (std::size_t i = 0; i < spiral.elements.size(); ++i)
        for (std::size_t j = i + 1; j < spiral.elements.size(); ++j) closest = std::min(closest, length(spiral.elements[i].position - spiral.elements[j].position));
    check(closest > 0.6 * 1.6 * c / 3.0e6, "the elements of a spiral keep apart");
    check(build({ProbeKind::linear, 100000, 5.0e6, 0.7, 1.0, 0.04, 0.9}, c).elements.size() == maxElements, "a probe has no more elements than the engine takes");
}

void pulses() {
    const auto pulse = Pulse::of(5.0e6, 0.7);
    // The spectrum of the envelope, by its Fourier sum, is half its peak at half the bandwidth.
    const auto spectrum = [&](double frequency) {
        Complex sum{};
        for (int n = -2000; n <= 2000; ++n) {
            const double t = n * 1.0e-9;
            sum += pulse.envelope(t) * std::polar(1.0, -2.0 * pi * frequency * t);
        }
        return std::abs(sum);
    };
    near(spectrum(0.35 * 5.0e6) / spectrum(0.0), 0.5, 0.005, "the bandwidth of the pulse at -6 dB");
    check(pulse.envelope(pulse.reach() * 1.01) == 0.0 && pulse.envelope(0.0) == 1.0, "the envelope of the pulse");
    const Medium tissue{1540.0, 0.5, -60.0};
    near(decibels(tissue.remains(0.04, 5.0e6)), -10.0, 1e-9, "0.5 dB/cm/MHz over 4 cm at 5 MHz");
}

void transmits() {
    const auto a = simple();
    const auto planes = sequence({TransmitKind::plane, 7, 0.2, 0.5}, a.probe);
    check(planes.size() == 7 && planes[0].a == Vec3{0, 0, 1}, "the first plane wave goes straight");
    near(std::asin(std::abs(planes.back().a.x)), 0.2, 1e-12, "the last plane wave is the most tilted");
    near(path(planes[0], a.probe.centre, {0.004, 0, 0.03}), 0.03, 1e-15, "a straight plane wave reaches a depth after that depth");

    const auto diverging = sequence({TransmitKind::diverging, 5, 0.2, 0.5}, a.probe);
    for (const auto& event : diverging) {
        near(path(event, a.probe.centre, a.probe.centre), 0.0, 1e-15, "a diverging wave passes the centre at time zero");
        check(event.a.z < 0.0, "a diverging wave starts behind the probe");
    }
    const auto alone = sequence({TransmitKind::synthetic, 1000, 0.2, 0.5}, a.probe);
    check(alone.size() == maxEvents, "no more transmits than the engine takes");
    const auto ring = build({ProbeKind::ring, 64, 2.0e6, 0.7, 1.0, 0.03, 0.9}, 1500.0);
    check(allowed(TransmitKind::plane, ring) == TransmitKind::synthetic, "a ring transmits one element at a time");
    for (const auto& event : sequence({TransmitKind::plane, 16, 0.2, 0.5}, ring)) near(length(event.a - ring.centre), 0.03, 1e-12, "a transmit of a ring is one of its elements");
}

void echoes() {
    auto a = simple(1);
    a.probe.elements[0].position = {0, 0, 0};
    listen(a, plane);
    const double depth = 0.03;
    a.scatterers = {{{0, 0, depth}, 1.0}};
    const auto channels = simulate(a);
    const auto samples = channels.of(0, 0);
    const auto top = std::ranges::max_element(samples, {}, [](const Complex& x) { return std::abs(x); });
    const double when = a.sampling.start + static_cast<double>(top - samples.begin()) / a.sampling.rate;
    near(when, 2.0 * depth / a.medium.soundSpeed, 0.5 / a.sampling.rate, "an echo comes back after the way there and back");
    near(std::abs(*top), 1.0 / depth, 0.03 / depth, "an echo spreads as the inverse of the distance");

    // The same with losses: 0.5 dB/cm/MHz over 6 cm at 5 MHz is 15 dB.
    a.medium.attenuation = 0.5;
    const auto lossy = simulate(a);
    near(decibels(std::abs(*std::ranges::max_element(lossy.of(0, 0), {}, [](const Complex& x) { return std::abs(x); })) / std::abs(*top)), -15.0, 0.05, "the loss of an echo");
}

void images() {
    const Vec3 target{0.003, 0, 0.025};
    struct Case {
        std::string_view name;
        ProbeSpec probe;
        TransmitSpec transmit;
        Vec3 target;
    };
    const std::array cases{
        Case{"linear, plane waves", {ProbeKind::linear, 64, 5.0e6, 0.7, 1.0, 0.04, 0.9}, {TransmitKind::plane, 5, 0.2, 0.5}, target},
        Case{"linear, diverging waves", {ProbeKind::linear, 64, 5.0e6, 0.7, 0.5, 0.04, 0.9}, {TransmitKind::diverging, 5, 0.2, 0.5}, target},
        Case{"linear, one element at a time", {ProbeKind::linear, 48, 5.0e6, 0.7, 1.0, 0.04, 0.9}, {TransmitKind::synthetic, 12, 0.2, 0.5}, target},
        Case{"convex", {ProbeKind::convex, 64, 3.5e6, 0.7, 1.0, 0.04, 0.9}, {TransmitKind::diverging, 5, 0.2, 1.0}, {-0.006, 0, 0.03}},
        Case{"ring", {ProbeKind::ring, 64, 2.0e6, 0.7, 1.0, 0.03, 0.9}, {TransmitKind::synthetic, 16, 0.2, 0.5}, {0.004, 0, 0.036}},
        Case{"matrix", {ProbeKind::matrix, 8, 3.0e6, 0.7, 1.0, 0.04, 0.9}, {TransmitKind::diverging, 3, 0.2, 0.6}, {0.002, -0.003, 0.02}},
        Case{"spiral", {ProbeKind::spiral, 64, 3.0e6, 0.7, 1.5, 0.04, 0.9}, {TransmitKind::plane, 3, 0.1, 0.6}, {-0.002, 0.003, 0.02}},
    };
    for (const auto& c : cases) {
        Acquisition a;
        a.medium = {1500.0, 0.0, -300.0};
        a.probe = build(c.probe, a.medium.soundSpeed);
        a.pulse = Pulse::of(c.probe.frequency, c.probe.bandwidth);
        a.events = sequence(c.transmit, a.probe);
        const Region region = a.probe.surrounds ? Region{{-0.025, 0, 0.005}, {0.025, 0, 0.055}} : Region{{-0.02, -0.02, 0.002}, {0.02, 0.02, 0.05}};
        listen(a, region);
        a.scatterers = {{c.target, 1.0}};
        const auto channels = simulate(a);
        const BeamSpec spec{Algorithm::das, Window::boxcar, 0.0, a.medium.soundSpeed, 1.0, 4};
        // The brightest point of a small box around the target is the target.
        const double wavelength = a.wavelength(), step = wavelength / 4.0;
        double best = 0.0;
        Vec3 found;
        for (int k = -8; k <= 8; ++k)
            for (int j = (a.probe.planar ? -8 : 0); j <= (a.probe.planar ? 8 : 0); ++j)
                for (int i = -8; i <= 8; ++i) {
                    const Vec3 p = c.target + Vec3{i * step, j * step, k * step};
                    if (const double value = beamform(a, channels, spec, p, channels.events); value > best) best = value, found = p;
                }
        check(length(found - c.target) <= step * 1.01, std::format("{}: the image of a point is at the point ({} wavelengths away)", c.name, length(found - c.target) / wavelength));
        // Away from it, there is far less.
        const Vec3 elsewhere = a.probe.surrounds ? Vec3{-0.012, 0, 0.022} : Vec3{-c.target.x * 2.0 - 0.004, c.target.y, c.target.z + 0.008};
        check(beamform(a, channels, spec, elsewhere, channels.events) < 0.12 * best, std::format("{}: the image is dark away from the point", c.name));
    }
}

void resolution() {
    auto a = simple(64);
    listen(a, plane);
    const double depth = 0.03;
    a.scatterers = {{{0, 0, depth}, 1.0}};
    const auto channels = simulate(a);
    const BeamSpec spec{Algorithm::das, Window::boxcar, 0.0, a.medium.soundSpeed, 1.0, 4};
    // Across: the aperture focuses on receive only, and a uniform aperture of width D resolves 1.206 λ z / D at half the height.
    const double aperture = a.probe.aperture + a.wavelength();
    const auto across = along(a, channels, spec, {-0.003, 0, depth}, {0.003, 0, depth}, 600);
    near(across.width, 1.206 * a.wavelength() * depth / aperture, 0.12 * 1.206 * a.wavelength() * depth / aperture, "the resolution across");
    // In depth: the envelope of the pulse, heard after a way there and back.
    const auto down = along(a, channels, spec, {0, 0, depth - 0.002}, {0, 0, depth + 0.002}, 800);
    const double expected = 2.0 * std::sqrt(2.0 * std::numbers::ln2) * a.pulse.sigma * a.medium.soundSpeed / 2.0;
    near(down.width, expected, 0.1 * expected, "the resolution in depth");

    // A Hann window is wider at its peak and lower beside it.
    BeamSpec hann = spec;
    hann.window = Window::hann;
    hann.fNumber = depth / aperture;  // the whole aperture is used at this depth, weighted down to nothing at its ends
    check(along(a, channels, hann, {-0.003, 0, depth}, {0.003, 0, depth}, 600).width > across.width * 1.2, "a Hann window widens the point");

    // An f-number uses a part of the aperture only: at 2, a quarter of it here, so the point is four times as wide.
    BeamSpec narrow = spec;
    narrow.fNumber = 2.0;
    const auto limited = along(a, channels, narrow, {-0.003, 0, depth}, {0.003, 0, depth}, 600);
    near(limited.width, 1.206 * a.wavelength() * 2.0, 0.15 * 1.206 * a.wavelength() * 2.0, "the resolution at f/2");

    // An image formed with another sound speed puts the point at another depth.
    BeamSpec wrong = spec;
    wrong.soundSpeed = a.medium.soundSpeed * 1.05;
    const auto moved = along(a, channels, wrong, {0, 0, depth - 0.004}, {0, 0, depth + 0.004}, 800);
    near(depth - 0.004 + moved.at, depth * 1.05, 0.0004, "a sound speed 5 % too high puts the point 5 % too deep");
}

void coherence() {
    auto a = simple(64);
    a.events = sequence({TransmitKind::plane, 3, 0.1, 0.5}, a.probe);
    listen(a, plane);
    const Vec3 target{0, 0, 0.03};
    a.scatterers = {{target, 1.0}};
    const auto channels = simulate(a);
    BeamSpec spec{Algorithm::das, Window::boxcar, 0.0, a.medium.soundSpeed, 1.0, 8};
    // The first side lobe: past the first minimum beside the point, the brightest place.
    const double das = beamform(a, channels, spec, target, 3);
    Vec3 beside = target;
    double lobe = 0.0, last = das;
    bool past = false;
    for (double x = 0.00002; x < 0.004; x += 0.00002) {
        const double value = beamform(a, channels, spec, {x, 0, 0.03}, 3);
        past = past || value > last;
        if (past && value > lobe) lobe = value, beside = {x, 0, 0.03};
        last = value;
    }
    const double dasBeside = lobe / das;
    check(dasBeside > 0.01 && dasBeside < 0.3, std::format("a side lobe of delay and sum ({})", dasBeside));
    for (const auto algorithm : {Algorithm::dmas, Algorithm::cf, Algorithm::pcf}) {
        spec.algorithm = algorithm;
        const double peak = beamform(a, channels, spec, target, 3);
        near(peak / das, 1.0, 0.08, std::format("algorithm {} gives a point its amplitude", static_cast<int>(algorithm)));
        check(beamform(a, channels, spec, beside, 3) / peak < 0.6 * dasBeside, std::format("algorithm {} lowers the side lobes", static_cast<int>(algorithm)));
    }
    spec.algorithm = Algorithm::slsc;
    check(beamform(a, channels, spec, target, 3) > 0.95, "neighbouring elements hear a point alike");
    check(beamform(a, channels, spec, {0.008, 0, 0.012}, 3) < 0.5, "and not what comes from elsewhere");
    check(allowed(Algorithm::slsc, build({ProbeKind::spiral, 64, 3.0e6, 0.7, 1.5, 0.04, 0.9}, 1500.0)) == Algorithm::das, "a spiral has no neighbours for the short-lag coherence");

    // An aberrating layer breaks the coherence: the factor says so, where the amplitude alone does not.
    spec.algorithm = Algorithm::das;
    const double clear = beamform(a, channels, spec, target, 3);
    Random random(5);
    for (std::size_t i = 0; i < a.probe.elements.size(); ++i) a.delays.push_back(random.normal() * 60.0e-9);
    const auto aberrated = simulate(a);
    check(beamform(a, aberrated, spec, target, 3) < 0.6 * clear, "an aberrating layer of 60 ns defocuses a point at 5 MHz");
}

void obstaclesAndEchoes() {
    const std::array ball{Obstacle{false, {0, 0, 0.015}, {0.004, 0.004, 0.004}, 1.0}};
    check(clearance(ball, {0, 0, 0}, {0, 0, 0.03}) == 0.0, "a ball stops what goes through it");
    check(clearance(ball, {0.01, 0, 0}, {0.01, 0, 0.03}) == 1.0, "and not what goes beside it");
    check(clearance(ball, {0, 0, 0}, {0, 0, 0.01}) == 1.0, "nor what stops before it");
    const std::array bar{Obstacle{true, {0, 0, 0.01}, {0.003, 1.0, 0.001}, 0.75}};
    near(clearance(bar, {0, 0, 0}, {0.001, 0, 0.03}), 0.25, 1e-12, "a box lets through what its opacity leaves");
    check(clearance(bar, {0.02, 0, 0}, {0.004, 0, 0.03}) == 1.0, "a box does not stop what passes beside it");

    // A point behind a ball, right under the probe: only the elements that see it past the ball hear it.
    auto a = simple(64);
    listen(a, plane);
    a.scatterers = {{{0, 0, 0.03}, 1.0}};
    const BeamSpec spec{Algorithm::das, Window::boxcar, 0.0, a.medium.soundSpeed, 1.0, 4};
    const double open = beamform(a, simulate(a), spec, {0, 0, 0.03}, 1);
    a.obstacles.assign(ball.begin(), ball.end());
    check(beamform(a, simulate(a), spec, {0, 0, 0.03}, 1) == 0.0, "a point in the shadow of a ball is not lit");

    // An echo simulator: its answer comes `delay` later, so the image shows it deeper by half the way sound goes meanwhile.
    a.obstacles.clear();
    a.scatterers.clear();
    const EchoSpec echo{true, 0.0, 0.02, 8.0e-6, 0.0, 2, 4.0e-6, 6.0};
    answer(a.scatterers, echo);
    check(a.scatterers.size() == 2, "an echo simulator answers as many times as asked");
    listen(a, plane, 20.0e-6);
    const auto channels = simulate(a);
    const auto seen = along(a, channels, spec, {0, 0, 0.02}, {0, 0, 0.032}, 1200);
    near(0.02 + seen.at, 0.02 + 0.5 * a.medium.soundSpeed * 8.0e-6, 0.0001, "the answer of an echo simulator is seen deeper");
    check(open > 0.0, "a point in the open is lit");

    // The surface of an obstacle echoes, the walls of a tank too, and nothing is outside what the engine takes.
    const Region volume{{-0.02, -0.02, 0.002}, {0.02, 0.02, 0.05}};
    for (const bool solid : {false, true}) {
        const ObstacleSpec obstacle{ObstacleKind::ribs, 0, 0.01, 0.006, 0.9, 6.0};
        const auto made = obstaclesOf(obstacle, solid ? volume : plane);
        check(made.size() == 3, "ribs are three bars");
        const auto all = everything({PhantomKind::points, 3000, 12.0, 1.0, 1}, made, obstacle, {true, 14.0}, echo, solid ? volume : plane, solid, 0.00015, 0.0);
        check(all.size() > 200 && all.size() <= maxScatterers, std::format("a scene echoes from {} points", all.size()));
        for (const auto& scatterer : all) check(std::isfinite(scatterer.position.x + scatterer.position.y + scatterer.position.z + scatterer.amplitude), "a scatterer is somewhere");
    }
}

void phantoms() {
    for (int kind = 0; kind <= 5; ++kind) {
        const PhantomSpec spec{static_cast<PhantomKind>(kind), 2000, 12.0, 1.0, 3};
        const auto first = scatter(spec, plane, false, 0.0), again = scatter(spec, plane, false, 0.0), later = scatter(spec, plane, false, 0.31);
        check(!first.empty(), "a phantom is made of scatterers");
        check(std::ranges::equal(first, again, [](const Scatterer& l, const Scatterer& r) { return l.position == r.position && l.amplitude == r.amplitude; }), "a phantom is the same at each run");
        const bool moved = first.size() != later.size() || !std::ranges::equal(first, later, [](const Scatterer& l, const Scatterer& r) { return l.position == r.position; });
        check(moved == moves(spec.kind), std::format("phantom {} moves, or not, as it says", kind));
        for (const auto& scatterer : first) check(std::abs(scatterer.position.y) == 0.0, "the phantom of a plane is in the plane");
    }
}

void scenes() {
    Scene scene;
    check(!scene.set("no such thing", 1.0), "an unknown setting is refused");
    check(scene.set("elements", 1.0e9) && scene.get("elements") == 256.0, "a setting is brought into its range");
    const auto echoesBefore = scene.echoesRevision(), imageBefore = scene.imageRevision();
    scene.set("range", 45.0);
    check(scene.echoesRevision() == echoesBefore && scene.imageRevision() == imageBefore, "how the image is looked at does not make it stale");
    scene.set("fnumber", 2.0);
    check(scene.echoesRevision() == echoesBefore && scene.imageRevision() != imageBefore, "how the image is formed does not make the echoes stale");

    for (const auto& preset : presets()) {
        check(scene.open(preset.id), "a scene opens");
        scene.resize(1280, 800, 1.0);
        const auto& a = scene.acquisition();
        const std::size_t memory = a.events.size() * a.probe.elements.size() * static_cast<std::size_t>(a.sampling.samples);
        check(!a.events.empty() && memory <= 12'000'000, std::format("{}: the echoes fit in memory ({} samples)", preset.id, memory));
        check(a.probe.elements.size() <= maxElements && a.events.size() <= maxEvents && a.obstacles.size() <= maxObstacles, "a scene fits the engine");
        const auto all = scene.scatterers();
        check(!all.empty() && all.size() <= maxScatterers, std::format("{}: {} scatterers", preset.id, all.size()));
        const Grid grid = scene.grid(1.0), draft = scene.grid(0.25);
        check(grid.size[1] == (scene.volume() ? grid.size[0] : 1) && draft.points() < grid.points(), "the grid of an image");
        const Region& region = scene.region();
        near(grid.at(grid.size[0] - 1, 0, grid.size[2] - 1).z + 0.5 * grid.step.z, region.high.z, 1e-9, "the grid covers the region");
        // Every element sees the region, and every sample of its echoes is listened to.
        const auto frame = scene.frame(draft, grid, 1, static_cast<int>(all.size()), 0, 640, 400, 0.0, 0.0F);
        check(frame.counts[0] == static_cast<int>(a.probe.elements.size()) && frame.counts[2] == a.sampling.samples, "the block of a frame");
        check(std::string_view{scene.describe()}.contains(preset.id), "the page is told which scene is open");
    }
    // The page reads the catalogue as JSON: its brackets are balanced, at least.
    const auto catalog = describeCatalog();
    check(std::ranges::count(catalog, '{') == std::ranges::count(catalog, '}') && std::ranges::count(catalog, '[') == std::ranges::count(catalog, ']'), "the catalogue is balanced");
    static_assert(sizeof(GpuElement) == 32 && sizeof(GpuScatterer) == 32 && sizeof(GpuGrid) == 48 && sizeof(GpuFrame) % 16 == 0);

    // The view: the point under the pointer stays under it when the wheel turns.
    scene.open("plane-waves");
    scene.resize(1280, 800, 1.0);
    const auto before = scene.pointAt(300.0, 200.0);
    scene.zoom(300.0, 200.0, 3.0);
    const auto after = scene.pointAt(300.0, 200.0);
    near(after.first, before.first, 1e-9, "the wheel zooms about the pointer");
    near(after.second, before.second, 1e-9, "the wheel zooms about the pointer");
}

void pictures() {
    const std::array<std::uint8_t, 4> pixel{255, 0, 0, 255};
    const auto png = encodePng(1, 1, pixel);
    check(png.size() > 40 && png[1] == 'P' && png[2] == 'N' && png[3] == 'G', "a picture is a PNG");
    const auto table = paletteTable(palettes()[0]);
    check(table[0] == 0 && table[paletteSize * 4 - 2] == 255, "grey goes from black to white");
}

}  // namespace

int main() {
    probes();
    pulses();
    transmits();
    echoes();
    images();
    resolution();
    coherence();
    obstaclesAndEchoes();
    phantoms();
    scenes();
    pictures();
    std::println("{} checks, {} failed", checks, failures);
    return failures == 0 ? 0 : 1;
}
