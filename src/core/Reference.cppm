// The reference: the echoes of an acquisition and the image formed from them, computed on the processor in double precision.
// The shaders do the same sums in floats, many at a time; the tests check this one against what acoustics says, and
// `beamformers --verify` checks the shaders against this one.
export module beamformers:reference;

import std;
import :math;
import :probe;
import :medium;
import :phantom;
import :transmit;
import :acquisition;

export namespace beamformers {

using Complex = std::complex<double>;

/// The samples of every channel for every transmit.
struct Channels {
    int events{0}, elements{0}, samples{0};
    std::vector<Complex> iq;

    [[nodiscard]] std::span<const Complex> of(int event, int element) const {
        return std::span{iq}.subspan((static_cast<std::size_t>(event) * static_cast<std::size_t>(elements) + static_cast<std::size_t>(element)) * static_cast<std::size_t>(samples),
                                     static_cast<std::size_t>(samples));
    }
};

/// The echoes: each scatterer answers each transmit once, towards each element (no echo of an echo).
[[nodiscard]] inline Channels simulate(const Acquisition& a) {
    Channels channels{static_cast<int>(a.events.size()), static_cast<int>(a.probe.elements.size()), a.sampling.samples, {}};
    channels.iq.assign(static_cast<std::size_t>(channels.events) * static_cast<std::size_t>(channels.elements) * static_cast<std::size_t>(channels.samples), Complex{});
    const double c = a.medium.soundSpeed, wavelength = a.wavelength(), nepers = a.medium.nepers(a.pulse.frequency), reach = a.pulse.reach();
    for (std::size_t e = 0; e < a.events.size(); ++e) {
        const auto& event = a.events[e];
        for (const auto& scatterer : a.scatterers) {
            const Vec3& p = scatterer.position;
            const double sent = path(event, a.probe.centre, p);
            const double lit = scatterer.amplitude * spread(event, p) * clearance(a.obstacles, origin(event, a.probe.centre, p), p);
            if (lit == 0.0) continue;
            for (std::size_t i = 0; i < a.probe.elements.size(); ++i) {
                const auto& element = a.probe.elements[i];
                const Vec3 toward = p - element.position;
                const double distance = length(toward);
                const double heard = directivity(element, toward, distance, a.probe.width, wavelength);
                if (heard == 0.0) continue;
                const double amplitude = lit * heard / std::max(distance, nearest) * std::exp(-nepers * (std::max(sent, 0.0) + distance)) * clearance(a.obstacles, element.position, p);
                if (amplitude == 0.0) continue;
                const double tau = (sent + distance) / c + scatterer.delay + a.delayOf(i);
                const double turns = a.pulse.frequency * tau;
                const Complex phased = std::polar(amplitude, -2.0 * pi * (turns - std::floor(turns)));
                const auto first = static_cast<std::ptrdiff_t>(std::ceil((tau - reach - a.sampling.start) * a.sampling.rate));
                const auto last = static_cast<std::ptrdiff_t>(std::floor((tau + reach - a.sampling.start) * a.sampling.rate));
                auto* samples = channels.iq.data() + (e * a.probe.elements.size() + i) * static_cast<std::size_t>(channels.samples);
                for (auto n = std::max<std::ptrdiff_t>(first, 0); n <= std::min<std::ptrdiff_t>(last, channels.samples - 1); ++n)
                    samples[n] += phased * a.pulse.envelope(a.sampling.start + static_cast<double>(n) / a.sampling.rate - tau);
            }
        }
    }
    return channels;
}

// ---------------------------------------------------------------- forming an image

/// How the delayed samples of a point are combined.
enum class Algorithm : std::uint8_t {
    das,   ///< Delay and sum.
    dmas,  ///< Delay, multiply and sum, in baseband: the sum of the products of every pair, of the dimension of an amplitude.
    cf,    ///< Delay and sum, weighted by the coherence factor.
    pcf,   ///< Delay and sum, weighted by the coherence of the phases alone.
    slsc,  ///< Short-lag spatial coherence: how alike neighbouring elements hear, whatever the amplitude.
};
enum class Window : std::uint8_t { boxcar, hann, hamming, tukey, blackman };

struct BeamSpec {
    Algorithm algorithm{Algorithm::das};
    Window window{Window::hann};
    double fNumber{1.5};      ///< An element is used for the points it sees within atan(1 / 2F) of its axis; 0: for all.
    double soundSpeed{1540};  ///< The one the image is formed with, which may not be the medium's.
    double gamma{1.0};        ///< Exponent of the phase coherence.
    int lags{8};              ///< Of the short-lag coherence, in elements.
};

/// The weight of an element at `u`, from 0 on its axis to 1 at the edge of what it is used for.
[[nodiscard]] inline double weight(Window window, double u) {
    switch (window) {
        case Window::boxcar: return 1.0;
        case Window::hann: return 0.5 + 0.5 * std::cos(pi * u);
        case Window::hamming: return 0.54 + 0.46 * std::cos(pi * u);
        case Window::tukey: return u < 0.5 ? 1.0 : 0.5 + 0.5 * std::cos(pi * (u - 0.5) / 0.5);
        case Window::blackman: return 0.42 + 0.5 * std::cos(pi * u) + 0.08 * std::cos(2.0 * pi * u);
    }
    return 1.0;
}

/// Whether neighbours by index are neighbours in space, which the short-lag coherence needs.
[[nodiscard]] constexpr Algorithm allowed(Algorithm wanted, const Probe& probe) { return wanted == Algorithm::slsc && probe.columns < 2 ? Algorithm::das : wanted; }

/// The amplitude of the image at `p`, formed from the first `eventsUsed` transmits.
[[nodiscard]] inline double beamform(const Acquisition& a, const Channels& channels, const BeamSpec& spec, const Vec3& p, int eventsUsed) {
    const auto elements = a.probe.elements.size();
    const double c = spec.soundSpeed, rate = a.sampling.rate, twoF = 2.0 * spec.fNumber;
    const auto algorithm = allowed(spec.algorithm, a.probe);
    Complex sum{}, roots{}, squares{}, phases{};
    double weights = 0.0, rootWeights = 0.0, power = 0.0, coherence = 0.0;
    std::vector<Complex> held(elements);
    std::vector<char> valid(elements);
    const int used = std::clamp(eventsUsed, 0, channels.events);
    for (int e = 0; e < used; ++e) {
        const double sent = path(a.events[static_cast<std::size_t>(e)], a.probe.centre, p);
        std::ranges::fill(valid, char{0});
        for (std::size_t i = 0; i < elements; ++i) {
            const auto& element = a.probe.elements[i];
            const Vec3 toward = p - element.position;
            const double distance = length(toward), depth = dot(toward, element.normal);
            if (depth <= 0.0) continue;
            const double u = std::sqrt(std::max(distance * distance - depth * depth, 0.0)) * twoF / depth;
            if (u >= 1.0) continue;
            const double tau = (sent + distance) / c;
            const double at = (tau - a.sampling.start) * rate;
            if (at < 0.0 || at >= static_cast<double>(channels.samples - 1)) continue;
            const auto n = static_cast<std::size_t>(at);
            const double part = at - static_cast<double>(n);
            const auto samples = channels.of(e, static_cast<int>(i));
            const double turns = a.pulse.frequency * tau;
            const Complex x = (samples[n] * (1.0 - part) + samples[n + 1] * part) * std::polar(1.0, 2.0 * pi * (turns - std::floor(turns)));
            const double w = weight(spec.window, u), size = std::abs(x);
            sum += w * x;
            weights += w;
            power += w * size * size;
            if (size > 0.0) {
                const Complex unit = x / size;
                phases += w * unit;
                const Complex root = std::sqrt(w * size) * unit;
                roots += root;
                squares += root * root;
            }
            rootWeights += std::sqrt(w);
            held[i] = x;
            valid[i] = 1;
        }
        if (algorithm == Algorithm::slsc) {
            const auto columns = static_cast<std::size_t>(std::max(a.probe.columns, 1));
            const int lags = std::clamp(spec.lags, 1, 32);
            double total = 0.0;
            for (std::size_t m = 1; m <= static_cast<std::size_t>(lags); ++m) {
                double alike = 0.0, first = 0.0, second = 0.0;
                for (std::size_t i = 0; i + m < elements; ++i) {
                    const std::size_t j = i + m;
                    if (valid[i] == 0 || valid[j] == 0 || i / columns != j / columns) continue;
                    alike += (held[i] * std::conj(held[j])).real();
                    first += std::norm(held[i]);
                    second += std::norm(held[j]);
                }
                if (first * second > 0.0) total += alike / std::sqrt(first * second);
            }
            coherence += total / lags;
        }
    }
    if (weights <= 0.0) return 0.0;
    const double das = std::abs(sum) / weights;
    switch (algorithm) {
        case Algorithm::das: return das;
        case Algorithm::dmas: {
            const double pairs = 0.5 * (rootWeights * rootWeights - weights);
            return pairs > 0.0 ? std::abs(0.5 * (roots * roots - squares)) / pairs : 0.0;
        }
        case Algorithm::cf: return power > 0.0 ? das * std::norm(sum) / (weights * power) : 0.0;
        case Algorithm::pcf: return das * std::pow(std::abs(phases) / weights, spec.gamma);
        case Algorithm::slsc: return used > 0 ? std::max(coherence / used, 0.0) : 0.0;
    }
    return das;
}

}  // namespace beamformers
