// The probes: where their elements are and where each one looks. A probe lies around the origin and looks along +z, but for
// the ring, whose elements surround the medium and look at its centre.
export module beamformers:probe;

import std;
import :math;

export namespace beamformers {

enum class ProbeKind : std::uint8_t { linear, convex, ring, matrix, spiral };

inline constexpr int maxElements = 256;

struct ProbeSpec {
    ProbeKind kind{ProbeKind::linear};
    int count{96};               ///< Elements; of a matrix, per side.
    double frequency{5.0e6};     ///< Centre frequency, Hz.
    double bandwidth{0.7};       ///< Width of the spectrum at -6 dB, as a part of the centre frequency.
    double pitch{1.0};           ///< Between the centres of two elements, in wavelengths.
    double radius{0.04};         ///< Of curvature of a convex probe, of a ring, m.
    double fill{0.9};            ///< Width of an element, as a part of the pitch.
};

struct Element {
    Vec3 position;
    Vec3 normal;
};

struct Probe {
    std::vector<Element> elements;
    Vec3 centre{};        ///< The wavefronts of a transmit are timed from here.
    Vec3 axis{0, 0, 1};   ///< Where the probe looks.
    double aperture{0};   ///< Its largest extent, m.
    double width{0};      ///< Of one element, m.
    int columns{0};       ///< Elements in a row: neighbours in a row are neighbours in space.
    bool planar{false};   ///< Its elements cover a surface: it resolves the elevation too.
    bool surrounds{false};  ///< Its elements surround the medium.
};

[[nodiscard]] inline Probe build(const ProbeSpec& spec, double soundSpeed) {
    Probe probe;
    const double wavelength = soundSpeed / spec.frequency;
    const double pitch = spec.pitch * wavelength;
    probe.width = pitch * std::clamp(spec.fill, 0.05, 1.0);
    const auto line = [](int count, int index) { return static_cast<double>(index) - 0.5 * static_cast<double>(count - 1); };
    switch (spec.kind) {
        case ProbeKind::linear: {
            const int count = std::clamp(spec.count, 2, maxElements);
            for (int i = 0; i < count; ++i) probe.elements.push_back({{line(count, i) * pitch, 0, 0}, {0, 0, 1}});
            probe.aperture = static_cast<double>(count - 1) * pitch;
            probe.columns = count;
            break;
        }
        case ProbeKind::convex: {
            // On an arc whose centre of curvature is behind the probe; the middle of the arc is the origin.
            const int count = std::clamp(spec.count, 2, maxElements);
            const double radius = std::max(spec.radius, pitch);
            for (int i = 0; i < count; ++i) {
                const double angle = line(count, i) * pitch / radius;
                probe.elements.push_back({{radius * std::sin(angle), 0, radius * (std::cos(angle) - 1.0)}, {std::sin(angle), 0, std::cos(angle)}});
            }
            probe.aperture = 2.0 * radius * std::sin(std::min(0.5 * static_cast<double>(count - 1) * pitch / radius, pi / 2.0));
            probe.columns = count;
            break;
        }
        case ProbeKind::ring: {
            // Around the medium, the first element at the top; the pitch follows from the radius.
            const int count = std::clamp(spec.count, 8, maxElements);
            const double radius = std::max(spec.radius, 4.0 * wavelength);
            probe.centre = {0, 0, radius};
            for (int i = 0; i < count; ++i) {
                const double angle = 2.0 * pi * static_cast<double>(i) / static_cast<double>(count);
                probe.elements.push_back({probe.centre + Vec3{radius * std::sin(angle), 0, -radius * std::cos(angle)}, {-std::sin(angle), 0, std::cos(angle)}});
            }
            probe.aperture = 2.0 * radius;
            probe.width = std::min(probe.width, 2.0 * pi * radius / static_cast<double>(count));
            probe.columns = count;
            probe.surrounds = true;
            break;
        }
        case ProbeKind::matrix: {
            const int side = std::clamp(spec.count, 2, 16);
            for (int j = 0; j < side; ++j)
                for (int i = 0; i < side; ++i) probe.elements.push_back({{line(side, i) * pitch, line(side, j) * pitch, 0}, {0, 0, 1}});
            probe.aperture = static_cast<double>(side - 1) * pitch * std::numbers::sqrt2;
            probe.columns = side;
            probe.planar = true;
            break;
        }
        case ProbeKind::spiral: {
            // Fermat's spiral: as many elements per unit of surface everywhere, and no two rows alike, so no grating lobe.
            const int count = std::clamp(spec.count, 8, maxElements);
            const double golden = pi * (3.0 - std::sqrt(5.0));
            const double radius = 0.5 * pitch * std::sqrt(static_cast<double>(count) * 4.0 / pi);
            for (int i = 0; i < count; ++i) {
                const double r = radius * std::sqrt((static_cast<double>(i) + 0.5) / static_cast<double>(count)), angle = golden * static_cast<double>(i);
                probe.elements.push_back({{r * std::cos(angle), r * std::sin(angle), 0}, {0, 0, 1}});
            }
            probe.aperture = 2.0 * radius;
            probe.columns = 1;
            probe.planar = true;
            break;
        }
    }
    return probe;
}

}  // namespace beamformers
