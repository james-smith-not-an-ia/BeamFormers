#include "Host.hpp"

#include <charconv>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

constexpr std::string_view usage = R"(BeamFormers: explore how arrays of ultrasound transducers form images, in a plane, in a volume and in time.

  beamformers [options]

  --open <scene>               start on a scene: plane-waves, resolution, sector, convex, ring, shadow, aberration,
                               echo, matrix, spiral, heart, bubbles
  --set <key>=<value>          change a setting of the scene, for instance --set algorithm=2 (may be repeated)
  --size <width>x<height>      size of the window (1440x900)
  --device <name>              use the Vulkan device whose name contains this
  --shot <file.png>            write the window as a PNG once the image is complete, then leave
  --no-ui                      hide the interface; with --shot, draw without any window
  --seconds <n>                leave after that long
  --status                     print what the engine says of its work when leaving, as JSON
  --verify [scene]             compare what the shaders compute with the reference on the processor, then leave
  --ui <folder>                serve the page from this folder (development)
  --version, --help
)";

beamformers::app::Options parse(int argc, char** argv) {
    beamformers::app::Options options;
    for (int i = 1; i < argc; ++i) {
        const std::string_view argument = argv[i];
        const auto value = [&]() -> std::string {
            if (++i >= argc) throw std::invalid_argument(std::string(argument) + " needs a value");
            return argv[i];
        };
        if (argument == "--open") {
            options.open = value();
        } else if (argument == "--set") {
            const auto text = value();
            const auto equals = text.find('=');
            if (equals == std::string::npos || equals == 0) throw std::invalid_argument("--set is written key=value");
            std::size_t read = 0;
            const double number = std::stod(text.substr(equals + 1), &read);
            if (read != text.size() - equals - 1) throw std::invalid_argument("--set is written key=value, the value a number");
            options.settings.emplace_back(text.substr(0, equals), number);
        } else if (argument == "--size") {
            const auto text = value();
            const char* end = text.data() + text.size();
            const auto first = std::from_chars(text.data(), end, options.width);
            if (first.ec != std::errc{} || first.ptr == end || *first.ptr != 'x') throw std::invalid_argument("--size is written 1440x900");
            const auto second = std::from_chars(first.ptr + 1, end, options.height);
            if (second.ec != std::errc{} || second.ptr != end || options.width < 64 || options.height < 64 || options.width > 16384 || options.height > 16384)
                throw std::invalid_argument("--size is written 1440x900");
        } else if (argument == "--device") {
            options.device = value();
        } else if (argument == "--shot") {
            options.shot = value();
        } else if (argument == "--no-ui") {
            options.page = false;
        } else if (argument == "--seconds") {
            options.seconds = std::stod(value());
        } else if (argument == "--ui") {
            options.ui = value();
        } else if (argument == "--status") {
            options.status = true;
        } else if (argument == "--verify") {
            options.verify = true;
            if (i + 1 < argc && argv[i + 1][0] != '-') options.verified = argv[++i];
        } else {
            throw std::invalid_argument("unknown option " + std::string(argument));
        }
    }
    return options;
}

}  // namespace

int main(int argc, char** argv) {
    try {
        for (int i = 1; i < argc; ++i) {
            const std::string_view argument = argv[i];
            if (argument == "--help" || argument == "-h") {
                std::cout << usage;
                return 0;
            }
            if (argument == "--version") {
                std::cout << "BeamFormers " BEAMFORMERS_VERSION "\n";
                return 0;
            }
        }
        return beamformers::app::run(parse(argc, argv));
    } catch (const std::invalid_argument& error) {
        std::cerr << "BeamFormers: " << error.what() << "\n\n" << usage;
        return 2;
    } catch (const std::exception& error) {
        std::cerr << "BeamFormers: " << error.what() << '\n';
        return 1;
    }
}
