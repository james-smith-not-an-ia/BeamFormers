// What is transmitted before each listening: a plane wave, a wave that diverges from a point behind the probe, or one element
// alone. A transmit is known by its wavefront, which passes the centre of the probe at time zero.
export module beamformers:transmit;

import std;
import :math;
import :probe;

export namespace beamformers {

enum class TransmitKind : std::uint8_t { plane, diverging, synthetic };

inline constexpr int maxEvents = 32;

struct TransmitSpec {
    TransmitKind kind{TransmitKind::plane};
    int count{7};
    double angle{0.26};   ///< Of the most tilted plane wave, rad.
    double behind{0.5};   ///< How far behind the probe the diverging waves start, in apertures.
};

/// A wavefront: a plane along `a`, or a sphere around `a` that passes the centre of the probe at time zero.
struct TransmitEvent {
    bool point{false};
    Vec3 a{0, 0, 1};
    double r0{0};          ///< From the point to the centre of the probe.
    double reference{1.0e-3};  ///< The distance from the point at which the amplitude is one: the same for a whole sequence.
};

/// Metres the wavefront has travelled when it reaches `p`, counted from the centre of the probe.
[[nodiscard]] inline double path(const TransmitEvent& event, const Vec3& centre, const Vec3& p) {
    return event.point ? length(p - event.a) - event.r0 : dot(p - centre, event.a);
}
/// What is left of its amplitude there by spreading alone.
[[nodiscard]] inline double spread(const TransmitEvent& event, const Vec3& p) {
    if (!event.point) return 1.0;
    return event.reference / std::max(length(p - event.a), event.reference);
}
/// Where the sound that reaches `p` comes from, for what is in its way.
[[nodiscard]] inline Vec3 origin(const TransmitEvent& event, const Vec3& centre, const Vec3& p) {
    return event.point ? event.a : p - event.a * std::max(dot(p - centre, event.a), 0.0);
}

/// The kind a probe can transmit: a ring has no side to send a plane wave from.
[[nodiscard]] constexpr TransmitKind allowed(TransmitKind wanted, const Probe& probe) { return probe.surrounds ? TransmitKind::synthetic : wanted; }

/// The transmits of a sequence, the most central first: an image made of the first ones only is already an image.
[[nodiscard]] inline std::vector<TransmitEvent> sequence(const TransmitSpec& spec, const Probe& probe) {
    const auto kind = allowed(spec.kind, probe);
    const int elements = static_cast<int>(probe.elements.size());
    const int count = std::clamp(spec.count, 1, kind == TransmitKind::synthetic ? std::min(maxEvents, elements) : maxEvents);
    std::vector<TransmitEvent> events;
    // Places in [-1, 1], from the middle outwards.
    std::vector<double> places;
    for (int k = 0; k < count; ++k) places.push_back(count == 1 ? 0.0 : 2.0 * k / (count - 1.0) - 1.0);
    std::ranges::stable_sort(places, {}, [](double place) { return std::abs(place); });
    const double golden = pi * (3.0 - std::sqrt(5.0));
    // Over a surface the places follow a spiral, which fills a disc evenly.
    const auto disc = [&](int k) {
        const double r = count == 1 ? 0.0 : std::sqrt(static_cast<double>(k) / (count - 1.0));
        return std::pair{r * std::cos(golden * k), r * std::sin(golden * k)};
    };
    switch (kind) {
        case TransmitKind::plane:
            for (int k = 0; k < count; ++k) {
                if (probe.planar) {
                    const auto [u, v] = disc(k);
                    const double tilt = spec.angle * std::hypot(u, v), turn = std::atan2(v, u);
                    events.push_back({false, {std::sin(tilt) * std::cos(turn), std::sin(tilt) * std::sin(turn), std::cos(tilt)}, 0});
                } else {
                    const double tilt = spec.angle * places[static_cast<std::size_t>(k)];
                    events.push_back({false, {std::sin(tilt), 0, std::cos(tilt)}, 0});
                }
            }
            break;
        case TransmitKind::diverging: {
            const double back = std::max(spec.behind * probe.aperture, 1.0e-3), half = 0.5 * probe.aperture;
            for (int k = 0; k < count; ++k) {
                Vec3 source = probe.centre - probe.axis * back;
                if (probe.planar) {
                    const auto [u, v] = disc(k);
                    source += Vec3{u * half * 0.7, v * half * 0.7, 0};
                } else {
                    source += Vec3{places[static_cast<std::size_t>(k)] * half, 0, 0};
                }
                events.push_back({true, source, length(probe.centre - source), back});
            }
            break;
        }
        case TransmitKind::synthetic: {
            // Elements spread over the probe; around a ring every place is as central as another.
            std::vector<int> chosen;
            for (int k = 0; k < count; ++k) chosen.push_back(std::min(elements - 1, static_cast<int>((k + 0.5) * elements / count)));
            if (!probe.surrounds) std::ranges::stable_sort(chosen, {}, [&](int index) { return std::abs(2 * index - (elements - 1)); });
            for (const int index : chosen) {
                const Vec3 at = probe.elements[static_cast<std::size_t>(index)].position;
                events.push_back({true, at, length(probe.centre - at), 1.0e-3});
            }
            break;
        }
    }
    return events;
}

}  // namespace beamformers
