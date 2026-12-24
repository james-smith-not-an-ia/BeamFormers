#include "Backend.hpp"

import std;
import beamformers;
import beamformers.engine;

// Backend belongs to no module: what it declares is defined in a unit that belongs to none either.
namespace beamformers::app {

namespace {

class EngineBackend final : public Backend {
   public:
    std::string start(const std::string& device, ShowScene show) override {
        if (!show) return studio.start(device, {});
        return studio.start(device, [give = std::move(show)](const engine::FinishedImage& image, std::function<void()> released) {
            return give({image.width, image.height, image.pixels, image.stride, formatOf(image.format), planesOf(image.planes)}, std::move(released));
        });
    }
    void stop() override { studio.stop(); }
    void resize(std::uint32_t width, std::uint32_t height, double ratio) override { studio.resize(width, height, static_cast<float>(ratio)); }
    void redraw() override { studio.redraw(); }

    std::vector<ImageFormat> sharedFormats(const std::vector<ImageFormat>& accepted) override {
        std::vector<engine::SharedFormat> asked;
        for (const auto& format : accepted) asked.push_back({format.fourcc, format.modifier});
        std::vector<ImageFormat> common;
        for (const auto& format : studio.device().sharedFormats(asked)) common.push_back(formatOf(format));
        return common;
    }
    std::string probe(const ImageFormat& format, SceneProbe& made) override {
        auto probe = studio.device().probe({format.fourcc, format.modifier});
        if (!probe) return probe.error();
        made = {{probe->width, probe->height, nullptr, 0, format, planesOf(probe->planes)}, probe->colour, std::move(probe->released)};
        return {};
    }
    void share(const ImageFormat& format) override { studio.device().share(engine::SharedFormat{format.fourcc, format.modifier}); }

    void pointerDown(double x, double y, int button) override { studio.pointerDown(x, y, button); }
    void pointerMove(double x, double y) override { studio.pointerMove(x, y); }
    void pointerUp() override { studio.pointerUp(); }
    void wheel(double x, double y, double amount) override { studio.wheel(x, y, amount); }

    bool set(const std::string& key, double value) override { return studio.set(key, value); }
    bool open(const std::string& scene) override { return studio.open(scene); }
    void home() override { studio.home(); }
    void insets(double left, double top, double right, double bottom) override {
        if (std::isfinite(left + top + right + bottom)) studio.insets(std::max(left, 0.0), std::max(top, 0.0), std::max(right, 0.0), std::max(bottom, 0.0));
    }
    void scope(float x, float y, float width, float height) override {
        if (std::isfinite(x + y + width + height)) studio.scope(x, y, std::max(width, 0.0F), std::max(height, 0.0F));
    }
    void panels(const std::vector<float>& list) override {
        constexpr std::size_t fields = 8;
        std::vector<engine::Panel> glass;
        for (std::size_t i = 0; i + fields <= list.size(); i += fields) {
            if (!std::ranges::all_of(std::span{list}.subspan(i, fields), [](float value) { return std::isfinite(value); })) continue;
            engine::Panel panel;
            panel.x = list[i];
            panel.y = list[i + 1];
            panel.width = list[i + 2];
            panel.height = list[i + 3];
            panel.radius = list[i + 4];
            panel.blur = list[i + 5];
            panel.tint = list[i + 6];
            panel.opacity = std::clamp(list[i + 7], 0.0F, 1.0F);
            glass.push_back(panel);
        }
        studio.panels(std::move(glass));
    }

    std::string catalog() override { return describeCatalog(); }
    std::string state() override { return studio.describe(); }
    std::string status() override { return studio.status(); }
    bool settled() override { return studio.settled(); }
    std::string savePicture(const std::string& path) override {
        const auto saved = studio.savePicture(path);
        return saved ? std::string{} : saved.error();
    }
    std::string writePicture(const std::string& path, std::uint32_t width, std::uint32_t height, const std::uint8_t* bgra) override {
        std::vector<std::uint8_t> rgba(bgra, bgra + std::size_t{width} * height * 4);
        for (std::size_t i = 0; i < rgba.size(); i += 4) {
            std::swap(rgba[i], rgba[i + 2]);
            rgba[i + 3] = 255;
        }
        const auto written = writePng(path, width, height, rgba);
        return written ? std::string{} : written.error();
    }

    std::string verify(const std::string& device, const std::string& scene, const std::vector<std::pair<std::string, double>>& settings, bool& passed) override {
        // Floats against doubles, and decibels kept in halves: a tenth of a decibel is what they may differ by.
        constexpr double tolerance = 0.25;
        std::string report;
        passed = true;
        for (const auto& preset : presets()) {
            if (!scene.empty() && scene != preset.id) continue;
            const auto verdict = studio.verify(device, preset.id, settings, 300);
            if (!verdict) {
                passed = false;
                report += std::format("{:<12} {}\n", preset.id, verdict.error());
                continue;
            }
            const bool close = verdict->points > 0 && verdict->worst <= tolerance;
            passed = passed && close;
            report += std::format("{:<12} {:>4} points   worst {:.3f} dB   mean {:.4f} dB   device {:.2f} s   reference {:.2f} s   {}\n", verdict->scene, verdict->points, verdict->worst,
                                  verdict->mean, verdict->seconds, verdict->reference, close ? "ok" : "DIFFERS");
        }
        if (report.empty()) {
            passed = false;
            report = "no such scene: " + scene + "\n";
        }
        return std::format("{}\n{}", studio.device().deviceName(), report);
    }

   private:
    [[nodiscard]] static ImageFormat formatOf(const engine::SharedFormat& format) { return {format.fourcc, format.modifier}; }
    [[nodiscard]] static std::vector<ImagePlane> planesOf(std::span<const engine::SharedPlane> planes) {
        std::vector<ImagePlane> list;
        for (const auto& plane : planes) list.push_back({plane.descriptor, plane.offset, plane.stride});
        return list;
    }

    engine::Studio studio;
};

}  // namespace

std::unique_ptr<Backend> Backend::create() { return std::make_unique<EngineBackend>(); }

}  // namespace beamformers::app
