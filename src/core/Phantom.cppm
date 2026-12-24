// What the probe looks at: phantoms made of point scatterers, obstacles that stop the sound and echo it, the walls of a tank,
// and an echo simulator, which answers a pulse with later copies of it. Everything follows from a seed and a time.
export module beamformers:phantom;

import std;
import :math;

export namespace beamformers {

/// A point that echoes: `delay` seconds later than its distance says, for the echoes of an echo simulator.
struct Scatterer {
    Vec3 position;
    double amplitude{1};
    double delay{0};
};

inline constexpr std::size_t maxScatterers = 32768;

/// The part of the medium that is imaged, and filled by a phantom.
struct Region {
    Vec3 low, high;
    [[nodiscard]] Vec3 size() const { return high - low; }
    [[nodiscard]] Vec3 centre() const { return (low + high) * 0.5; }
};

enum class PhantomKind : std::uint8_t { points, wires, cysts, vessel, heart, bubbles };

struct PhantomSpec {
    PhantomKind kind{PhantomKind::cysts};
    int density{3000};      ///< Scatterers of the speckle.
    double contrast{12.0};  ///< Of what is bright over the speckle, dB.
    double rate{1.0};       ///< Of what moves: beats per second, or a speed in units of 10 mm/s.
    std::uint64_t seed{1};
};

[[nodiscard]] constexpr bool moves(PhantomKind kind) { return kind == PhantomKind::vessel || kind == PhantomKind::heart || kind == PhantomKind::bubbles; }

enum class ObstacleKind : std::uint8_t { none, sphere, ribs, plate };

/// A sphere (of radius half.x) or a box that lets `1 - opacity` of an amplitude through.
struct Obstacle {
    bool box{false};
    Vec3 centre;
    Vec3 half;
    double opacity{1};
};

inline constexpr std::size_t maxObstacles = 8;

struct ObstacleSpec {
    ObstacleKind kind{ObstacleKind::none};
    double x{0}, z{0.02};
    double size{0.008};
    double opacity{0.95};
    double echo{6.0};  ///< Of its surface over the speckle, dB.
};

struct TankSpec {
    bool present{false};
    double echo{14.0};  ///< Of its walls, dB.
};

/// An echo simulator: a transponder that answers each pulse it hears `delay` seconds later, `repeats` times.
struct EchoSpec {
    bool present{false};
    double x{0}, z{0.02};
    double delay{4.0e-6};
    double gain{20.0};      ///< dB.
    int repeats{3};
    double spacing{3.0e-6};  ///< Between two answers, s.
    double decay{6.0};       ///< From an answer to the next, dB.
};

/// The part of an amplitude that goes from `a` to `b` through the obstacles.
[[nodiscard]] inline double clearance(std::span<const Obstacle> obstacles, const Vec3& a, const Vec3& b) {
    double through = 1.0;
    const Vec3 way = b - a;
    for (const auto& obstacle : obstacles) {
        bool hit = false;
        if (obstacle.box) {
            // The slabs of the box, along the segment.
            double enter = 0.0, leave = 1.0;
            const std::array<std::array<double, 4>, 3> axes{{{a.x, way.x, obstacle.centre.x, obstacle.half.x},
                                                             {a.y, way.y, obstacle.centre.y, obstacle.half.y},
                                                             {a.z, way.z, obstacle.centre.z, obstacle.half.z}}};
            hit = true;
            for (const auto& [from, along, middle, half] : axes) {
                if (std::abs(along) < 1.0e-12) {
                    if (std::abs(from - middle) >= half) hit = false;
                    continue;
                }
                double first = (middle - half - from) / along, second = (middle + half - from) / along;
                if (first > second) std::swap(first, second);
                enter = std::max(enter, first);
                leave = std::min(leave, second);
            }
            hit = hit && enter < leave;
        } else {
            // The point of the segment that is the nearest to the centre.
            const double along = dot(way, way);
            const double place = along > 0.0 ? std::clamp(dot(obstacle.centre - a, way) / along, 0.0, 1.0) : 0.0;
            hit = length(a + way * place - obstacle.centre) < obstacle.half.x;
        }
        if (hit) through *= 1.0 - obstacle.opacity;
    }
    return through;
}

[[nodiscard]] inline std::vector<Obstacle> obstaclesOf(const ObstacleSpec& spec, const Region& region) {
    std::vector<Obstacle> made;
    const double far = std::max(region.size().y, 0.0) * 0.5 + 0.05;  // across the whole elevation
    switch (spec.kind) {
        case ObstacleKind::none: break;
        case ObstacleKind::sphere: made.push_back({false, {spec.x, 0, spec.z}, {spec.size * 0.5, spec.size * 0.5, spec.size * 0.5}, spec.opacity}); break;
        case ObstacleKind::ribs:
            // Three bars, as wide as the windows between them.
            for (int i = -1; i <= 1; ++i) made.push_back({true, {spec.x + 2.0 * spec.size * i, 0, spec.z}, {spec.size * 0.5, far, spec.size * 0.3}, spec.opacity});
            break;
        case ObstacleKind::plate: made.push_back({true, {spec.x, 0, spec.z}, {spec.size * 1.5, far, 0.0004}, spec.opacity}); break;
    }
    return made;
}

namespace detail {

/// Points on the surface of the obstacles, a little outside so that the obstacle hides none of those that face the probe.
inline void outline(std::vector<Scatterer>& out, std::span<const Obstacle> obstacles, const Region& region, bool volume, double spacing, double amplitude) {
    constexpr std::size_t most = 1500;  // per obstacle
    for (const auto& obstacle : obstacles) {
        if (!obstacle.box) {
            const double radius = obstacle.half.x * 1.03;
            if (volume) {
                const auto count = std::min(most, static_cast<std::size_t>(4.0 * pi * radius * radius / (spacing * spacing)) + 8);
                const double golden = pi * (3.0 - std::sqrt(5.0)), weight = amplitude * std::sqrt(4.0 * pi * radius * radius / static_cast<double>(count)) / spacing;
                for (std::size_t i = 0; i < count; ++i) {
                    const double h = 1.0 - 2.0 * (static_cast<double>(i) + 0.5) / static_cast<double>(count), r = std::sqrt(1.0 - h * h), angle = golden * static_cast<double>(i);
                    out.push_back({obstacle.centre + Vec3{r * std::cos(angle), r * std::sin(angle), h} * radius, weight});
                }
            } else {
                const auto count = std::min(most, static_cast<std::size_t>(2.0 * pi * radius / spacing) + 8);
                for (std::size_t i = 0; i < count; ++i) {
                    const double angle = 2.0 * pi * static_cast<double>(i) / static_cast<double>(count);
                    out.push_back({obstacle.centre + Vec3{std::sin(angle), 0, std::cos(angle)} * radius, amplitude});
                }
            }
            continue;
        }
        const Vec3 half{obstacle.half.x + 0.03 * spacing, 0, obstacle.half.z + 0.03 * spacing};
        // The faces of the box that are across the sound: the top and the bottom, and its two sides in the plane.
        const double reach = volume ? std::min(obstacle.half.y, region.size().y * 0.5) : 0.0;
        const auto rows = volume ? std::max<std::size_t>(1, static_cast<std::size_t>(2.0 * reach / (spacing * 4.0))) : 1;
        const auto along = std::max<std::size_t>(2, std::min(most / (2 * rows), static_cast<std::size_t>(2.0 * half.x / spacing) + 1));
        const auto down = std::max<std::size_t>(2, std::min<std::size_t>(64, static_cast<std::size_t>(2.0 * half.z / spacing) + 1));
        for (std::size_t row = 0; row < rows; ++row) {
            const double y = volume ? -reach + 2.0 * reach * (static_cast<double>(row) + 0.5) / static_cast<double>(rows) : 0.0;
            for (std::size_t i = 0; i < along; ++i) {
                const double x = -half.x + 2.0 * half.x * static_cast<double>(i) / static_cast<double>(along - 1);
                out.push_back({obstacle.centre + Vec3{x, y, -half.z}, amplitude});
                out.push_back({obstacle.centre + Vec3{x, y, half.z}, amplitude});
            }
            for (std::size_t i = 1; i + 1 < down; ++i) {
                const double z = -half.z + 2.0 * half.z * static_cast<double>(i) / static_cast<double>(down - 1);
                out.push_back({obstacle.centre + Vec3{-half.x, y, z}, amplitude});
                out.push_back({obstacle.centre + Vec3{half.x, y, z}, amplitude});
            }
        }
    }
}

/// The walls of a tank around the region: its two sides and its bottom, and in a volume the two other sides.
inline void walls(std::vector<Scatterer>& out, const Region& region, bool volume, double spacing, double amplitude) {
    const Vec3 size = region.size();
    const double margin = 0.04 * std::max(size.x, size.z);
    const double left = region.low.x - margin, right = region.high.x + margin, bottom = region.high.z + margin, top = std::max(region.low.z, 0.0);
    if (!volume) {
        const double step = spacing;
        for (double z = top; z < bottom; z += step) {
            out.push_back({{left, 0, z}, amplitude});
            out.push_back({{right, 0, z}, amplitude});
        }
        for (double x = left; x <= right; x += step) out.push_back({{x, 0, bottom}, amplitude});
        return;
    }
    // A wall of a volume would take millions of points at half a wavelength: it is rough instead, a point every few wavelengths.
    const double front = region.low.y - margin, back = region.high.y + margin;
    const double step = std::max(spacing * 2.0, std::sqrt(((right - left) * (back - front) + 2.0 * (bottom - top) * (right - left + back - front)) / 4000.0));
    Random random(77);
    const auto jitter = [&] { return random.between(-0.3, 0.3) * step; };
    const double weight = amplitude * step / spacing * 0.25;
    for (double x = left; x <= right; x += step)
        for (double y = front; y <= back; y += step) out.push_back({{x + jitter(), y + jitter(), bottom}, weight});
    for (double z = top; z < bottom; z += step) {
        for (double y = front; y <= back; y += step) {
            out.push_back({{left, y + jitter(), z + jitter()}, weight});
            out.push_back({{right, y + jitter(), z + jitter()}, weight});
        }
        for (double x = left; x <= right; x += step) {
            out.push_back({{x + jitter(), front, z + jitter()}, weight});
            out.push_back({{x + jitter(), back, z + jitter()}, weight});
        }
    }
}

}  // namespace detail

/// The scatterers of a phantom at `time`, in the plane of the probe or, with `volume`, in space.
[[nodiscard]] inline std::vector<Scatterer> scatter(const PhantomSpec& spec, const Region& region, bool volume, double time) {
    std::vector<Scatterer> out;
    Random random(spec.seed);
    const Vec3 size = region.size(), middle = region.centre();
    const double bright = fromDecibels(spec.contrast);
    const auto density = static_cast<std::size_t>(std::clamp(spec.density, 0, 24000));
    const auto anywhere = [&] {
        return Vec3{random.between(region.low.x, region.high.x), volume ? random.between(region.low.y, region.high.y) : 0.0, random.between(region.low.z, region.high.z)};
    };
    const double scale = std::min(size.x, size.z);
    switch (spec.kind) {
        case PhantomKind::points: {
            // Rows of points, every tenth of the depth; in a volume, on three planes of elevation.
            const int columns = 5, rows = 6, planes = volume ? 3 : 1;
            for (int k = 0; k < planes; ++k)
                for (int j = 0; j < rows; ++j)
                    for (int i = 0; i < columns; ++i) {
                        const double u = (i + 0.5) / columns, v = (j + 0.5) / rows, w = planes == 1 ? 0.5 : (k + 0.5) / planes;
                        out.push_back({{region.low.x + u * size.x, volume ? region.low.y + w * size.y : 0.0, region.low.z + v * size.z}, bright});
                    }
            break;
        }
        case PhantomKind::wires: {
            // Pairs of points closer and closer: across on the left, in depth on the right. What separates them is the resolution.
            const std::array gaps{4.0e-3, 2.0e-3, 1.0e-3, 0.5e-3, 0.25e-3};
            for (std::size_t j = 0; j < gaps.size(); ++j) {
                const double z = region.low.z + (static_cast<double>(j) + 0.7) / (static_cast<double>(gaps.size()) + 0.4) * size.z;
                const double left = middle.x - 0.22 * size.x, right = middle.x + 0.22 * size.x;
                out.push_back({{left - gaps[j] * 0.5, 0, z}, bright});
                out.push_back({{left + gaps[j] * 0.5, 0, z}, bright});
                out.push_back({{right, 0, z - gaps[j] * 0.5}, bright});
                out.push_back({{right, 0, z + gaps[j] * 0.5}, bright});
                if (volume) {
                    out.push_back({{middle.x, -gaps[j] * 0.5, z}, bright});
                    out.push_back({{middle.x, gaps[j] * 0.5, z}, bright});
                }
            }
            break;
        }
        case PhantomKind::cysts: {
            // Speckle, with a cyst that echoes nothing, a mass that echoes more, and a point.
            const double radius = 0.14 * scale;
            const Vec3 dark{middle.x - 0.24 * size.x, 0, region.low.z + 0.36 * size.z}, mass{middle.x + 0.24 * size.x, 0, region.low.z + 0.62 * size.z};
            for (std::size_t i = 0; i < density; ++i) {
                const Vec3 at = anywhere();
                double amplitude = random.normal();
                if (length(at - dark) < radius) continue;
                if (length(at - mass) < radius) amplitude *= bright;
                out.push_back({at, amplitude});
            }
            out.push_back({{middle.x + 0.24 * size.x, 0, region.low.z + 0.2 * size.z}, bright * 4.0});
            out.push_back({{middle.x - 0.24 * size.x, 0, region.low.z + 0.82 * size.z}, bright * 4.0});
            break;
        }
        case PhantomKind::vessel: {
            // A vessel across the region: tissue around it, walls, and blood that flows faster in its middle.
            const double radius = 0.11 * scale, depth = middle.z, speed = spec.rate * 0.01;
            for (std::size_t i = 0; i < density; ++i) {
                Vec3 at = anywhere();
                const double off = std::hypot(at.z - depth, at.y);
                if (off > radius) {
                    out.push_back({at, random.normal()});
                    continue;
                }
                // Blood echoes far less than tissue, and moves along x: a parabola of speeds.
                const double amplitude = random.normal() * 0.35;
                const double profile = 1.0 - (off / radius) * (off / radius);
                at.x = region.low.x + std::fmod(std::fmod(at.x - region.low.x + speed * 2.0 * profile * time, size.x) + size.x, size.x);
                out.push_back({at, amplitude});
            }
            const auto wall = static_cast<std::size_t>(size.x / 0.0002);
            for (std::size_t i = 0; i < wall; ++i) {
                const double x = region.low.x + size.x * (static_cast<double>(i) + 0.5) / static_cast<double>(wall);
                const double angle = volume ? random.between(0.0, 2.0 * pi) : (i % 2 == 0 ? 0.0 : pi);
                out.push_back({{x, volume ? radius * std::sin(angle) : 0.0, depth + radius * std::cos(angle)}, bright * 0.5});
            }
            break;
        }
        case PhantomKind::heart: {
            // A thick shell that beats, in a little speckle.
            const double beat = 1.0 + 0.22 * std::sin(2.0 * pi * spec.rate * time);
            const double inner = 0.2 * scale * beat, thick = 0.07 * scale / beat;
            const std::size_t shell = density * 2 / 3;
            for (std::size_t i = 0; i < density; ++i) {
                if (i >= shell) {
                    const Vec3 at = anywhere();
                    if (length(Vec3{at.x - middle.x, at.y, at.z - middle.z}) > 0.2 * scale * 1.22 + 0.07 * scale) out.push_back({at, random.normal() * 0.25});
                    else random.normal();
                    continue;
                }
                // A direction, then a place in the thickness; each point keeps both, so the wall moves and does not flicker.
                const double h = volume ? random.between(-1.0, 1.0) : 0.0, angle = random.between(0.0, 2.0 * pi), r = std::sqrt(1.0 - h * h);
                const Vec3 toward{r * std::sin(angle), h, r * std::cos(angle)};
                const double place = inner + thick * random.uniform();
                out.push_back({Vec3{middle.x, 0, middle.z} + toward * place, random.normal() * bright * 0.5});
            }
            break;
        }
        case PhantomKind::bubbles: {
            // Bubbles that rise towards the probe, each at its speed, and come back from the bottom.
            const std::size_t count = std::clamp<std::size_t>(density / 40, 8, 400);
            for (std::size_t i = 0; i < count; ++i) {
                Vec3 at = anywhere();
                const double speed = spec.rate * 0.01 * random.between(0.5, 1.5), sway = random.between(0.0, 2.0 * pi);
                at.z = region.low.z + std::fmod(std::fmod(at.z - region.low.z - speed * time, size.z) + size.z, size.z);
                at.x += 0.0008 * std::sin(sway + 3.0 * time);
                out.push_back({at, bright * random.between(0.5, 1.5)});
            }
            break;
        }
    }
    return out;
}

/// The echoes an echo simulator adds: copies of the pulse it hears, later and later.
inline void answer(std::vector<Scatterer>& out, const EchoSpec& spec) {
    if (!spec.present) return;
    for (int k = 0; k < std::clamp(spec.repeats, 1, 8); ++k)
        out.push_back({{spec.x, 0, spec.z}, fromDecibels(spec.gain - spec.decay * k), spec.delay + spec.spacing * k});
}

/// Everything that echoes in a scene at `time`. `spacing` is half a wavelength: closer points echo as one surface.
[[nodiscard]] inline std::vector<Scatterer> everything(const PhantomSpec& phantom, std::span<const Obstacle> obstacles, const ObstacleSpec& obstacle, const TankSpec& tank,
                                                       const EchoSpec& echo, const Region& region, bool volume, double spacing, double time) {
    auto out = scatter(phantom, region, volume, time);
    detail::outline(out, obstacles, region, volume, spacing, fromDecibels(obstacle.echo));
    if (tank.present) detail::walls(out, region, volume, spacing, fromDecibels(tank.echo));
    answer(out, echo);
    if (out.size() > maxScatterers) out.resize(maxScatterers);
    return out;
}

}  // namespace beamformers
