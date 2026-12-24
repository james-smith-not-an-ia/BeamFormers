// The Vulkan device and the passes of a frame: the echoes by a compute shader, the image formed from them by another, what
// is looked at by a third, then the blur under the glass of the page and the composition the window shows under its page.
// It decides nothing: a FramePlan says what a frame is made of.
export module beamformers.engine:renderer;

import std;
import beamformers;

export namespace beamformers::engine {

/// How a shared image is laid out: a DRM fourcc and its modifier.
struct SharedFormat {
    std::uint32_t fourcc{0};
    std::uint64_t modifier{0};
    bool operator==(const SharedFormat&) const = default;
};
struct SharedPlane {
    int descriptor{-1};
    std::uint32_t offset{0}, stride{0};
};

/// A finished image, for the window: in memory, or left on the device and shared as a DMA-BUF.
struct FinishedImage {
    std::uint32_t width{0}, height{0};
    const std::uint8_t* pixels{nullptr};  ///< B, G, R, A, valid during the call; null when the image is shared.
    std::size_t stride{0};
    SharedFormat format{};
    std::span<const SharedPlane> planes{};
};
/// Takes an image. `released` is called once a shared image is no longer read, from any thread; not at all if the answer
/// is false: the image was refused.
using ShowImage = std::function<bool(const FinishedImage& image, std::function<void()> released)>;

/// A small shared image of one colour, which proves that whoever takes it reads it right.
struct SharedProbe {
    std::uint32_t width{0}, height{0};
    SharedFormat format{};
    std::vector<SharedPlane> planes;
    std::uint32_t colour{0};  ///< B, G, R, A, from the lowest byte.
    std::function<void()> released;
};

/// A panel of the page under which the scene shows through glass; in CSS pixels.
struct Panel {
    float x{0}, y{0}, width{0}, height{0};
    float radius{0}, blur{1}, tint{0.5F}, opacity{1};
    float red{0.02F}, green{0.035F}, blue{0.07F};
};

/// What the pipelines of a frame are compiled for.
struct Kinds {
    int algorithm{0};
    bool pointSource{false};
    int window{1};
    auto operator<=>(const Kinds&) const = default;
};

/// Forms slabs [first, end) of the draft or of the refined image.
struct BeamPass {
    bool refined{false};
    std::uint32_t first{0}, end{0};
};

struct FramePlan {
    GpuFrame frame{};
    Kinds kinds{};
    std::span<const GpuElement> elements{};      ///< The probe, when it changed.
    std::span<const GpuScatterer> scatterers{};  ///< What echoes, when it changed.
    std::array<std::uint32_t, 3> volume{1, 1, 1};  ///< The size of the refined grid: the images are made for it.
    std::size_t channelSamples{0};                 ///< Transmits times elements times samples.
    std::optional<std::pair<int, int>> simulate;   ///< The transmits [first, end) whose echoes are computed.
    bool newEchoes{false};                         ///< The echoes are of another scene: their peak starts again.
    std::optional<BeamPass> draft, refine;
    bool newDraft{false}, newRefined{false};  ///< Their peaks start again.
    bool view{false};                         ///< What is looked at is drawn again, at this size.
    std::uint32_t viewWidth{0}, viewHeight{0};
    std::span<const Panel> panels{};
    float pixelRatio{1};
    double seconds{0};
    bool show{true};  ///< False: the window is not given the image.
};

/// What a frame took, in milliseconds, and the peaks it left.
struct Timing {
    double simulate{0}, beamform{0}, view{0}, total{0};
    bool missed{false};  ///< The image was to be shown, and every shared image was still being read.
    float draftPeak{0}, refinedPeak{0};
};

/// A picture read back from the engine: R, G, B, A.
struct Picture {
    std::uint32_t width{0}, height{0};
    std::vector<std::uint8_t> rgba;
};

class Renderer {
   public:
    Renderer();
    ~Renderer();
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    /// Empty when the engine can run, else why it cannot. Each image is given to `show`, on the thread that renders.
    [[nodiscard]] std::string start(std::string_view preferredDevice, ShowImage show);

    /// Those of `accepted` in which this device can share what it draws, the best first.
    [[nodiscard]] std::vector<SharedFormat> sharedFormats(std::span<const SharedFormat> accepted);
    [[nodiscard]] std::expected<SharedProbe, std::string> probe(const SharedFormat& format);
    /// From now on the images are shared in this format; without one they are read back into memory.
    void share(std::optional<SharedFormat> format);

    [[nodiscard]] std::string deviceName() const;
    /// True for a device that computes on the processor: it affords far less.
    [[nodiscard]] bool software() const;

    /// The size of the window changed: the next frame makes its images again.
    void resize(std::uint32_t width, std::uint32_t height);
    /// The size the frames are drawn at; 0 by 0 while the window has none.
    [[nodiscard]] std::expected<std::pair<std::uint32_t, std::uint32_t>, std::string> extent();

    void setPalette(std::span<const std::uint8_t> rgba);

    /// Draws and shows a frame; returns what it took. With `picture`, the composed image is also read.
    [[nodiscard]] std::expected<Timing, std::string> render(const FramePlan& plan, Picture* picture = nullptr);

    /// The image formed, in decibels, voxel after voxel (x first, then y, then z), of the size it was last formed at.
    [[nodiscard]] std::expected<std::vector<float>, std::string> readImage(bool refined);

   private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

}  // namespace beamformers::engine
