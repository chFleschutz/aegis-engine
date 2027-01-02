export module aegis.editor.core:error;
import std;
import aegis.reflect;
import aegis.serialize;
import aegis.ui;
import aegis.world;

export namespace aegis::editor
{
enum class ErrorCode
{
    NotEditable,        // An entity to edit is null, destroyed or part of a scene instance (whose fields may be overridden)
    MissingEntity,      // An entity an edit names by its StableId is gone, or a target entity is null or destroyed
    UnknownType,        // No type is registered under the name an edit or a script names
    UnknownField,       // The type has no field of the name an edit names
    WrongCategory,      // The type is not a component with storage, or not a script, where one is needed
    MissingComponent,   // The entity lacks the component or script to change, remove or detach
    DuplicateComponent, // The entity already has the component an edit adds
    RequiredComponent,  // The component is required, so it cannot be removed
    InstanceLink,       // A holder's SceneInstance, which cannot be added or removed by itself (isInstanceLink)
    WrongComponent,     // Pasted fields of another component than the one pasted onto
    InvalidPath,        // A typed scene file name that is no path in the content folder
    FileExists,         // The file to create (Save As, a new asset) exists already
    FileFailed,         // A file or folder could not be opened, read, created, written or replaced
    JsonFailed,         // JSON that does not parse or cannot be written (preferences, recent scenes, copied fields)
    SerializeFailed,    // Capturing or instantiating a scene, or writing its file, failed; the cause is in Error::serialize
    ReflectFailed,      // The type registry refused; the cause is in Error::reflect
    HierarchyFailed,    // The hierarchy refused a change; the cause is in Error::hierarchy
    AssetFailed,        // The asset library refused; its text is in Error::assets
    MissingMaterial,    // A material file an edit names is not open in the editor (MaterialDocuments)
    InstanceCycle,      // An instance that would hold the scene it is part of, directly or through its own instances
    MissingDocument,    // A UI document an edit names is not open in the editor (EditedUiDocuments)
    MissingControl,     // A control an edit names by its control ID is not in its UI document
    InvalidName,        // A control name that is empty, has a '/' or is a sibling's (checkControlName), or a socket name that is empty or taken (checkSocketName)
    RootControl,        // The root control of a UI document, which can't be deleted, duplicated or moved
    TakenControlId,     // A control ID an edit restores is zero or in its UI document already
    UiFailed,           // The control tree refused a change, or a control could not be created; the cause is in Error::ui
    MissingSkeleton,    // A skeleton an edit names is not open in the editor (SkeletonDocuments), or a reimport removed it
    MissingSettings,    // The import settings an edit names are not open in the editor (ImportSettingsDocuments), or their file is gone
    MissingSocket,      // A socket an edit names by its name is not in its skeleton
};

struct Error
{
    ErrorCode code;
    std::string message;
    std::optional<serialize::Error> serialize;      // Set when a scene capture, instantiation or file write is the cause
    std::optional<reflect::Error> reflect;          // Set when the type registry is the cause
    std::optional<world::HierarchyError> hierarchy; // Set when the hierarchy is the cause
    std::optional<ui::Error> ui;                    // Set when a control tree or the control factory is the cause
    std::string assets;                             // The asset library's error as text (describe(AssetLibraryError) at the call site): the editor core does not link it
};

[[nodiscard]] inline auto makeError(ErrorCode code, std::string message) -> std::unexpected<Error>
{
    return std::unexpected{ Error{ .code = code, .message = std::move(message) } };
}

/// @brief Wraps a failed scene capture, instantiation or file write; the code is ErrorCode::SerializeFailed.
[[nodiscard]] inline auto makeError(const serialize::Error& cause, std::string message) -> std::unexpected<Error>
{
    return std::unexpected{ Error{ .code = ErrorCode::SerializeFailed, .message = std::move(message), .serialize = cause } };
}

/// @brief Wraps a refusal of the type registry; the code is ErrorCode::ReflectFailed.
[[nodiscard]] inline auto makeError(const reflect::Error& cause, std::string message) -> std::unexpected<Error>
{
    return std::unexpected{ Error{ .code = ErrorCode::ReflectFailed, .message = std::move(message), .reflect = cause } };
}

/// @brief Wraps a refusal of the hierarchy; the code is ErrorCode::HierarchyFailed.
[[nodiscard]] inline auto makeError(world::HierarchyError cause, std::string message) -> std::unexpected<Error>
{
    return std::unexpected{ Error{ .code = ErrorCode::HierarchyFailed, .message = std::move(message), .hierarchy = cause } };
}

/// @brief Wraps a refusal of a control tree or the control factory; the code is ErrorCode::UiFailed.
[[nodiscard]] inline auto makeError(const ui::Error& cause, std::string message) -> std::unexpected<Error>
{
    return std::unexpected{ Error{ .code = ErrorCode::UiFailed, .message = std::move(message), .ui = cause } };
}

/// @brief Wraps the asset library's error text; the code is ErrorCode::AssetFailed.
[[nodiscard]] inline auto makeAssetError(std::string cause, std::string message) -> std::unexpected<Error>
{
    return std::unexpected{ Error{ .code = ErrorCode::AssetFailed, .message = std::move(message), .assets = std::move(cause) } };
}

/// @brief Name of an error code as written by describe(), e.g. "NotEditable".
[[nodiscard]] auto errorCodeName(ErrorCode code) noexcept -> std::string_view;

/// @brief The one place an Error is turned into text: "<code>: <message> (<cause>)".
[[nodiscard]] auto describe(const Error& error) -> std::string;
}
