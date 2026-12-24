// What the sound goes through, and the pulse that goes through it.
export module beamformers:medium;

import std;
import :math;

export namespace beamformers {

struct Medium {
    double soundSpeed{1540.0};   ///< m/s.
    double attenuation{0.5};     ///< dB per cm and per MHz, one way.
    double noise{-60.0};         ///< Level of the electronic noise of a channel, dB under the echo of the reference.

    /// The part of an amplitude left after `distance` metres at `frequency`.
    [[nodiscard]] double remains(double distance, double frequency) const { return std::exp(-nepers(frequency) * distance); }
    /// Nepers per metre at `frequency`.
    [[nodiscard]] double nepers(double frequency) const { return attenuation * 100.0 * (frequency * 1.0e-6) * std::numbers::ln10 / 20.0; }
};

/// A pulse of Gaussian envelope: its spectrum is `bandwidth * frequency` wide at -6 dB.
struct Pulse {
    double frequency{5.0e6};
    double sigma{0};  ///< Deviation of the envelope, s.

    [[nodiscard]] static Pulse of(double frequency, double bandwidth) {
        // exp(-(f / sf)^2 / 2) is one half at half the width: sf = width / (2 sqrt(2 ln 2)); and st = 1 / (2 pi sf).
        const double sf = std::max(bandwidth, 0.05) * frequency / (2.0 * std::sqrt(2.0 * std::numbers::ln2));
        return {frequency, 1.0 / (2.0 * pi * sf)};
    }
    /// Beyond it on each side the envelope is under -52 dB, and taken as nothing.
    [[nodiscard]] double reach() const { return 3.5 * sigma; }
    [[nodiscard]] double envelope(double time) const { return std::abs(time) > reach() ? 0.0 : std::exp(-0.5 * (time / sigma) * (time / sigma)); }
};

}  // namespace beamformers
