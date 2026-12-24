#pragma once
// What the window and the interface see of the engine: ordinary C++, without a module. The unit that includes WebFront is
// compiled apart from the modules, and this header is the only bridge.
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace beamformers::app {

/// How an image the device shares is laid out: a DRM fourcc and its modifier.
struct ImageFormat {
    std::uint32_t fourcc{0};
    std::uint64_t modifier{0};
};
struct ImagePlane {
    int descriptor{-1};
    std::uint32_t offset{0}, stride{0};
};
/// An image of the engine: pixels in memory (B, G, R, A), or planes of a DMA-BUF when `pixels` is null.
struct SceneImage {
    std::uint32_t width{0}, height{0};
    const std::uint8_t* pixels{nullptr};
    std::size_t stride{0};
    ImageFormat format{};
    std::vector<ImagePlane> planes{};
};
/// Shows an image. Pixels are valid during the call. `released` is to be called once a shared image is no longer read, from
/// any thread; not at all if the answer is false: the image was refused.
using ShowScene = std::function<bool(const SceneImage& image, std::function<void()> released)>;

/// A small shared image of one colour, to check that the window reads it right.
struct SceneProbe {
    SceneImage image{};
    std::uint32_t colour{0};  ///< B, G, R, A, from the lowest byte.
    std::function<void()> released{};
};

class Backend {
   public:
    Backend() = default;
    Backend(const Backend&) = delete;
    Backend& operator=(const Backend&) = delete;
    virtual ~Backend() = default;

    [[nodiscard]] static std::unique_ptr<Backend> create();

    /// Empty when the engine runs, else why it cannot. It draws once resize() gave it a size.
    [[nodiscard]] virtual std::string start(const std::string& device, ShowScene show) = 0;
    virtual void stop() = 0;
    virtual void resize(std::uint32_t width, std::uint32_t height, double ratio) = 0;
    /// Shows the image again: the window lost it, or refused it.
    virtual void redraw() = 0;

    /// Those of `accepted` in which the device can share its images, the best first.
    [[nodiscard]] virtual std::vector<ImageFormat> sharedFormats(const std::vector<ImageFormat>& accepted) = 0;
    /// Empty, or why the device cannot share an image in this format.
    [[nodiscard]] virtual std::string probe(const ImageFormat& format, SceneProbe& made) = 0;
    /// From now on the images are shared in this format. They are copied otherwise.
    virtual void share(const ImageFormat& format) = 0;

    // Gestures over the scene, in pixels of the image. Button 1 moves the plane or turns the volume, another one moves what
    // can be moved in the scene.
    virtual void pointerDown(double x, double y, int button) = 0;
    virtual void pointerMove(double x, double y) = 0;
    virtual void pointerUp() = 0;
    virtual void wheel(double x, double y, double steps) = 0;

    // Commands of the page. False: no such thing.
    virtual bool set(const std::string& key, double value) = 0;
    virtual bool open(const std::string& scene) = 0;
    virtual void home() = 0;
    /// What the panels of the page leave free of the window, in pixels from each side.
    virtual void insets(double left, double top, double right, double bottom) = 0;
    /// Where the page shows the channel data, in pixels.
    virtual void scope(float x, float y, float width, float height) = 0;
    /// Glass panels, eight numbers each: x, y, width, height, radius, blur, tint, opacity; in CSS pixels.
    virtual void panels(const std::vector<float>& list) = 0;

    // What the page shows, as JSON.
    [[nodiscard]] virtual std::string catalog() = 0;
    [[nodiscard]] virtual std::string state() = 0;
    [[nodiscard]] virtual std::string status() = 0;

    [[nodiscard]] virtual bool settled() = 0;
    /// Writes what is looked at as a PNG, without the page. Empty once it is written, else why it is not.
    [[nodiscard]] virtual std::string savePicture(const std::string& path) = 0;
    /// Writes pixels (B, G, R, A) as a PNG, whatever they show.
    [[nodiscard]] virtual std::string writePicture(const std::string& path, std::uint32_t width, std::uint32_t height, const std::uint8_t* bgra) = 0;

    /// Compares what the shaders compute for a scene, or for all with an empty name, with the reference on the processor. The
    /// engine must not be started. `settings` change each scene once it is open. Returns a report, and in `passed` whether every scene is within the tolerance.
    [[nodiscard]] virtual std::string verify(const std::string& device, const std::string& scene, const std::vector<std::pair<std::string, double>>& settings, bool& passed) = 0;
};

}  // namespace beamformers::app
