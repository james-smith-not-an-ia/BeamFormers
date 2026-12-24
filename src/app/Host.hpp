#pragma once
// The application: the window, the page over it, the engine under it.
#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace beamformers::app {

struct Options {
    std::uint32_t width{1440}, height{900};
    std::string device{};              ///< A part of the name of the Vulkan device to use.
    std::filesystem::path ui{};        ///< Serve the page from this folder instead of the one embedded (development).
    std::string open{};                ///< The scene to start on, "ring" for instance.
    std::vector<std::pair<std::string, double>> settings{};  ///< Settings changed after it, by their key.
    std::filesystem::path shot{};      ///< Write the window as a PNG once the image is complete, then leave.
    bool page{true};                   ///< False: the interface starts hidden; with `shot`, there is no window at all.
    double seconds{0};                 ///< Leave after that long; 0: when the window closes.
    bool status{false};                ///< Print what the engine says of its work when leaving.
    bool verify{false};                ///< Compare the shaders with the reference, then leave.
    std::string verified{};            ///< The scene to compare; every scene when empty.
};

/// Runs until the window closes. Returns the status of the program.
int run(const Options& options);

}  // namespace beamformers::app
