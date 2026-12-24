module;
#include "VulkanApi.hpp"

#include "Shaders.hpp"

#if !defined(_WIN32)
#include <unistd.h>
#endif
module beamformers.engine;

import std;
import beamformers;

namespace beamformers::engine {

namespace {

constexpr VkFormat sceneFormat = VK_FORMAT_R16G16B16A16_SFLOAT;  // of what is looked at, and of the image formed: decibels in halves
constexpr VkFormat shownFormat = VK_FORMAT_B8G8R8A8_UNORM;       // as windows take images; the colours are encoded by the shader
constexpr std::size_t maxPanels = 16;
constexpr std::uint32_t run = 128;  // samples an invocation of the echo simulator fills: RUN of shaders/simulate.comp

struct Image {
    VkImage image{VK_NULL_HANDLE};
    VkDeviceMemory memory{VK_NULL_HANDLE};
    VkImageView view{VK_NULL_HANDLE};
    std::uint32_t width{0}, height{0}, depth{1};
};

struct Buffer {
    VkBuffer buffer{VK_NULL_HANDLE};
    VkDeviceMemory memory{VK_NULL_HANDLE};
    void* mapped{nullptr};
    VkDeviceSize size{0};
};

/// An image whose memory another process, or another device, reads as a DMA-BUF.
struct SharedImage {
    Image image{};
    VkFramebuffer framebuffer{VK_NULL_HANDLE};
    SharedFormat format{};
    int descriptor{-1};
    std::vector<SharedPlane> planes;
    std::shared_ptr<std::atomic<bool>> read = std::make_shared<std::atomic<bool>>(false);  // by whoever was given it
};

/// Told when a shared image comes back. It outlives the engine: an image may be released after it.
struct Returns {
    std::mutex mutex;
    std::condition_variable changed;
};

// The DRM names of blue, green, red, alpha in memory, and of the same without a meaning for alpha.
constexpr std::uint32_t fourccArgb = 0x34325241, fourccXrgb = 0x34325258;
constexpr std::size_t maxShared = 4;

/// The block of shaders/compose.frag.
struct ComposeBlock {
    std::array<float, 4> window{};
    std::array<float, 4> source{};
    std::array<float, 4> counts{};
    std::array<std::array<float, 4>, maxPanels * 3> panels{};
};

struct BlurStep {
    std::array<float, 4> area{};
    std::array<float, 4> kind{};
};

std::string failed(std::string_view what, VkResult result) { return std::format("{} failed ({})", what, static_cast<int>(result)); }

/// A half float, as the device wrote it.
float fromHalf(std::uint16_t half) {
    const std::uint32_t sign = (half & 0x8000U) << 16U, exponent = (half >> 10U) & 0x1fU, fraction = half & 0x3ffU;
    if (exponent == 0) return std::bit_cast<float>(sign) + (sign != 0U ? -1.0F : 1.0F) * static_cast<float>(fraction) * 0x1.0p-24F;
    if (exponent == 31) return std::bit_cast<float>(sign | 0x7f800000U | (fraction << 13U));
    return std::bit_cast<float>(sign | ((exponent + 112U) << 23U) | (fraction << 13U));
}

}  // namespace

/// How long a fence is waited for, in nanoseconds. Work in progress ends: only a lost device takes a minute.
inline constexpr std::uint64_t patience = 60'000'000'000ULL;

struct Renderer::Impl {
    VulkanApi vk;
    VkInstance instance{VK_NULL_HANDLE};
    VkPhysicalDevice physical{VK_NULL_HANDLE};
    VkDevice device{VK_NULL_HANDLE};
    VkQueue queue{VK_NULL_HANDLE};
    std::uint32_t family{0};
    VkPhysicalDeviceMemoryProperties memory{};
    std::string name;
    bool cpu{false};
    VkQueryPool clock{VK_NULL_HANDLE};  // four times: around the echoes, the image and the view
    double tick{0};                     // milliseconds per unit of it; 0 when the device has no clock

    std::mutex queueMutex;   // the queue takes one submission at a time
    std::mutex uploadMutex;  // the upload pool and its staging buffer
    VkCommandPool framePool{VK_NULL_HANDLE}, uploadPool{VK_NULL_HANDLE};
    VkCommandBuffer frameCommands{VK_NULL_HANDLE}, uploadCommands{VK_NULL_HANDLE};
    VkFence frameFence{VK_NULL_HANDLE}, uploadFence{VK_NULL_HANDLE};

    std::uint32_t width{0}, height{0};
    std::uint32_t wantedWidth{0}, wantedHeight{0};
    std::atomic<bool> stale{true};

    VkRenderPass sharedPass{VK_NULL_HANDLE}, picturePass{VK_NULL_HANDLE};
    VkSampler linear{VK_NULL_HANDLE};
    VkDescriptorPool pool{VK_NULL_HANDLE};
    VkDescriptorSetLayout engineLayout{VK_NULL_HANDLE}, blurLayout{VK_NULL_HANDLE}, composeLayout{VK_NULL_HANDLE};
    VkPipelineLayout enginePipelineLayout{VK_NULL_HANDLE}, blurPipelineLayout{VK_NULL_HANDLE}, composePipelineLayout{VK_NULL_HANDLE};
    VkShaderModule simulateCode{VK_NULL_HANDLE}, beamformCode{VK_NULL_HANDLE}, viewCode{VK_NULL_HANDLE};
    VkPipeline blur{VK_NULL_HANDLE}, compose{VK_NULL_HANDLE};
    // Compiled when first used: the echo simulator and the view for each kind of wave, a beamformer for each combination.
    std::array<VkPipeline, 2> simulators{}, viewers{};
    std::map<Kinds, VkPipeline> beamformers;
    // [0] forms the draft, [1] the refined image; the blur goes scene, half, quarter, eighth, glass.
    std::array<VkDescriptorSet, 2> engineSets{};
    std::array<VkDescriptorSet, 4> blurSets{};
    VkDescriptorSet composeSet{VK_NULL_HANDLE};

    Image scene, half, quarter, eighth, glass, palette, pictureImage;
    std::array<Image, 2> volumes{};                       // the draft, in a corner of its image, and the refined image
    std::array<std::array<std::uint32_t, 3>, 2> formed{};  // the size each was last formed at
    VkFramebuffer pictureFramebuffer{VK_NULL_HANDLE};
    Buffer frameBlock, composeBlock, staging, readback, elementsBuffer, scatterersBuffer, channels, stats;
    float viewU{1}, viewV{1};  // the part of the scene's image that is drawn
    // Each finished image is given to `show`.
    ShowImage show;
    bool canShare{false}, foreignQueue{false};
    std::mutex sharedMutex;  // what follows
    std::optional<SharedFormat> sharing;
    std::vector<std::unique_ptr<SharedImage>> sharedImages;   // of the size and format of now
    std::vector<std::unique_ptr<SharedImage>> formerImages;  // of another, while they are still read
    std::shared_ptr<Returns> returns = std::make_shared<Returns>();

    ~Impl() { release(); }

    // ---------------------------------------------------------------- resources

    // ---------------------------------------------------------------- resources

    [[nodiscard]] std::optional<std::uint32_t> findMemory(std::uint32_t allowed, VkMemoryPropertyFlags wanted) const {
        for (std::uint32_t i = 0; i < memory.memoryTypeCount; ++i)
            if ((allowed & (1U << i)) != 0U && (memory.memoryTypes[i].propertyFlags & wanted) == wanted) return i;
        return std::nullopt;
    }
    /// The first kind of memory that has what is wanted, else the first that is allowed.
    [[nodiscard]] std::uint32_t memoryType(std::uint32_t allowed, VkMemoryPropertyFlags wanted) const {
        return findMemory(allowed, wanted).value_or(static_cast<std::uint32_t>(std::countr_zero(allowed)));
    }

    /// An image of a plane, or with `d` a volume of that depth.
    [[nodiscard]] std::expected<Image, std::string> makeImage(std::uint32_t w, std::uint32_t h, VkFormat format, VkImageUsageFlags usage, std::uint32_t d = 0) {
        Image made{.width = w, .height = h, .depth = std::max(d, 1U)};
        const VkImageCreateInfo info{.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                                     .imageType = d != 0 ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D,
                                     .format = format,
                                     .extent = {w, h, std::max(d, 1U)},
                                     .mipLevels = 1,
                                     .arrayLayers = 1,
                                     .samples = VK_SAMPLE_COUNT_1_BIT,
                                     .tiling = VK_IMAGE_TILING_OPTIMAL,
                                     .usage = usage,
                                     .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
                                     .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED};
        if (const auto r = vk.vkCreateImage(device, &info, nullptr, &made.image); r != VK_SUCCESS) return std::unexpected(failed("vkCreateImage", r));
        VkMemoryRequirements needs{};
        vk.vkGetImageMemoryRequirements(device, made.image, &needs);
        const VkMemoryAllocateInfo allocation{.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                                              .allocationSize = needs.size,
                                              .memoryTypeIndex = memoryType(needs.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)};
        if (const auto r = vk.vkAllocateMemory(device, &allocation, nullptr, &made.memory); r != VK_SUCCESS) {
            destroy(made);
            return std::unexpected(failed("vkAllocateMemory", r));
        }
        vk.vkBindImageMemory(device, made.image, made.memory, 0);
        const VkImageViewCreateInfo view{.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                                         .image = made.image,
                                         .viewType = d != 0 ? VK_IMAGE_VIEW_TYPE_3D : VK_IMAGE_VIEW_TYPE_2D,
                                         .format = format,
                                         .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
        if (const auto r = vk.vkCreateImageView(device, &view, nullptr, &made.view); r != VK_SUCCESS) {
            destroy(made);
            return std::unexpected(failed("vkCreateImageView", r));
        }
        return made;
    }

    void destroy(Image& image) {
        if (image.view != VK_NULL_HANDLE) vk.vkDestroyImageView(device, image.view, nullptr);
        if (image.image != VK_NULL_HANDLE) vk.vkDestroyImage(device, image.image, nullptr);
        if (image.memory != VK_NULL_HANDLE) vk.vkFreeMemory(device, image.memory, nullptr);
        image = {};
    }

    /// Memory the processor sees, or with `visible` false memory of the device alone. What the processor reads back is wanted
    /// in its cache: elsewhere each read would go to the device.
    [[nodiscard]] std::expected<Buffer, std::string> makeBuffer(VkDeviceSize size, VkBufferUsageFlags usage, bool visible = true) {
        Buffer made{.size = size};
        const VkBufferCreateInfo info{.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = size, .usage = usage, .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
        if (const auto r = vk.vkCreateBuffer(device, &info, nullptr, &made.buffer); r != VK_SUCCESS) return std::unexpected(failed("vkCreateBuffer", r));
        VkMemoryRequirements needs{};
        vk.vkGetBufferMemoryRequirements(device, made.buffer, &needs);
        constexpr VkMemoryPropertyFlags seen = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        std::optional<std::uint32_t> kind;
        if (usage == VK_BUFFER_USAGE_TRANSFER_DST_BIT) kind = findMemory(needs.memoryTypeBits, seen | VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
        const VkMemoryAllocateInfo allocation{.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                                              .allocationSize = needs.size,
                                              .memoryTypeIndex = kind ? *kind : memoryType(needs.memoryTypeBits, visible ? seen : VkMemoryPropertyFlags{VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT})};
        if (const auto r = vk.vkAllocateMemory(device, &allocation, nullptr, &made.memory); r != VK_SUCCESS) {
            destroy(made);
            return std::unexpected(failed("vkAllocateMemory", r));
        }
        vk.vkBindBufferMemory(device, made.buffer, made.memory, 0);
        if (!visible) return made;
        if (const auto r = vk.vkMapMemory(device, made.memory, 0, size, 0, &made.mapped); r != VK_SUCCESS) {
            destroy(made);
            return std::unexpected(failed("vkMapMemory", r));
        }
        return made;
    }

    void destroy(Buffer& buffer) {
        if (buffer.buffer != VK_NULL_HANDLE) vk.vkDestroyBuffer(device, buffer.buffer, nullptr);
        if (buffer.memory != VK_NULL_HANDLE) vk.vkFreeMemory(device, buffer.memory, nullptr);
        buffer = {};
    }

    /// A buffer of at least `size` bytes, made again when the one there is too small. The device must not be using it.
    [[nodiscard]] std::expected<void, std::string> grow(Buffer& buffer, VkDeviceSize size, VkBufferUsageFlags usage, bool visible = true) {
        if (buffer.size >= size) return {};
        destroy(buffer);
        auto made = makeBuffer(std::max<VkDeviceSize>(size + size / 4, 4096), usage, visible);
        if (!made) return std::unexpected(made.error());
        buffer = *made;
        return {};
    }

    /// Runs commands at once and waits for them. The caller holds uploadMutex.
    template <typename Record>
    [[nodiscard]] std::expected<void, std::string> immediately(Record&& record) {
        const VkCommandBufferBeginInfo begin{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
        vk.vkBeginCommandBuffer(uploadCommands, &begin);
        record(uploadCommands);
        vk.vkEndCommandBuffer(uploadCommands);
        const VkSubmitInfo submit{.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &uploadCommands};
        vk.vkResetFences(device, 1, &uploadFence);
        {
            const std::scoped_lock lock{queueMutex};
            if (const auto r = vk.vkQueueSubmit(queue, 1, &submit, uploadFence); r != VK_SUCCESS) return std::unexpected(failed("vkQueueSubmit", r));
        }
        if (const auto r = vk.vkWaitForFences(device, 1, &uploadFence, VK_TRUE, patience); r != VK_SUCCESS) return std::unexpected(failed("vkWaitForFences", r));
        return {};
    }

    void transition(VkCommandBuffer commands, VkImage image, VkImageLayout from, VkImageLayout to) {
        const VkImageMemoryBarrier barrier{.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                                           .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
                                           .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
                                           .oldLayout = from,
                                           .newLayout = to,
                                           .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                           .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                           .image = image,
                                           .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
        vk.vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
    }

    /// Copies rows of four-byte pixels into a texture through the staging buffer. The caller holds uploadMutex.
    [[nodiscard]] std::expected<void, std::string> fill(Image& image, const std::uint8_t* pixels, std::size_t stride, VkImageLayout before) {
        const std::size_t row = std::size_t{image.width} * 4;
        if (auto grown = grow(staging, row * image.height, VK_BUFFER_USAGE_TRANSFER_SRC_BIT); !grown) return grown;
        auto* to = static_cast<std::uint8_t*>(staging.mapped);
        if (stride == row) {
            std::memcpy(to, pixels, row * image.height);
        } else {
            for (std::uint32_t y = 0; y < image.height; ++y) std::memcpy(to + y * row, pixels + y * stride, row);
        }
        return immediately([&](VkCommandBuffer commands) {
            transition(commands, image.image, before, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            const VkBufferImageCopy region{.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {image.width, image.height, 1}};
            vk.vkCmdCopyBufferToImage(commands, staging.buffer, image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
            transition(commands, image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        });
    }

    // ---------------------------------------------------------------- shared images

    /// The layouts in which this device draws images it can share, with the number of planes of each.
    [[nodiscard]] std::vector<std::pair<std::uint64_t, std::uint32_t>> modifiers() const {
        VkDrmFormatModifierPropertiesListEXT list{.sType = VK_STRUCTURE_TYPE_DRM_FORMAT_MODIFIER_PROPERTIES_LIST_EXT};
        VkFormatProperties2 properties{.sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2, .pNext = &list};
        vk.vkGetPhysicalDeviceFormatProperties2(physical, VK_FORMAT_B8G8R8A8_UNORM, &properties);
        std::vector<VkDrmFormatModifierPropertiesEXT> entries(list.drmFormatModifierCount);
        list.pDrmFormatModifierProperties = entries.data();
        vk.vkGetPhysicalDeviceFormatProperties2(physical, VK_FORMAT_B8G8R8A8_UNORM, &properties);
        std::vector<std::pair<std::uint64_t, std::uint32_t>> usable;
        for (const auto& entry : entries) {
            if ((entry.drmFormatModifierTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT) == 0 || entry.drmFormatModifierPlaneCount > 4) continue;
            const VkPhysicalDeviceImageDrmFormatModifierInfoEXT modifier{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_DRM_FORMAT_MODIFIER_INFO_EXT,
                                                                         .drmFormatModifier = entry.drmFormatModifier,
                                                                         .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
            const VkPhysicalDeviceExternalImageFormatInfo external{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO,
                                                                   .pNext = &modifier,
                                                                   .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT};
            const VkPhysicalDeviceImageFormatInfo2 info{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2,
                                                        .pNext = &external,
                                                        .format = VK_FORMAT_B8G8R8A8_UNORM,
                                                        .type = VK_IMAGE_TYPE_2D,
                                                        .tiling = VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT,
                                                        .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT};
            VkExternalImageFormatProperties shares{.sType = VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES};
            VkImageFormatProperties2 image{.sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2, .pNext = &shares};
            if (vk.vkGetPhysicalDeviceImageFormatProperties2(physical, &info, &image) == VK_SUCCESS &&
                (shares.externalMemoryProperties.externalMemoryFeatures & VK_EXTERNAL_MEMORY_FEATURE_EXPORTABLE_BIT) != 0)
                usable.emplace_back(entry.drmFormatModifier, entry.drmFormatModifierPlaneCount);
        }
        return usable;
    }

    [[nodiscard]] std::expected<std::unique_ptr<SharedImage>, std::string> makeShared(std::uint32_t w, std::uint32_t h, const SharedFormat& format, VkRenderPass pass) {
        const auto known = modifiers();
        const auto layout = std::ranges::find(known, format.modifier, &std::pair<std::uint64_t, std::uint32_t>::first);
        if (layout == known.end()) return std::unexpected("the device does not share images of this layout");
        auto made = std::make_unique<SharedImage>();
        made->format = format;
        made->image.width = w;
        made->image.height = h;
        const auto give = [&](std::string_view what, VkResult result) {
            destroy(*made);
            return std::unexpected(failed(what, result));
        };
        const VkImageDrmFormatModifierListCreateInfoEXT list{.sType = VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_LIST_CREATE_INFO_EXT,
                                                             .drmFormatModifierCount = 1,
                                                             .pDrmFormatModifiers = &format.modifier};
        const VkExternalMemoryImageCreateInfo external{
            .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO, .pNext = &list, .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT};
        const VkImageCreateInfo info{.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                                     .pNext = &external,
                                     .imageType = VK_IMAGE_TYPE_2D,
                                     .format = VK_FORMAT_B8G8R8A8_UNORM,
                                     .extent = {w, h, 1},
                                     .mipLevels = 1,
                                     .arrayLayers = 1,
                                     .samples = VK_SAMPLE_COUNT_1_BIT,
                                     .tiling = VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT,
                                     .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
                                     .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
                                     .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED};
        if (const auto r = vk.vkCreateImage(device, &info, nullptr, &made->image.image); r != VK_SUCCESS) return give("vkCreateImage (shared)", r);
        VkMemoryRequirements needs{};
        vk.vkGetImageMemoryRequirements(device, made->image.image, &needs);
        const VkMemoryDedicatedAllocateInfo dedicated{.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, .image = made->image.image};
        const VkExportMemoryAllocateInfo exported{
            .sType = VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO, .pNext = &dedicated, .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT};
        const VkMemoryAllocateInfo allocation{.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                                              .pNext = &exported,
                                              .allocationSize = needs.size,
                                              .memoryTypeIndex = memoryType(needs.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)};
        if (const auto r = vk.vkAllocateMemory(device, &allocation, nullptr, &made->image.memory); r != VK_SUCCESS) return give("vkAllocateMemory (shared)", r);
        if (const auto r = vk.vkBindImageMemory(device, made->image.image, made->image.memory, 0); r != VK_SUCCESS) return give("vkBindImageMemory (shared)", r);
        const VkMemoryGetFdInfoKHR get{
            .sType = VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR, .memory = made->image.memory, .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT};
        if (const auto r = vk.vkGetMemoryFdKHR(device, &get, &made->descriptor); r != VK_SUCCESS) return give("vkGetMemoryFdKHR", r);
        for (std::uint32_t plane = 0; plane < layout->second; ++plane) {
            const VkImageSubresource where{static_cast<VkImageAspectFlags>(VK_IMAGE_ASPECT_MEMORY_PLANE_0_BIT_EXT << plane), 0, 0};
            VkSubresourceLayout place{};
            vk.vkGetImageSubresourceLayout(device, made->image.image, &where, &place);
            made->planes.push_back({made->descriptor, static_cast<std::uint32_t>(place.offset), static_cast<std::uint32_t>(place.rowPitch)});
        }
        const VkImageViewCreateInfo view{.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                                         .image = made->image.image,
                                         .viewType = VK_IMAGE_VIEW_TYPE_2D,
                                         .format = VK_FORMAT_B8G8R8A8_UNORM,
                                         .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
        if (const auto r = vk.vkCreateImageView(device, &view, nullptr, &made->image.view); r != VK_SUCCESS) return give("vkCreateImageView (shared)", r);
        const VkFramebufferCreateInfo frame{.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
                                            .renderPass = pass,
                                            .attachmentCount = 1,
                                            .pAttachments = &made->image.view,
                                            .width = w,
                                            .height = h,
                                            .layers = 1};
        if (const auto r = vk.vkCreateFramebuffer(device, &frame, nullptr, &made->framebuffer); r != VK_SUCCESS) return give("vkCreateFramebuffer (shared)", r);
        return made;
    }

    void destroy(SharedImage& shared) {
        if (shared.framebuffer != VK_NULL_HANDLE) vk.vkDestroyFramebuffer(device, shared.framebuffer, nullptr);
        shared.framebuffer = VK_NULL_HANDLE;
        destroy(shared.image);
#if !defined(_WIN32)
        if (shared.descriptor >= 0) ::close(shared.descriptor);
#endif
        shared.descriptor = -1;
    }

    /// Destroys the former images that nobody reads any more. The caller holds sharedMutex.
    void sweep() {
        std::erase_if(formerImages, [&](const std::unique_ptr<SharedImage>& former) {
            if (*former->read) return false;
            destroy(*former);
            return true;
        });
    }
    /// The images of now become former ones. The caller holds sharedMutex, and the device draws into none of them.
    void retireShared() {
        std::ranges::move(sharedImages, std::back_inserter(formerImages));
        sharedImages.clear();
        sweep();
    }

    /// Runs once the image is no longer read: from any thread, and maybe after the engine is gone.
    [[nodiscard]] std::function<void()> giveBack(const SharedImage& shared) const {
        return [read = shared.read, back = returns] {
            {
                const std::scoped_lock lock{back->mutex};
                *read = false;
            }
            back->changed.notify_all();
        };
    }

    /// An image nobody reads, of the size of now. Null when all of them are still read after a moment. When the device
    /// refuses to make one, sharing ends: the images are copied from then on.
    [[nodiscard]] SharedImage* freeShared() {
        const auto limit = std::chrono::steady_clock::now() + std::chrono::milliseconds{50};
        for (;;) {
            {
                const std::scoped_lock lock{sharedMutex};
                if (!sharing) return nullptr;
                sweep();
                for (const auto& shared : sharedImages)
                    if (!*shared->read) return shared.get();
                if (sharedImages.size() < maxShared) {
                    auto made = makeShared(width, height, *sharing, sharedPass);
                    if (made) return sharedImages.emplace_back(std::move(*made)).get();
                    if (sharedImages.empty()) {
                        sharing.reset();
                        return nullptr;
                    }
                }
            }
            std::unique_lock lock{returns->mutex};
            const auto back = [&] { return std::ranges::any_of(sharedImages, [](const auto& shared) { return !shared->read->load(); }); };
            if (!returns->changed.wait_until(lock, limit, back)) return nullptr;
        }
    }

    /// Leaves an image that was just drawn to whoever reads it, which is not of this Vulkan.
    void handOver(VkCommandBuffer commands, VkImage image) {
        const VkImageMemoryBarrier barrier{.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                                           .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
                                           .dstAccessMask = 0,
                                           .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
                                           .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                                           .srcQueueFamilyIndex = foreignQueue ? family : VK_QUEUE_FAMILY_IGNORED,
                                           .dstQueueFamilyIndex = foreignQueue ? VK_QUEUE_FAMILY_FOREIGN_EXT : VK_QUEUE_FAMILY_IGNORED,
                                           .image = image,
                                           .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
        vk.vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
    }

    [[nodiscard]] std::expected<SharedProbe, std::string> probe(const SharedFormat& format) {
        if (!canShare) return std::unexpected("the device shares no image");
        constexpr std::uint32_t side = 64;
        VkRenderPass pass = VK_NULL_HANDLE;
        if (const auto r = makePass(VK_IMAGE_LAYOUT_GENERAL, VK_ATTACHMENT_LOAD_OP_CLEAR, pass); r != VK_SUCCESS) return std::unexpected(failed("vkCreateRenderPass", r));
        auto made = makeShared(side, side, format, pass);
        if (!made) {
            vk.vkDestroyRenderPass(device, pass, nullptr);
            return std::unexpected(made.error());
        }
        SharedImage& shared = **made;
        auto drawn = [&] {
            const std::scoped_lock lock{uploadMutex};
            return immediately([&](VkCommandBuffer commands) {
                const VkClearValue colour{.color = {.float32 = {224.0F / 255.0F, 144.0F / 255.0F, 48.0F / 255.0F, 1.0F}}};
                const VkRenderPassBeginInfo info{.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
                                                 .renderPass = pass,
                                                 .framebuffer = shared.framebuffer,
                                                 .renderArea = {{0, 0}, {side, side}},
                                                 .clearValueCount = 1,
                                                 .pClearValues = &colour};
                vk.vkCmdBeginRenderPass(commands, &info, VK_SUBPASS_CONTENTS_INLINE);
                vk.vkCmdEndRenderPass(commands);
                handOver(commands, shared.image.image);
            });
        }();
        vk.vkDestroyRenderPass(device, pass, nullptr);
        if (!drawn) {
            destroy(shared);
            return std::unexpected(drawn.error());
        }
        *shared.read = true;
        SharedProbe result{side, side, format, shared.planes, 0xffe09030U, giveBack(shared)};
        const std::scoped_lock lock{sharedMutex};
        formerImages.push_back(std::move(*made));
        return result;
    }

    // ---------------------------------------------------------------- start

    [[nodiscard]] std::string start(std::string_view preferred) {
        if (!vk.open()) return "no Vulkan loader on this machine (libvulkan.so.1)";
        const VkApplicationInfo application{.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
                                            .pApplicationName = "BeamFormers",
                                            .applicationVersion = 1,
                                            .pEngineName = "BeamFormers",
                                            .apiVersion = VK_API_VERSION_1_1};
        const VkInstanceCreateInfo create{.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
                                          .pApplicationInfo = &application};
        if (const auto r = vk.vkCreateInstance(&create, nullptr, &instance); r != VK_SUCCESS)
            return failed("vkCreateInstance (Vulkan 1.1)", r);
        vk.instance(instance);

        // The device: the one asked for by name, else a discrete card, an integrated one, a virtual one, a software one.
        std::uint32_t count = 0;
        vk.vkEnumeratePhysicalDevices(instance, &count, nullptr);
        std::vector<VkPhysicalDevice> devices(count);
        vk.vkEnumeratePhysicalDevices(instance, &count, devices.data());
        int best = -1;
        for (const auto candidate : devices) {
            VkPhysicalDeviceProperties properties{};
            vk.vkGetPhysicalDeviceProperties(candidate, &properties);
            std::uint32_t families = 0;
            vk.vkGetPhysicalDeviceQueueFamilyProperties(candidate, &families, nullptr);
            std::vector<VkQueueFamilyProperties> queues(families);
            vk.vkGetPhysicalDeviceQueueFamilyProperties(candidate, &families, queues.data());
            for (std::uint32_t i = 0; i < families; ++i) {
                const VkQueueFlags wanted = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
                if ((queues[i].queueFlags & wanted) != wanted) continue;
                int score = 1;
                switch (properties.deviceType) {
                    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: score = 5; break;
                    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: score = 4; break;
                    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: score = 3; break;
                    case VK_PHYSICAL_DEVICE_TYPE_CPU: score = 2; break;
                    default: break;
                }
                const std::string_view deviceName{properties.deviceName};
                if (!preferred.empty() && deviceName.contains(preferred)) score = 10;
                if (score > best) {
                    best = score;
                    physical = candidate;
                    family = i;
                    name = deviceName;
                    cpu = properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU;
                    tick = queues[i].timestampValidBits != 0 ? static_cast<double>(properties.limits.timestampPeriod) * 1.0e-6 : 0.0;
                }
                break;
            }
        }
        if (physical == VK_NULL_HANDLE) return "no Vulkan device can both compute and draw";
        vk.vkGetPhysicalDeviceMemoryProperties(physical, &memory);

        const float priority = 1.0F;
        const VkDeviceQueueCreateInfo queueInfo{
            .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = family, .queueCount = 1, .pQueuePriorities = &priority};
        const VkPhysicalDeviceFeatures features{};
        // What it takes to share the images with the window without copying them. All of it, or nothing.
        std::vector<const char*> deviceExtensions;
        std::uint32_t offers = 0;
        vk.vkEnumerateDeviceExtensionProperties(physical, nullptr, &offers, nullptr);
        std::vector<VkExtensionProperties> known(offers);
        vk.vkEnumerateDeviceExtensionProperties(physical, nullptr, &offers, known.data());
        const auto extends = [&](std::string_view wanted) {
            return std::ranges::any_of(known, [&](const VkExtensionProperties& extension) { return wanted == extension.extensionName; });
        };
        constexpr std::array needed{"VK_KHR_external_memory_fd", "VK_EXT_external_memory_dma_buf", "VK_EXT_image_drm_format_modifier"};
        canShare = std::ranges::all_of(needed, extends);
        if (canShare) {
            deviceExtensions.assign(needed.begin(), needed.end());
            // Part of Vulkan 1.2, which the modifiers build upon.
            if (extends("VK_KHR_image_format_list")) deviceExtensions.push_back("VK_KHR_image_format_list");
            foreignQueue = extends("VK_EXT_queue_family_foreign");
            if (foreignQueue) deviceExtensions.push_back("VK_EXT_queue_family_foreign");
        }
        const VkDeviceCreateInfo deviceInfo{.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
                                            .queueCreateInfoCount = 1,
                                            .pQueueCreateInfos = &queueInfo,
                                            .enabledExtensionCount = static_cast<std::uint32_t>(deviceExtensions.size()),
                                            .ppEnabledExtensionNames = deviceExtensions.data(),
                                            .pEnabledFeatures = &features};
        if (const auto r = vk.vkCreateDevice(physical, &deviceInfo, nullptr, &device); r != VK_SUCCESS) return failed("vkCreateDevice", r);
        if (const char* missing = nullptr; !vk.device(device, missing)) return std::format("the device lacks {}", missing);
        canShare = canShare && vk.vkGetMemoryFdKHR != nullptr;
        vk.vkGetDeviceQueue(device, family, 0, &queue);

        const VkCommandPoolCreateInfo poolInfo{
            .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, .queueFamilyIndex = family};
        vk.vkCreateCommandPool(device, &poolInfo, nullptr, &framePool);
        vk.vkCreateCommandPool(device, &poolInfo, nullptr, &uploadPool);
        VkCommandBufferAllocateInfo commands{
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = framePool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
        vk.vkAllocateCommandBuffers(device, &commands, &frameCommands);
        commands.commandPool = uploadPool;
        vk.vkAllocateCommandBuffers(device, &commands, &uploadCommands);
        const VkFenceCreateInfo fence{.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, .flags = VK_FENCE_CREATE_SIGNALED_BIT};
        vk.vkCreateFence(device, &fence, nullptr, &frameFence);
        vk.vkCreateFence(device, &fence, nullptr, &uploadFence);

        const VkQueryPoolCreateInfo queries{.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = VK_QUERY_TYPE_TIMESTAMP, .queryCount = 4};
        if (tick > 0.0 && vk.vkCreateQueryPool(device, &queries, nullptr, &clock) != VK_SUCCESS) tick = 0.0;

        if (auto why = fixtures(); !why) return why.error();
        return {};
    }

    /// A pass that draws one image and leaves it in the layout `last`.
    [[nodiscard]] VkResult makePass(VkImageLayout last, VkAttachmentLoadOp load, VkRenderPass& made) {
        const VkAttachmentDescription colour{.format = shownFormat,
                                             .samples = VK_SAMPLE_COUNT_1_BIT,
                                             .loadOp = load,
                                             .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
                                             .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                                             .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
                                             .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                                             .finalLayout = last};
        const VkAttachmentReference reference{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        const VkSubpassDescription subpass{.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS, .colorAttachmentCount = 1, .pColorAttachments = &reference};
        // After it, the image is read back.
        const std::array<VkSubpassDependency, 2> dependencies{{{.srcSubpass = VK_SUBPASS_EXTERNAL,
                                                                .dstSubpass = 0,
                                                                .srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                                                .dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                                                .srcAccessMask = 0,
                                                                .dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT},
                                                               {.srcSubpass = 0,
                                                                .dstSubpass = VK_SUBPASS_EXTERNAL,
                                                                .srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                                                .dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT,
                                                                .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                                                                .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT}}};
        const VkRenderPassCreateInfo info{.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
                                          .attachmentCount = 1,
                                          .pAttachments = &colour,
                                          .subpassCount = 1,
                                          .pSubpasses = &subpass,
                                          .dependencyCount = static_cast<std::uint32_t>(dependencies.size()),
                                          .pDependencies = dependencies.data()};
        return vk.vkCreateRenderPass(device, &info, nullptr, &made);
    }

    /// What does not depend on the size of the window.
    [[nodiscard]] std::expected<void, std::string> fixtures() {
        if (const auto r = makePass(VK_IMAGE_LAYOUT_GENERAL, VK_ATTACHMENT_LOAD_OP_DONT_CARE, sharedPass); r != VK_SUCCESS) return std::unexpected(failed("vkCreateRenderPass", r));
        if (const auto r = makePass(VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ATTACHMENT_LOAD_OP_DONT_CARE, picturePass); r != VK_SUCCESS)
            return std::unexpected(failed("vkCreateRenderPass", r));

        const VkSamplerCreateInfo sampler{.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
                                          .magFilter = VK_FILTER_LINEAR,
                                          .minFilter = VK_FILTER_LINEAR,
                                          .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
                                          .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                                          .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                                          .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE};
        vk.vkCreateSampler(device, &sampler, nullptr, &linear);

        const auto layout = [&](std::span<const VkDescriptorSetLayoutBinding> bindings, VkDescriptorSetLayout& made) {
            const VkDescriptorSetLayoutCreateInfo info{
                .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = static_cast<std::uint32_t>(bindings.size()), .pBindings = bindings.data()};
            vk.vkCreateDescriptorSetLayout(device, &info, nullptr, &made);
        };
        const auto compute = VK_SHADER_STAGE_COMPUTE_BIT, fragment = VK_SHADER_STAGE_FRAGMENT_BIT;
        const auto block = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, store = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, stored = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                   sampled = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        // One layout for the three passes of the engine: each uses what it needs of it (shaders/frame.glsl and the passes).
        const std::array<VkDescriptorSetLayoutBinding, 10> engineBindings{{{0, block, 1, compute, nullptr},    // the frame
                                                                           {1, store, 1, compute, nullptr},    // the elements
                                                                           {2, store, 1, compute, nullptr},    // the scatterers
                                                                           {3, store, 1, compute, nullptr},    // the channel data
                                                                           {4, store, 1, compute, nullptr},    // the peaks
                                                                           {5, stored, 1, compute, nullptr},   // the image that is formed
                                                                           {6, sampled, 1, compute, nullptr},  // the draft
                                                                           {7, sampled, 1, compute, nullptr},  // the refined image
                                                                           {8, sampled, 1, compute, nullptr},  // the palette
                                                                           {9, stored, 1, compute, nullptr}}};  // what is looked at
        const std::array<VkDescriptorSetLayoutBinding, 2> blurBindings{{{0, sampled, 1, compute, nullptr}, {1, stored, 1, compute, nullptr}}};
        const std::array<VkDescriptorSetLayoutBinding, 3> composeBindings{{{0, sampled, 1, fragment, nullptr}, {1, sampled, 1, fragment, nullptr}, {2, block, 1, fragment, nullptr}}};
        layout(engineBindings, engineLayout);
        layout(blurBindings, blurLayout);
        layout(composeBindings, composeLayout);

        const auto pipelineLayout = [&](VkDescriptorSetLayout set, VkShaderStageFlags stages, std::uint32_t constants, VkPipelineLayout& made) {
            const VkPushConstantRange range{stages, 0, constants};
            const VkPipelineLayoutCreateInfo info{.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
                                                  .setLayoutCount = 1,
                                                  .pSetLayouts = &set,
                                                  .pushConstantRangeCount = constants != 0 ? 1U : 0U,
                                                  .pPushConstantRanges = &range};
            vk.vkCreatePipelineLayout(device, &info, nullptr, &made);
        };
        pipelineLayout(engineLayout, compute, sizeof(std::array<std::int32_t, 4>), enginePipelineLayout);
        pipelineLayout(blurLayout, compute, sizeof(BlurStep), blurPipelineLayout);
        pipelineLayout(composeLayout, fragment, 0, composePipelineLayout);

        const auto module = [&](std::span<const std::uint32_t> words) {
            VkShaderModule made = VK_NULL_HANDLE;
            const VkShaderModuleCreateInfo info{.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = words.size_bytes(), .pCode = words.data()};
            vk.vkCreateShaderModule(device, &info, nullptr, &made);
            return made;
        };
        simulateCode = module(shaders::simulate);
        beamformCode = module(shaders::beamform);
        viewCode = module(shaders::view);
        {
            const VkShaderModule code = module(shaders::blur);
            const VkComputePipelineCreateInfo info{
                .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
                .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = code, .pName = "main"},
                .layout = blurPipelineLayout};
            const auto r = vk.vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &blur);
            vk.vkDestroyShaderModule(device, code, nullptr);
            if (r != VK_SUCCESS) return std::unexpected(failed("vkCreateComputePipelines", r));
        }

        {
            const VkShaderModule vertex = module(shaders::composeVertex), pixel = module(shaders::composeFragment);
            const std::array<VkPipelineShaderStageCreateInfo, 2> stages{
                {{.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vertex, .pName = "main"},
                 {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = pixel, .pName = "main"}}};
            const VkPipelineVertexInputStateCreateInfo input{.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
            const VkPipelineInputAssemblyStateCreateInfo assembly{
                .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
            const VkPipelineViewportStateCreateInfo viewport{.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .scissorCount = 1};
            const VkPipelineRasterizationStateCreateInfo raster{.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
                                                                .polygonMode = VK_POLYGON_MODE_FILL,
                                                                .cullMode = VK_CULL_MODE_NONE,
                                                                .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE,
                                                                .lineWidth = 1.0F};
            const VkPipelineMultisampleStateCreateInfo samples{
                .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
            const VkPipelineColorBlendAttachmentState attachment{
                .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT};
            const VkPipelineColorBlendStateCreateInfo blend{
                .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1, .pAttachments = &attachment};
            const std::array dynamics{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
            const VkPipelineDynamicStateCreateInfo dynamic{.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
                                                           .dynamicStateCount = static_cast<std::uint32_t>(dynamics.size()),
                                                           .pDynamicStates = dynamics.data()};
            const VkGraphicsPipelineCreateInfo info{.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                                                    .stageCount = static_cast<std::uint32_t>(stages.size()),
                                                    .pStages = stages.data(),
                                                    .pVertexInputState = &input,
                                                    .pInputAssemblyState = &assembly,
                                                    .pViewportState = &viewport,
                                                    .pRasterizationState = &raster,
                                                    .pMultisampleState = &samples,
                                                    .pColorBlendState = &blend,
                                                    .pDynamicState = &dynamic,
                                                    .layout = composePipelineLayout,
                                                    .renderPass = sharedPass,
                                                    .subpass = 0};
            const auto r = vk.vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &compose);
            vk.vkDestroyShaderModule(device, vertex, nullptr);
            vk.vkDestroyShaderModule(device, pixel, nullptr);
            if (r != VK_SUCCESS) return std::unexpected(failed("vkCreateGraphicsPipelines", r));
        }

        const std::array<VkDescriptorPoolSize, 4> sizes{{{block, 4}, {stored, 10}, {sampled, 14}, {store, 10}}};
        const VkDescriptorPoolCreateInfo poolInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
                                                  .maxSets = 8,
                                                  .poolSizeCount = static_cast<std::uint32_t>(sizes.size()),
                                                  .pPoolSizes = sizes.data()};
        vk.vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool);
        const auto allocate = [&](VkDescriptorSetLayout setLayout, VkDescriptorSet& made) {
            const VkDescriptorSetAllocateInfo info{
                .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = pool, .descriptorSetCount = 1, .pSetLayouts = &setLayout};
            return vk.vkAllocateDescriptorSets(device, &info, &made);
        };
        for (auto& set : engineSets) allocate(engineLayout, set);
        for (auto& set : blurSets) allocate(blurLayout, set);
        if (const auto r = allocate(composeLayout, composeSet); r != VK_SUCCESS) return std::unexpected(failed("vkAllocateDescriptorSets", r));

        struct Wanted {
            Buffer& buffer;
            VkDeviceSize size;
            VkBufferUsageFlags usage;
            bool visible;
        };
        const std::array buffers{Wanted{frameBlock, sizeof(GpuFrame), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, true},
                                 Wanted{composeBlock, sizeof(ComposeBlock), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, true},
                                 Wanted{elementsBuffer, sizeof(GpuElement) * maxElements, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true},
                                 Wanted{scatterersBuffer, sizeof(GpuScatterer) * maxScatterers, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true},
                                 Wanted{stats, 4 * sizeof(std::uint32_t), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true},
                                 Wanted{channels, 4096, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, false}};
        for (const auto& wanted : buffers) {
            auto made = makeBuffer(wanted.size, wanted.usage, wanted.visible);
            if (!made) return std::unexpected(made.error());
            wanted.buffer = *made;
        }
        std::memset(stats.mapped, 0, 4 * sizeof(std::uint32_t));

        // The palette, grey until the scene gives one.
        {
            const std::scoped_lock lock{uploadMutex};
            auto table = makeImage(paletteSize, 1, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
            if (!table) return std::unexpected(table.error());
            palette = *table;
            std::array<std::uint8_t, paletteSize * 4> grey{};
            for (std::size_t i = 0; i < paletteSize; ++i) grey[i * 4] = grey[i * 4 + 1] = grey[i * 4 + 2] = static_cast<std::uint8_t>(i), grey[i * 4 + 3] = 255;
            if (auto filled = fill(palette, grey.data(), paletteSize * 4, VK_IMAGE_LAYOUT_UNDEFINED); !filled) return filled;
        }
        return volume({1, 1, 1});
    }

    /// The two images an image is formed in, of the size of the refined grid: made again when that size changes.
    [[nodiscard]] std::expected<void, std::string> volume(const std::array<std::uint32_t, 3>& size) {
        if (volumes[1].image != VK_NULL_HANDLE && volumes[1].width == size[0] && volumes[1].height == size[1] && volumes[1].depth == size[2]) return {};
        {
            const std::scoped_lock lock{queueMutex};
            vk.vkDeviceWaitIdle(device);
        }
        for (auto& image : volumes) {
            destroy(image);
            auto made = makeImage(size[0], size[1], sceneFormat, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                                  size[2]);
            if (!made) return std::unexpected(made.error());
            image = *made;
        }
        formed = {};
        {
            // Nothing is formed yet: silence everywhere.
            const std::scoped_lock lock{uploadMutex};
            auto ready = immediately([&](VkCommandBuffer commands) {
                const VkClearColorValue silence{.float32 = {-200.0F, 0.0F, 0.0F, 1.0F}};
                const VkImageSubresourceRange all{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
                for (const auto& image : volumes) {
                    transition(commands, image.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
                    vk.vkCmdClearColorImage(commands, image.image, VK_IMAGE_LAYOUT_GENERAL, &silence, 1, &all);
                }
            });
            if (!ready) return ready;
        }
        describe();
        return {};
    }

    // ---------------------------------------------------------------- the window's images

    void dropWindowImages() {
        if (pictureFramebuffer != VK_NULL_HANDLE) vk.vkDestroyFramebuffer(device, pictureFramebuffer, nullptr);
        pictureFramebuffer = VK_NULL_HANDLE;
        for (auto* image : {&scene, &half, &quarter, &eighth, &glass, &pictureImage}) destroy(*image);
        const std::scoped_lock lock{sharedMutex};
        retireShared();
    }

    [[nodiscard]] VkResult makeFramebuffer(VkRenderPass pass, VkImageView view, VkExtent2D extent, VkFramebuffer& made) {
        const VkFramebufferCreateInfo frame{.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
                                            .renderPass = pass,
                                            .attachmentCount = 1,
                                            .pAttachments = &view,
                                            .width = extent.width,
                                            .height = extent.height,
                                            .layers = 1};
        return vk.vkCreateFramebuffer(device, &frame, nullptr, &made);
    }

    /// Makes every image of the size of the window again. Leaves width and height at 0 while the window has none.
    [[nodiscard]] std::expected<void, std::string> rebuild() {
        {
            const std::scoped_lock lock{queueMutex};
            vk.vkDeviceWaitIdle(device);
        }
        dropWindowImages();
        width = height = 0;
        const VkExtent2D extent{wantedWidth, wantedHeight};
        if (extent.width == 0 || extent.height == 0) return {};
        const VkImageUsageFlags usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        const auto part = [](std::uint32_t size, std::uint32_t divisor) { return std::max(1U, (size + divisor - 1) / divisor); };
        const std::array<std::tuple<Image*, std::uint32_t>, 5> wanted{{{&scene, 1}, {&half, 2}, {&quarter, 4}, {&eighth, 8}, {&glass, 4}}};
        for (const auto& [image, divisor] : wanted) {
            auto made = makeImage(part(extent.width, divisor), part(extent.height, divisor), sceneFormat, usage);
            if (!made) return std::unexpected(made.error());
            *image = *made;
        }
        auto picture = makeImage(extent.width, extent.height, shownFormat, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
        if (!picture) return std::unexpected(picture.error());
        pictureImage = *picture;
        if (const auto r = makeFramebuffer(picturePass, pictureImage.view, extent, pictureFramebuffer); r != VK_SUCCESS) return std::unexpected(failed("vkCreateFramebuffer", r));
        {
            const std::scoped_lock lock{uploadMutex};
            auto ready = immediately([&](VkCommandBuffer commands) {
                for (const auto& [image, divisor] : wanted) transition(commands, image->image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
            });
            if (!ready) return ready;
        }
        width = extent.width;
        height = extent.height;
        viewU = viewV = 1.0F;
        describe();
        return {};
    }

    /// Points the descriptor sets at the buffers and images of now.
    void describe() {
        std::vector<VkWriteDescriptorSet> writes;
        std::deque<VkDescriptorImageInfo> images;
        std::deque<VkDescriptorBufferInfo> buffers;
        const auto image = [&](VkDescriptorSet set, std::uint32_t binding, VkDescriptorType type, VkSampler sampler, VkImageView view, VkImageLayout layout) {
            images.push_back({sampler, view, layout});
            writes.push_back({.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                              .dstSet = set,
                              .dstBinding = binding,
                              .descriptorCount = 1,
                              .descriptorType = type,
                              .pImageInfo = &images.back()});
        };
        const auto buffer = [&](VkDescriptorSet set, std::uint32_t binding, VkDescriptorType type, const Buffer& from) {
            buffers.push_back({from.buffer, 0, VK_WHOLE_SIZE});
            writes.push_back({.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                              .dstSet = set,
                              .dstBinding = binding,
                              .descriptorCount = 1,
                              .descriptorType = type,
                              .pBufferInfo = &buffers.back()});
        };
        const auto sampled = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, stored = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, store = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        const auto general = VK_IMAGE_LAYOUT_GENERAL, readOnly = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        for (std::size_t i = 0; i < engineSets.size(); ++i) {
            buffer(engineSets[i], 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, frameBlock);
            buffer(engineSets[i], 1, store, elementsBuffer);
            buffer(engineSets[i], 2, store, scatterersBuffer);
            buffer(engineSets[i], 3, store, channels);
            buffer(engineSets[i], 4, store, stats);
            image(engineSets[i], 5, stored, VK_NULL_HANDLE, volumes[i].view, general);
            image(engineSets[i], 6, sampled, linear, volumes[0].view, general);
            image(engineSets[i], 7, sampled, linear, volumes[1].view, general);
            image(engineSets[i], 8, sampled, linear, palette.view, readOnly);
            if (scene.view != VK_NULL_HANDLE) image(engineSets[i], 9, stored, VK_NULL_HANDLE, scene.view, general);
        }
        if (scene.view != VK_NULL_HANDLE) {
            const std::array<std::pair<Image*, Image*>, 4> steps{{{&scene, &half}, {&half, &quarter}, {&quarter, &eighth}, {&eighth, &glass}}};
            for (std::size_t i = 0; i < steps.size(); ++i) {
                image(blurSets[i], 0, sampled, linear, steps[i].first->view, general);
                image(blurSets[i], 1, stored, VK_NULL_HANDLE, steps[i].second->view, general);
            }
            image(composeSet, 0, sampled, linear, scene.view, general);
            image(composeSet, 1, sampled, linear, glass.view, general);
            buffer(composeSet, 2, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, composeBlock);
        }
        vk.vkUpdateDescriptorSets(device, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);
    }

    /// A pipeline of the engine, compiled for what it is to do.
    [[nodiscard]] std::expected<VkPipeline, std::string> specialized(VkShaderModule code, const Kinds& kinds) {
        const std::array<std::int32_t, 3> constants{kinds.algorithm, kinds.pointSource ? 1 : 0, kinds.window};
        const std::array<VkSpecializationMapEntry, 3> entries{{{0, 0, sizeof(std::int32_t)}, {1, sizeof(std::int32_t), sizeof(std::int32_t)}, {2, 2 * sizeof(std::int32_t), sizeof(std::int32_t)}}};
        const VkSpecializationInfo special{.mapEntryCount = static_cast<std::uint32_t>(entries.size()), .pMapEntries = entries.data(), .dataSize = sizeof(constants), .pData = constants.data()};
        const VkComputePipelineCreateInfo info{.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
                                               .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                                         .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                                                         .module = code,
                                                         .pName = "main",
                                                         .pSpecializationInfo = &special},
                                               .layout = enginePipelineLayout};
        VkPipeline made = VK_NULL_HANDLE;
        if (const auto r = vk.vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &made); r != VK_SUCCESS)
            return std::unexpected(failed("vkCreateComputePipelines", r));
        return made;
    }
    [[nodiscard]] std::expected<VkPipeline, std::string> perWave(std::array<VkPipeline, 2>& made, VkShaderModule code, bool pointSource) {
        auto& pipeline = made[pointSource ? 1 : 0];
        if (pipeline == VK_NULL_HANDLE) {
            auto compiled = specialized(code, {0, pointSource, 0});
            if (!compiled) return compiled;
            pipeline = *compiled;
        }
        return pipeline;
    }

    // ---------------------------------------------------------------- a frame

    /// Gives the image to whoever shows it: the shared one, else the copy in memory. A refusal is not a failure: the window
    /// may be hidden, and says when it wants an image again.
    void hand(const SharedImage* shared, bool copied) {
        FinishedImage image{.width = width, .height = height};
        if (shared != nullptr) {
            image.format = shared->format;
            image.planes = shared->planes;
            *shared->read = true;
            if (!show(image, giveBack(*shared))) *shared->read = false;
        } else if (copied) {
            image.pixels = static_cast<const std::uint8_t*>(readback.mapped);
            image.stride = std::size_t{width} * 4;
            static_cast<void>(show(image, {}));
        }
    }

    [[nodiscard]] std::expected<Timing, std::string> render(const FramePlan& plan, Picture* picture) {
        if (stale.exchange(false)) {
            if (auto rebuilt = rebuild(); !rebuilt) return std::unexpected(rebuilt.error());
        }
        if (auto made = volume(plan.volume); !made) return std::unexpected(made.error());
        if (const VkDeviceSize bytes = plan.channelSamples * 2 * sizeof(float); channels.size < bytes) {
            {
                const std::scoped_lock lock{queueMutex};
                vk.vkDeviceWaitIdle(device);
            }
            if (auto grown = grow(channels, bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, false); !grown) return std::unexpected(grown.error());
            describe();
        }
        const bool windowed = width != 0 && height != 0;

        std::memcpy(frameBlock.mapped, &plan.frame, sizeof(GpuFrame));
        if (!plan.elements.empty()) std::memcpy(elementsBuffer.mapped, plan.elements.data(), std::min<std::size_t>(plan.elements.size_bytes(), elementsBuffer.size));
        if (!plan.scatterers.empty()) std::memcpy(scatterersBuffer.mapped, plan.scatterers.data(), std::min<std::size_t>(plan.scatterers.size_bytes(), scatterersBuffer.size));
        auto* peaks = static_cast<std::uint32_t*>(stats.mapped);
        if (plan.newDraft) peaks[0] = 0;
        if (plan.newRefined) peaks[1] = 0;
        if (plan.newEchoes) peaks[2] = 0;

        const bool drawn = plan.view && windowed && plan.viewWidth != 0 && plan.viewHeight != 0;
        if (drawn) {
            viewU = static_cast<float>(std::min(plan.viewWidth, width)) / static_cast<float>(width);
            viewV = static_cast<float>(std::min(plan.viewHeight, height)) / static_cast<float>(height);
        }
        if (windowed) {
            const auto w = static_cast<float>(width), h = static_cast<float>(height);
            ComposeBlock block;
            block.window = {w, h, 1.0F / w, 1.0F / h};
            block.source = {viewU, viewV, 0.0F, 0.0F};
            const std::size_t panels = std::min(plan.panels.size(), maxPanels);
            block.counts = {static_cast<float>(panels), plan.pixelRatio, static_cast<float>(std::fmod(plan.seconds, 64.0)), 0.0F};
            for (std::size_t i = 0; i < panels; ++i) {
                const Panel& panel = plan.panels[i];
                block.panels[i * 3] = {panel.x, panel.y, panel.width, panel.height};
                block.panels[i * 3 + 1] = {panel.radius, panel.blur, panel.tint, panel.opacity};
                block.panels[i * 3 + 2] = {panel.red, panel.green, panel.blue, 1.0F};
            }
            std::memcpy(composeBlock.mapped, &block, sizeof(block));
        }

        // The first use of a combination compiles its pipeline, which may take a moment.
        VkPipeline simulator = VK_NULL_HANDLE, beamformer = VK_NULL_HANDLE, viewer = VK_NULL_HANDLE;
        if (plan.simulate) {
            auto pipeline = perWave(simulators, simulateCode, plan.kinds.pointSource);
            if (!pipeline) return std::unexpected(pipeline.error());
            simulator = *pipeline;
        }
        if (plan.draft || plan.refine) {
            if (const auto found = beamformers.find(plan.kinds); found != beamformers.end()) {
                beamformer = found->second;
            } else {
                auto pipeline = specialized(beamformCode, plan.kinds);
                if (!pipeline) return std::unexpected(pipeline.error());
                beamformer = beamformers.emplace(plan.kinds, *pipeline).first->second;
            }
        }
        if (drawn) {
            auto pipeline = perWave(viewers, viewCode, plan.kinds.pointSource);
            if (!pipeline) return std::unexpected(pipeline.error());
            viewer = *pipeline;
        }

        // Where the image goes: into one that is shared with the window, or into memory for it.
        const bool given = plan.show && show && windowed;
        SharedImage* shared = given ? freeShared() : nullptr;
        bool copied = picture != nullptr && windowed, missed = false;
        if (given && shared == nullptr) {
            const std::scoped_lock lock{sharedMutex};
            missed = sharing.has_value();  // every image is still read
            copied = copied || !missed;
        }

        const VkCommandBuffer commands = frameCommands;
        const VkCommandBufferBeginInfo begin{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
        vk.vkBeginCommandBuffer(commands, &begin);
        // What a compute pass wrote is read by the next one, or by the composition.
        const auto settle = [&] {
            const VkMemoryBarrier barrier{.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
                                          .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT,
                                          .dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT};
            vk.vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 1,
                                    &barrier, 0, nullptr, 0, nullptr);
        };
        const auto stamp = [&](std::uint32_t index) {
            if (tick > 0.0) vk.vkCmdWriteTimestamp(commands, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, clock, index);
        };
        const auto engine = [&](VkPipeline pipeline, VkDescriptorSet set, const std::array<std::int32_t, 4>& work, std::uint32_t x, std::uint32_t y, std::uint32_t z) {
            vk.vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
            vk.vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, enginePipelineLayout, 0, 1, &set, 0, nullptr);
            vk.vkCmdPushConstants(commands, enginePipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(work), work.data());
            vk.vkCmdDispatch(commands, x, y, z);
        };
        if (tick > 0.0) vk.vkCmdResetQueryPool(commands, clock, 0, 4);
        stamp(0);
        if (plan.simulate) {
            // One dispatch per transmit: a run of samples of a channel per invocation.
            const auto elements = static_cast<std::uint32_t>(plan.frame.counts[0]), samples = static_cast<std::uint32_t>(plan.frame.counts[2]);
            for (int event = plan.simulate->first; event < plan.simulate->second; ++event) engine(simulator, engineSets[0], {event, 0, 0, 0}, (samples + run - 1) / run, (elements + 31) / 32, 1);
            settle();
        }
        stamp(1);
        for (const auto* pass : {&plan.draft, &plan.refine}) {
            if (!*pass || (*pass)->end <= (*pass)->first) continue;
            const std::size_t which = (*pass)->refined ? 1 : 0;
            const auto& size = plan.frame.grids[which].size;
            formed[which] = {static_cast<std::uint32_t>(size[0]), static_cast<std::uint32_t>(size[1]), static_cast<std::uint32_t>(size[2])};
            engine(beamformer, engineSets[which], {static_cast<std::int32_t>(which), static_cast<std::int32_t>((*pass)->first), static_cast<std::int32_t>((*pass)->end), 0},
                   (formed[which][0] + 7) / 8, formed[which][1], ((*pass)->end - (*pass)->first + 7) / 8);
            settle();
        }
        stamp(2);
        if (drawn) {
            engine(viewer, engineSets[0], {0, 0, 0, 0}, (std::min(plan.viewWidth, width) + 7) / 8, (std::min(plan.viewHeight, height) + 7) / 8, 1);
            settle();
            stamp(3);
            // The scene again, blurred, for the glass.
            vk.vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, blur);
            const auto step = [&](std::size_t set, const Image& from, const Image& to, float u, float v, bool up) {
                const BlurStep push{{u, v, 1.0F / static_cast<float>(from.width), 1.0F / static_cast<float>(from.height)}, {up ? 1.0F : 0.0F, 0, 0, 0}};
                vk.vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, blurPipelineLayout, 0, 1, &blurSets[set], 0, nullptr);
                vk.vkCmdPushConstants(commands, blurPipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
                vk.vkCmdDispatch(commands, (to.width + 7) / 8, (to.height + 7) / 8, 1);
                settle();
            };
            step(0, scene, half, viewU, viewV, false);
            step(1, half, quarter, 1.0F, 1.0F, false);
            step(2, quarter, eighth, 1.0F, 1.0F, false);
            step(3, eighth, glass, 1.0F, 1.0F, true);
        } else {
            stamp(3);
        }
        const auto composeInto = [&](VkRenderPass pass, VkFramebuffer framebuffer) {
            const VkRenderPassBeginInfo info{.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
                                             .renderPass = pass,
                                             .framebuffer = framebuffer,
                                             .renderArea = {{0, 0}, {width, height}}};
            vk.vkCmdBeginRenderPass(commands, &info, VK_SUBPASS_CONTENTS_INLINE);
            const VkViewport viewport{0.0F, 0.0F, static_cast<float>(width), static_cast<float>(height), 0.0F, 1.0F};
            const VkRect2D scissor{{0, 0}, {width, height}};
            vk.vkCmdSetViewport(commands, 0, 1, &viewport);
            vk.vkCmdSetScissor(commands, 0, 1, &scissor);
            vk.vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, compose);
            vk.vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, composePipelineLayout, 0, 1, &composeSet, 0, nullptr);
            vk.vkCmdDraw(commands, 3, 1, 0, 0);
            vk.vkCmdEndRenderPass(commands);
        };
        if (shared != nullptr) {
            composeInto(sharedPass, shared->framebuffer);
            handOver(commands, shared->image.image);
        }
        if (copied) {
            if (auto grown = grow(readback, VkDeviceSize{width} * height * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT); !grown) {
                copied = false;
                picture = nullptr;
            }
        }
        if (copied) {
            composeInto(picturePass, pictureFramebuffer);
            const VkBufferImageCopy region{.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {width, height, 1}};
            vk.vkCmdCopyImageToBuffer(commands, pictureImage.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.buffer, 1, &region);
            const VkMemoryBarrier written{.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT};
            vk.vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &written, 0, nullptr, 0, nullptr);
        }
        vk.vkEndCommandBuffer(commands);

        const VkSubmitInfo submit{.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &commands};
        vk.vkResetFences(device, 1, &frameFence);
        const auto before = std::chrono::steady_clock::now();
        {
            const std::scoped_lock lock{queueMutex};
            if (const auto r = vk.vkQueueSubmit(queue, 1, &submit, frameFence); r != VK_SUCCESS) return std::unexpected(failed("vkQueueSubmit", r));
        }
        if (const auto r = vk.vkWaitForFences(device, 1, &frameFence, VK_TRUE, patience); r != VK_SUCCESS) return std::unexpected(failed("vkWaitForFences", r));
        Timing timing;
        timing.missed = missed;
        timing.total = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - before).count();
        std::array<std::uint64_t, 4> times{};
        if (tick > 0.0 && vk.vkGetQueryPoolResults(device, clock, 0, 4, sizeof(times), times.data(), sizeof(std::uint64_t), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS &&
            std::ranges::is_sorted(times)) {
            timing.simulate = static_cast<double>(times[1] - times[0]) * tick;
            timing.beamform = static_cast<double>(times[2] - times[1]) * tick;
            timing.view = static_cast<double>(times[3] - times[2]) * tick;
        } else {
            // Without a clock on the device, the whole frame is counted to what it did the most of.
            (plan.simulate ? timing.simulate : plan.draft || plan.refine ? timing.beamform : timing.view) = timing.total;
        }
        timing.draftPeak = std::bit_cast<float>(peaks[0]);
        timing.refinedPeak = std::bit_cast<float>(peaks[1]);

        if (given) hand(shared, copied);

        if (picture != nullptr) {
            picture->width = width;
            picture->height = height;
            picture->rgba.resize(std::size_t{width} * height * 4);
            std::memcpy(picture->rgba.data(), readback.mapped, picture->rgba.size());
            for (std::size_t i = 0; i < picture->rgba.size(); i += 4) std::swap(picture->rgba[i], picture->rgba[i + 2]);
        }
        return timing;
    }

    [[nodiscard]] std::expected<std::vector<float>, std::string> readImage(bool refined) {
        const std::size_t which = refined ? 1 : 0;
        const auto& size = formed[which];
        const std::size_t voxels = std::size_t{size[0]} * size[1] * size[2];
        if (voxels == 0) return std::unexpected("no image is formed yet");
        const std::scoped_lock lock{uploadMutex};
        if (auto grown = grow(readback, voxels * 8, VK_BUFFER_USAGE_TRANSFER_DST_BIT); !grown) return std::unexpected(grown.error());
        auto copied = immediately([&](VkCommandBuffer commands) {
            const VkBufferImageCopy region{.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {size[0], size[1], size[2]}};
            vk.vkCmdCopyImageToBuffer(commands, volumes[which].image, VK_IMAGE_LAYOUT_GENERAL, readback.buffer, 1, &region);
        });
        if (!copied) return std::unexpected(copied.error());
        std::vector<float> decibels(voxels);
        const auto* halves = static_cast<const std::uint16_t*>(readback.mapped);
        for (std::size_t i = 0; i < voxels; ++i) decibels[i] = fromHalf(halves[i * 4]);
        return decibels;
    }

    void release() {
        if (device != VK_NULL_HANDLE) {
            vk.vkDeviceWaitIdle(device);
            dropWindowImages();
            // Whoever still reads one holds its memory by a descriptor of its own.
            for (const auto& former : formerImages) destroy(*former);
            formerImages.clear();
            destroy(palette);
            for (auto& image : volumes) destroy(image);
            for (auto* buffer : {&frameBlock, &composeBlock, &staging, &readback, &elementsBuffer, &scatterersBuffer, &channels, &stats}) destroy(*buffer);
            for (const auto& [key, pipeline] : beamformers) vk.vkDestroyPipeline(device, pipeline, nullptr);
            for (const auto pipeline : {blur, compose, simulators[0], simulators[1], viewers[0], viewers[1]})
                if (pipeline != VK_NULL_HANDLE) vk.vkDestroyPipeline(device, pipeline, nullptr);
            for (const auto code : {simulateCode, beamformCode, viewCode})
                if (code != VK_NULL_HANDLE) vk.vkDestroyShaderModule(device, code, nullptr);
            for (const auto layout : {enginePipelineLayout, blurPipelineLayout, composePipelineLayout})
                if (layout != VK_NULL_HANDLE) vk.vkDestroyPipelineLayout(device, layout, nullptr);
            for (const auto layout : {engineLayout, blurLayout, composeLayout})
                if (layout != VK_NULL_HANDLE) vk.vkDestroyDescriptorSetLayout(device, layout, nullptr);
            if (pool != VK_NULL_HANDLE) vk.vkDestroyDescriptorPool(device, pool, nullptr);
            if (linear != VK_NULL_HANDLE) vk.vkDestroySampler(device, linear, nullptr);
            for (const auto pass : {sharedPass, picturePass})
                if (pass != VK_NULL_HANDLE) vk.vkDestroyRenderPass(device, pass, nullptr);
            for (const auto fence : {frameFence, uploadFence})
                if (fence != VK_NULL_HANDLE) vk.vkDestroyFence(device, fence, nullptr);
            if (clock != VK_NULL_HANDLE) vk.vkDestroyQueryPool(device, clock, nullptr);
            for (const auto commandPool : {framePool, uploadPool})
                if (commandPool != VK_NULL_HANDLE) vk.vkDestroyCommandPool(device, commandPool, nullptr);
            vk.vkDestroyDevice(device, nullptr);
            device = VK_NULL_HANDLE;
        }
        if (instance != VK_NULL_HANDLE) {
            vk.vkDestroyInstance(instance, nullptr);
            instance = VK_NULL_HANDLE;
        }
    }
};

Renderer::Renderer() : impl(std::make_unique<Impl>()) {}
Renderer::~Renderer() = default;

std::string Renderer::start(std::string_view preferredDevice, ShowImage show) {
    impl->show = std::move(show);
    return impl->start(preferredDevice);
}

std::vector<SharedFormat> Renderer::sharedFormats(std::span<const SharedFormat> accepted) {
    std::vector<SharedFormat> common;
    if (!impl->canShare) return common;
    const auto own = impl->modifiers();
    // Without alpha first: whoever shows an opaque image need not look for what is behind it.
    for (const auto fourcc : {fourccXrgb, fourccArgb})
        for (const auto& [modifier, planes] : own)
            if (std::ranges::contains(accepted, SharedFormat{fourcc, modifier})) common.push_back({fourcc, modifier});
    std::ranges::stable_partition(common, [](const SharedFormat& format) { return format.modifier != 0; });  // rows in order: the slowest, last
    return common;
}
std::expected<SharedProbe, std::string> Renderer::probe(const SharedFormat& format) { return impl->probe(format); }
void Renderer::share(std::optional<SharedFormat> format) {
    const std::scoped_lock lock{impl->sharedMutex};
    impl->sharing = impl->canShare ? format : std::nullopt;
}

std::string Renderer::deviceName() const { return impl->name; }
bool Renderer::software() const { return impl->cpu; }

void Renderer::resize(std::uint32_t width, std::uint32_t height) {
    if (width == impl->wantedWidth && height == impl->wantedHeight) return;
    impl->wantedWidth = width;
    impl->wantedHeight = height;
    impl->stale = true;
}

std::expected<std::pair<std::uint32_t, std::uint32_t>, std::string> Renderer::extent() {
    if (impl->stale.exchange(false)) {
        if (auto rebuilt = impl->rebuild(); !rebuilt) return std::unexpected(rebuilt.error());
    }
    return std::pair{impl->width, impl->height};
}

void Renderer::setPalette(std::span<const std::uint8_t> rgba) {
    if (rgba.size() < paletteSize * 4) return;
    const std::scoped_lock lock{impl->uploadMutex};
    static_cast<void>(impl->fill(impl->palette, rgba.data(), paletteSize * 4, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL));
}

std::expected<Timing, std::string> Renderer::render(const FramePlan& plan, Picture* picture) { return impl->render(plan, picture); }
std::expected<std::vector<float>, std::string> Renderer::readImage(bool refined) { return impl->readImage(refined); }

}  // namespace beamformers::engine
