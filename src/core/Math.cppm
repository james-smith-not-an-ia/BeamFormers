// Vectors of space, in metres: x across the probe, y in elevation, z into the medium.
export module beamformers:math;

import std;

export namespace beamformers {

inline constexpr double pi = std::numbers::pi;

struct Vec3 {
    double x{0}, y{0}, z{0};

    constexpr Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    constexpr Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    constexpr Vec3 operator*(double s) const { return {x * s, y * s, z * s}; }
    constexpr Vec3 operator/(double s) const { return {x / s, y / s, z / s}; }
    constexpr Vec3& operator+=(const Vec3& o) { return *this = *this + o; }
    constexpr bool operator==(const Vec3&) const = default;
};

[[nodiscard]] constexpr double dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
[[nodiscard]] constexpr Vec3 cross(const Vec3& a, const Vec3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
[[nodiscard]] inline double length(const Vec3& a) { return std::sqrt(dot(a, a)); }
[[nodiscard]] inline Vec3 normalized(const Vec3& a) {
    const double size = length(a);
    return size > 0.0 ? a / size : Vec3{0, 0, 1};
}

/// Numbers that are the same at each run, on every machine: what a scene is made of depends on its seed alone.
class Random {
   public:
    explicit constexpr Random(std::uint64_t seed) : state(seed * 0x9e3779b97f4a7c15ULL + 0x632be59bd9b4e019ULL) {}

    constexpr std::uint64_t next() {
        std::uint64_t z = (state += 0x9e3779b97f4a7c15ULL);
        z = (z ^ (z >> 30U)) * 0xbf58476d1ce4e5b9ULL;
        z = (z ^ (z >> 27U)) * 0x94d049bb133111ebULL;
        return z ^ (z >> 31U);
    }
    /// In [0, 1).
    constexpr double uniform() { return static_cast<double>(next() >> 11U) * 0x1.0p-53; }
    constexpr double between(double low, double high) { return low + (high - low) * uniform(); }
    /// Of mean 0 and deviation 1.
    double normal() {
        const double u = std::max(uniform(), 1.0e-300), v = uniform();
        return std::sqrt(-2.0 * std::log(u)) * std::cos(2.0 * pi * v);
    }

   private:
    std::uint64_t state;
};

[[nodiscard]] constexpr double decibels(double amplitude) { return 20.0 * std::log10(std::max(amplitude, 1.0e-30)); }
[[nodiscard]] inline double fromDecibels(double db) { return std::pow(10.0, db / 20.0); }

}  // namespace beamformers
