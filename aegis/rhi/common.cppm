module;
#include "aegis/core/flags.h"

export module aegis.rhi:common;
import std;

export namespace aegis::rhi
{
using TimelineValue = std::uint64_t;

enum class Format
{
    Unknown,
    // 8-bit
    R8_UNORM,
    RG8_UNORM,
    RGBA8_UNORM,
    RGBA8_SRGB,
    BGRA8_UNORM,
    BGRA8_SRGB,
    // 10/11-bit packed
    RGB10A2_UNORM,
    B10G11R11_UFLOAT,
    // 16-bit
    R16_UNORM,
    RG16_UNORM,
    RG16_SFLOAT,
    RGBA16_UNORM,
    RGBA16_SFLOAT,
    // 32-bit
    R32_SFLOAT,
    RG32_SFLOAT,
    RGB32_SFLOAT,
    RGBA32_SFLOAT,
    // Depth/Stencil
    D32_SFLOAT,
    D24_UNORM_S8_UINT,
    D32_SFLOAT_S8_UINT,
};

/// @brief The enumerator's name, e.g. "RGBA16_SFLOAT", for tools and logs.
[[nodiscard]] constexpr auto formatName(Format format) noexcept -> std::string_view
{
    switch (format)
    {
    case Format::Unknown: return "Unknown";
    case Format::R8_UNORM: return "R8_UNORM";
    case Format::RG8_UNORM: return "RG8_UNORM";
    case Format::RGBA8_UNORM: return "RGBA8_UNORM";
    case Format::RGBA8_SRGB: return "RGBA8_SRGB";
    case Format::BGRA8_UNORM: return "BGRA8_UNORM";
    case Format::BGRA8_SRGB: return "BGRA8_SRGB";
    case Format::RGB10A2_UNORM: return "RGB10A2_UNORM";
    case Format::B10G11R11_UFLOAT: return "B10G11R11_UFLOAT";
    case Format::R16_UNORM: return "R16_UNORM";
    case Format::RG16_UNORM: return "RG16_UNORM";
    case Format::RG16_SFLOAT: return "RG16_SFLOAT";
    case Format::RGBA16_UNORM: return "RGBA16_UNORM";
    case Format::RGBA16_SFLOAT: return "RGBA16_SFLOAT";
    case Format::R32_SFLOAT: return "R32_SFLOAT";
    case Format::RG32_SFLOAT: return "RG32_SFLOAT";
    case Format::RGB32_SFLOAT: return "RGB32_SFLOAT";
    case Format::RGBA32_SFLOAT: return "RGBA32_SFLOAT";
    case Format::D32_SFLOAT: return "D32_SFLOAT";
    case Format::D24_UNORM_S8_UINT: return "D24_UNORM_S8_UINT";
    case Format::D32_SFLOAT_S8_UINT: return "D32_SFLOAT_S8_UINT";
    }
    return "Unknown";
}

// clang-format off
/// @brief Shader stages as a flag set. A pipeline's shader names exactly one; a ResourceState may name several.
enum class ShaderStage : std::uint32_t
{
    None     = 0,
    Vertex   = 1 << 0,
    Fragment = 1 << 1,
    Compute  = 1 << 2,
    Task     = 1 << 3,
    Mesh     = 1 << 4,
    /// @brief Every stage, for readers not known in advance (an uploaded texture). Synchronizes with all
    ///        commands, so a barrier never names a stage the device has not enabled (task, mesh).
    All      = Vertex | Fragment | Compute | Task | Mesh,
};
// clang-format on

AEGIS_FLAGS(ShaderStage)

/// @brief The kind of access in a ResourceState. One kind per state, so each maps to one image layout.
enum class Access
{
    Unknown, // Contents are discarded; waits for all prior work, so a reused resource is safe
    ColorAttachment,
    DepthWrite,   // Depth tested and written
    DepthRead,    // Depth tested only (read-only attachment); with stages, also sampled by those stages
    ShaderRead,   // Sampled, or read through a buffer device address
    StorageRead,  // Read as a storage image or buffer
    StorageWrite, // Written as a storage image or buffer; includes reads, so a read-modify-write is one state
    IndirectRead, // Buffers only: indirect draw / dispatch arguments
    CopySrc,
    CopyDst,
    Present,
    HostRead, // Buffers only: read by the CPU through its mapping, after the GPU wrote it
};

/// @brief How a resource is used: an access kind and the shader stages that use it. Only ShaderRead,
///        StorageRead and StorageWrite (which need at least one stage) and DepthRead (whose stages, if any,
///        also sample it) take stages. Each state maps to a layout plus the stages and accesses that
///        synchronize it; barriers are formed from a pair, the resource's previous and next state.
/// @note Name states with the constants and factories below, e.g. ResourceState::copySrc or
///       ResourceState::shaderRead(ShaderStage::Fragment | ShaderStage::Compute).
struct ResourceState
{
    Access access{ Access::Unknown };
    ShaderStage stages{ ShaderStage::None };

    static const ResourceState unknown;
    static const ResourceState colorAttachment;
    static const ResourceState depthWrite;
    static const ResourceState indirectRead;
    static const ResourceState copySrc;
    static const ResourceState copyDst;
    static const ResourceState present;
    static const ResourceState hostRead;

    /// @brief A read-only depth attachment, also sampled by 'sampledBy' when it names any stages.
    [[nodiscard]] static constexpr auto depthRead(ShaderStage sampledBy = ShaderStage::None) noexcept -> ResourceState
    {
        return ResourceState{ .access = Access::DepthRead, .stages = sampledBy };
    }

    [[nodiscard]] static constexpr auto shaderRead(ShaderStage stages) noexcept -> ResourceState
    {
        return ResourceState{ .access = Access::ShaderRead, .stages = stages };
    }

    [[nodiscard]] static constexpr auto storageRead(ShaderStage stages) noexcept -> ResourceState
    {
        return ResourceState{ .access = Access::StorageRead, .stages = stages };
    }

    [[nodiscard]] static constexpr auto storageWrite(ShaderStage stages) noexcept -> ResourceState
    {
        return ResourceState{ .access = Access::StorageWrite, .stages = stages };
    }

    auto operator==(const ResourceState&) const -> bool = default;
};

inline constexpr ResourceState ResourceState::unknown{ .access = Access::Unknown };
inline constexpr ResourceState ResourceState::colorAttachment{ .access = Access::ColorAttachment };
inline constexpr ResourceState ResourceState::depthWrite{ .access = Access::DepthWrite };
inline constexpr ResourceState ResourceState::indirectRead{ .access = Access::IndirectRead };
inline constexpr ResourceState ResourceState::copySrc{ .access = Access::CopySrc };
inline constexpr ResourceState ResourceState::copyDst{ .access = Access::CopyDst };
inline constexpr ResourceState ResourceState::present{ .access = Access::Present };
inline constexpr ResourceState ResourceState::hostRead{ .access = Access::HostRead };

enum class AttachmentLoadOp
{
    Load,
    Clear,
    DontCare,
};

enum class AttachmentStoreOp
{
    Store,
    DontCare,
    None,
};

enum class CompareOp
{
    Never,
    Less,
    Equal,
    LessOrEqual,
    Greater,
    NotEqual,
    GreaterOrEqual,
    Always,
};

enum class FrontFace
{
    CounterClockwise,
    Clockwise,
};

/// @brief How a fragment's color combines with the attachment's.
enum class BlendMode
{
    None,          // Overwrite
    Alpha,         // Straight alpha: src * srcAlpha + dst * (1 - srcAlpha)
    Additive,      // src * srcAlpha + dst; the attachment's alpha stays
    Premultiplied, // Premultiplied alpha: src + dst * (1 - srcAlpha)
};

// clang-format off
enum class BufferUsage : std::uint32_t
{
    None                = 0,
    Vertex              = 1 << 0,
    Index               = 1 << 1,
    Uniform             = 1 << 2,
    Storage             = 1 << 3,
    Indirect            = 1 << 4,
    TransferSrc         = 1 << 5,
    TransferDst         = 1 << 6,
    ShaderDeviceAddress = 1 << 7, // Enables Buffer::deviceAddress()
};
// clang-format on

AEGIS_FLAGS(BufferUsage)

/// @brief Dimensionality of an image. Cube is a 2D image whose array layers are cube faces (a multiple
///        of 6, square extent); it is what makes an image cube-compatible.
enum class ImageType
{
    Dim1D,
    Dim2D,
    Dim3D,
    Cube,
};

/// @brief How a view interprets an image. Must match what the shader declares, e.g. Texture2D is
///        Dim2D, TextureCube is Cube, and RWTexture2DArray over cube faces is Dim2DArray.
enum class ImageViewType
{
    Dim1D,
    Dim2D,
    Dim3D,
    Cube,
    Dim1DArray,
    Dim2DArray,
    CubeArray,
};

/// @brief What a component of a view reads: the image's component of the same place (Identity), a constant, or the
///        image's component named.
enum class ComponentSwizzle
{
    Identity,
    Zero,
    One,
    Red,
    Green,
    Blue,
    Alpha,
};

/// @brief What each component read through an image view is; the default is the image as it is.
struct Swizzle
{
    ComponentSwizzle r{ ComponentSwizzle::Identity };
    ComponentSwizzle g{ ComponentSwizzle::Identity };
    ComponentSwizzle b{ ComponentSwizzle::Identity };
    ComponentSwizzle a{ ComponentSwizzle::Identity };

    [[nodiscard]] friend constexpr auto operator==(const Swizzle&, const Swizzle&) noexcept -> bool = default;
};

// clang-format off
enum class ImageUsage : std::uint32_t
{
    None                   = 0,
    Sampled                = 1 << 0,
    Storage                = 1 << 1,
    ColorAttachment        = 1 << 2,
    DepthStencilAttachment = 1 << 3,
    TransferSrc            = 1 << 4,
    TransferDst            = 1 << 5,
};
// clang-format on

AEGIS_FLAGS(ImageUsage)

enum class MemoryUsage
{
    GpuOnly,  // Device local, no CPU access
    CpuWrite, // Persistent map, sequential write (staging, uniforms)
    CpuRead,  // Persistent map, random read + cached (readback)
};

enum class Filter
{
    Nearest,
    Linear,
};

enum class SamplerMipmapMode
{
    Nearest,
    Linear,
};

enum class SamplerAddressMode
{
    Repeat,
    MirroredRepeat,
    ClampToEdge,
    ClampToBorder, // Border is always opaque black
};

/// @brief How finished images reach the display (Swapchain). Every surface has Fifo, only some have the others.
enum class PresentMode
{
    Mailbox,   // The newest image at each refresh, without tearing; rendering isn't held back
    Fifo,      // Vsync: every image in its turn, one per refresh; rendering waits for the display
    Immediate, // At once: never waits and may tear
};

/// @brief Where a timestamp is taken: once all previously submitted commands have reached that
///        stage. Bracket timed work with TopOfPipe before it and AllCommands after it.
enum class TimestampStage
{
    TopOfPipe,
    AllCommands,
};

struct Extent2D
{
    std::uint32_t x{ 0 };
    std::uint32_t y{ 0 };

    constexpr Extent2D(std::uint32_t x, std::uint32_t y) :
        x{ x },
        y{ y }
    {
    }

    explicit constexpr Extent2D(std::pair<std::uint32_t, std::uint32_t> pair) :
        x{ pair.first },
        y{ pair.second }
    {
    }

    constexpr auto operator==(const Extent2D&) const -> bool = default;
};

/// @brief A rectangle of an image in texels: its top-left corner (x, y) and its extent.
struct Rect2D
{
    std::uint32_t x{ 0 };
    std::uint32_t y{ 0 };
    Extent2D extent{ 0, 0 };

    constexpr auto operator==(const Rect2D&) const -> bool = default;
};

struct Extent3D
{
    std::uint32_t x;
    std::uint32_t y;
    std::uint32_t z;

    constexpr Extent3D(std::uint32_t x, std::uint32_t y, std::uint32_t z) :
        x{ x },
        y{ y },
        z{ z }
    {
    }

    explicit constexpr Extent3D(Extent2D extent) :
        x{ extent.x },
        y{ extent.y },
        z{ 1 }
    {
    }

    constexpr auto operator==(const Extent3D&) const -> bool = default;

    [[nodiscard]] constexpr auto toExtent2D() const noexcept -> Extent2D { return { x, y }; }
};

/// @brief A texel position in an image: its corner nearest the origin.
struct Offset3D
{
    std::uint32_t x{ 0 };
    std::uint32_t y{ 0 };
    std::uint32_t z{ 0 };

    constexpr auto operator==(const Offset3D&) const -> bool = default;
};

struct ClearColor
{
    float r{ 0.0f };
    float g{ 0.0f };
    float b{ 0.0f };
    float a{ 0.0f };
};

struct ClearDepthStencil
{
    float depth{ 1.0f };
    std::uint32_t stencil{ 0 };
};

using ClearValue = std::variant<ClearColor, ClearDepthStencil>;
}
