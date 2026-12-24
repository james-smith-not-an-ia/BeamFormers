// An acquisition: everything the echoes depend on, and how they are sampled. The echoes are kept as complex samples of their
// envelope (I and Q), whose rate follows the bandwidth of the pulse and not its carrier.
export module beamformers:acquisition;

import std;
import :math;
import :probe;
import :medium;
import :phantom;
import :transmit;

export namespace beamformers {

struct Sampling {
    double rate{1.0e7};  ///< Hz.
    double start{0};     ///< Time of the first sample, s; zero is when a wavefront passes the centre of the probe.
    int samples{0};      ///< Per channel and per transmit.
};

inline constexpr int maxSamples = 8192;
inline constexpr double nearest = 5.0e-4;  ///< Closer than this an element hears a scatterer no louder, m.
inline constexpr double referenceDepth = 0.03;  ///< The noise is counted from the echo of a point at this depth, m.

struct Acquisition {
    Probe probe;
    Medium medium;
    Pulse pulse;
    std::vector<TransmitEvent> events;
    Sampling sampling;
    std::vector<Scatterer> scatterers;
    std::vector<Obstacle> obstacles;
    std::vector<double> delays;  ///< What an aberrating layer adds to each element, s; empty for none.

    [[nodiscard]] double wavelength() const { return medium.soundSpeed / pulse.frequency; }
    [[nodiscard]] double delayOf(std::size_t element) const { return element < delays.size() ? delays[element] : 0.0; }
};

/// How an element hears what comes from `toward`: a strip of its width, on a soft baffle.
[[nodiscard]] inline double directivity(const Element& element, const Vec3& toward, double distance, double width, double wavelength) {
    const double cosine = dot(toward, element.normal) / distance;
    if (cosine <= 0.0) return 0.0;
    const double x = pi * width / wavelength * std::sqrt(std::max(0.0, 1.0 - cosine * cosine));
    return cosine * (x < 1.0e-4 ? 1.0 : std::sin(x) / x);
}

/// When to listen so that every echo of `region` is heard, at two samples per period of the carrier.
[[nodiscard]] inline Sampling plan(const Probe& probe, std::span<const TransmitEvent> events, const Region& region, const Medium& medium, const Pulse& pulse, double later) {
    Sampling sampling;
    sampling.rate = 2.0 * pulse.frequency;
    double first = 0.0, last = 0.0;
    for (const auto& event : events) {
        for (const auto& element : probe.elements) first = std::min(first, path(event, probe.centre, element.position));
        for (int corner = 0; corner < 8; ++corner) {
            const Vec3 p{(corner & 1) != 0 ? region.high.x : region.low.x, (corner & 2) != 0 ? region.high.y : region.low.y, (corner & 4) != 0 ? region.high.z : region.low.z};
            double far = 0.0;
            for (const auto& element : probe.elements) far = std::max(far, length(p - element.position));
            last = std::max(last, path(event, probe.centre, p) + far);
        }
    }
    sampling.start = first / medium.soundSpeed - pulse.reach();
    const double end = last / medium.soundSpeed + pulse.reach() + std::max(later, 0.0);
    sampling.samples = std::clamp(static_cast<int>(std::ceil((end - sampling.start) * sampling.rate)) + 2, 64, maxSamples);
    return sampling;
}

// ---------------------------------------------------------------- what the shaders are given

/// An element, as the shaders read it.
struct GpuElement {
    float position[3];
    float delay;
    float normal[3];
    float unused;
};
struct GpuScatterer {
    float position[3];
    float amplitude;
    float delay;
    float unused[3];
};
/// A grid of points to form an image at: voxel (i, j, k) is at origin + (i, j, k) * step.
struct GpuGrid {
    float origin[4];
    float step[4];
    std::int32_t size[4];
};

/// The block of shaders/frame.glsl, field for field.
struct GpuFrame {
    float medium[4];             // sound speed; nepers per metre; noise amplitude; time of the scene
    float pulse[4];              // frequency; deviation of the envelope; sampling rate; time of the first sample
    std::int32_t counts[4];      // elements; transmits; samples; scatterers
    std::int32_t layout[4];      // obstacles; transmits to form the image from; elements in a row; seed of the noise
    float probe[4];              // centre of the probe; width of an element
    float beam[4];               // assumed sound speed; twice the f-number; exponent of the phase coherence; lags
    float transmit[4];           // distance of reference of a point source; spare
    GpuGrid grids[2];            // of the draft, of the refined image
    float events[maxEvents][4];  // direction, or source and its distance to the centre
    float obstacles[maxObstacles * 2][4];  // centre and kind (0 sphere, 1 box); half size and opacity
    float view[4];               // 0 plane or 1 volume; dynamic range, dB; gain, dB; slabs of the refined image that are formed
    float plane[4];              // of the plane: centre x, centre z, metres per pixel; time of the wavefront shown or -1
    float eye[4];                // of the volume: the eye; tangent of half the field of view
    float right[4], up[4], forward[4];
    float size[4];               // of the image drawn; seconds; part of the volume cut away
    float scope[4];              // where the channel data are shown, in pixels of the image drawn
    std::int32_t show[4];        // transmit of the channel data and of the wavefront; what is drawn over the image; 0 composite or 1 brightest; steps
    float lowest[4];             // peak the image is never dimmer than; time of the wavefront shown; middle of the free part of the window
    float window[4];             // size of the window; pixels per CSS pixel; gain per metre of depth, dB
};

[[nodiscard]] inline GpuElement toGpu(const Element& element, double delay) {
    return {{static_cast<float>(element.position.x), static_cast<float>(element.position.y), static_cast<float>(element.position.z)},
            static_cast<float>(delay),
            {static_cast<float>(element.normal.x), static_cast<float>(element.normal.y), static_cast<float>(element.normal.z)},
            0.0F};
}
[[nodiscard]] inline GpuScatterer toGpu(const Scatterer& scatterer) {
    return {{static_cast<float>(scatterer.position.x), static_cast<float>(scatterer.position.y), static_cast<float>(scatterer.position.z)},
            static_cast<float>(scatterer.amplitude),
            static_cast<float>(scatterer.delay),
            {0, 0, 0}};
}

}  // namespace beamformers
