export module aegis.reflect:registry;
import std;
import :conversion;
import :declared_fields;
import :error;
import :type_info;
import :value;

export namespace aegis::reflect
{
class TypeRegistry;

// Adds fields to a type that was just registered. Returned by TypeRegistry::component / script / settings / control /
// gameState; every call returns the builder, so fields chain. An error (a duplicate name) does not stop the
// chain: the first one is kept and reported by status(), and the offending call changes nothing. The registry keeps
// each type's first error too, so TypeRegistry::validate reports it after the builder is gone. The fields T declares with
// AEGIS_FIELD (aegis/reflect/field.h) are registered by then, and T's static `describe(auto& type)` was called with the
// builder; their errors are kept the same way.
template<class T>
class TypeBuilder
{
public:
    // Registers `member` (a data member of T or of a base of T) under `name`, with the editor metadata
    // `meta`. The member's type must have a FieldConversion; an unsupported type is a compile error here.
    // Metadata that does not fit the field's kind fails with InvalidMeta, and the field is not added.
    template<class Owner, class Member>
        requires std::derived_from<T, Owner>
    auto field(std::string_view name, Member Owner::* member, FieldMeta meta = {}) -> TypeBuilder&
    {
        using Conversion = FieldConversion<Member>;

        auto info = startField<Member>(name, std::move(meta));
        if (!info)
            return *this;
        info->getter = [member](const void* object) -> Value { return Conversion::toValue(static_cast<const T*>(object)->*member); };
        info->setter = [member](void* object, const Value& value) -> std::expected<void, Error> {
            auto converted = Conversion::fromValue(value);
            if (!converted)
                return std::unexpected{ converted.error() };
            static_cast<T*>(object)->*member = std::move(*converted);
            return {};
        };
        if constexpr (SlotAssetRef<Member>)
        {
            using Traits = AssetFieldTraits<Member>;
            info->assetSlot = AssetSlotAccess{
                .hasSlot = [member](const void* object) { return Traits::slot(static_cast<const T*>(object)->*member) != nullptr; },
                .setSlot = [member](void* object, std::shared_ptr<void> slot) {
                    auto& ref = static_cast<T*>(object)->*member;
                    ref = Traits::make(Traits::id(ref), std::move(slot)); },
            };
        }
        return addField(std::move(*info));
    }

    // Registers a field T reaches through accessors instead of a data member: `get(const T&)` returns the value,
    // `set(T&, value)` stores it. For state no member holds as a field type (one alternative of a std::variant).
    // Readers (the scene loader) set fields in the order they were registered, so register a field that others
    // depend on first. Otherwise like field().
    template<class Get, class Set>
        requires std::invocable<const Get&, const T&>
    auto property(std::string_view name, Get get, Set set, FieldMeta meta = {}) -> TypeBuilder&
    {
        using Member = std::remove_cvref_t<std::invoke_result_t<const Get&, const T&>>;
        static_assert(std::invocable<const Set&, T&, Member>, "the setter must take the owning type and the getter's value type");
        using Conversion = FieldConversion<Member>;

        auto info = startField<Member>(name, std::move(meta));
        if (!info)
            return *this;
        if constexpr (SlotAssetRef<Member>)
        {
            using Traits = AssetFieldTraits<Member>;
            info->assetSlot = AssetSlotAccess{
                .hasSlot = [get](const void* object) { return Traits::slot(get(*static_cast<const T*>(object))) != nullptr; },
                .setSlot = [get, set](void* object, std::shared_ptr<void> slot) {
                    auto& owner = *static_cast<T*>(object);
                    const Member ref = get(std::as_const(owner));
                    set(owner, Traits::make(Traits::id(ref), std::move(slot))); },
            };
        }
        info->getter = [get = std::move(get)](const void* object) -> Value { return Conversion::toValue(get(*static_cast<const T*>(object))); };
        info->setter = [set = std::move(set)](void* object, const Value& value) -> std::expected<void, Error> {
            auto converted = Conversion::fromValue(value);
            if (!converted)
                return std::unexpected{ converted.error() };
            set(*static_cast<T*>(object), std::move(*converted));
            return {};
        };
        return addField(std::move(*info));
    }

    // Makes the field `name`, registered already, the one the next activeWhen or state is about, in place of the one
    // registered just before: for a condition on a field declared with AEGIS_FIELD. Fails with UnknownField when the type
    // has no field `name`; an activeWhen or state after that does nothing.
    auto select(std::string_view name) -> TypeBuilder&
    {
        const FieldInfo* field = m_info->findField(name);
        if (!field)
        {
            m_selection = Selection::Failed;
            return fail(ErrorCode::UnknownField, std::format("type '{}' has no field '{}' to select", m_info->name, name));
        }
        m_selection = Selection::Field;
        m_selected = static_cast<std::size_t>(field - m_info->fields.data());
        return *this;
    }

    // Makes the field registered just before, or selected (select), active only while the Enum field `controller`,
    // registered before it, holds one of `values` (FieldInfo::activeWhen): `.property("radius", ...).activeWhen("shape", ShapeType::Sphere,
    // ShapeType::Capsule)`. Fails with InvalidMeta, adding nothing, when no field was registered through the builder or
    // selected yet, the field has a condition already, `controller` is no Enum field registered before it or a value is
    // none of its enumerators. After a field, property or select call that failed it does nothing: the chain has failed
    // already.
    template<class E, class... Rest>
        requires std::is_enum_v<E> && (std::same_as<Rest, E> && ...)
    auto activeWhen(std::string_view controller, E value, Rest... rest) -> TypeBuilder&
    {
        if (m_selection == Selection::Failed)
            return *this;
        if (m_selection == Selection::None)
            return fail(ErrorCode::InvalidMeta, std::format("type '{}': a condition on '{}' needs a field registered or selected before it", m_info->name, controller));

        FieldInfo& field = m_info->fields[m_selected];
        if (field.activeWhen)
            return fail(ErrorCode::InvalidMeta, std::format("field '{}' of type '{}' already has a condition", field.name, m_info->name));
        const auto earlier = std::span{ m_info->fields }.first(m_selected);
        const auto found = std::ranges::find_if(earlier, [&](const FieldInfo& info) { return info.name == controller; });
        if (found == earlier.end())
            return fail(ErrorCode::InvalidMeta, std::format("field '{}' of type '{}': no field '{}' is registered before it", field.name, m_info->name, controller));
        if (found->kind != FieldKind::Enum)
            return fail(ErrorCode::InvalidMeta, std::format("field '{}' of type '{}': its controller '{}' is no Enum field", field.name, m_info->name, controller));

        FieldCondition condition{ .field = found->name };
        for (const auto number : { static_cast<std::int64_t>(std::to_underlying(value)), static_cast<std::int64_t>(std::to_underlying(rest))... })
        {
            if (!std::ranges::contains(found->enumEntries, number, &EnumEntry::value))
                return fail(ErrorCode::InvalidMeta, std::format("field '{}' of type '{}': {} is none of the enumerators of '{}'", field.name, m_info->name, number, controller));
            condition.values.push_back(number);
        }
        field.activeWhen = std::move(condition);
        return *this;
    }

    // Makes the field registered just before, or selected (select), a state field (FieldInfo::state): run-time state that
    // save games keep and scene files leave out (a body's velocity, a script's "already launched" flag). It also makes the field read-only,
    // so the inspector shows its value without letting edit mode set one that no scene file keeps. A type's migrations
    // run on scene files and save games alike, so a migration must not assume a state field is present. Fails with
    // InvalidMeta, changing nothing, when no field was registered through the builder or selected yet. After a field,
    // property or select call that failed it does nothing: the chain has failed already.
    auto state() -> TypeBuilder&
    {
        if (m_selection == Selection::Failed)
            return *this;
        if (m_selection == Selection::None)
            return fail(ErrorCode::InvalidMeta, std::format("type '{}': state() needs a field registered or selected before it", m_info->name));

        FieldInfo& field = m_info->fields[m_selected];
        field.state = true;
        field.meta.readOnly = true;
        return *this;
    }

    // The name an editor shows for the type (TypeInfo::displayName), when it differs from the registered one.
    auto displayName(std::string_view displayName) -> TypeBuilder&
    {
        m_info->meta.displayName = displayName;
        return *this;
    }

    // The group the editor lists the type under ("Lighting").
    auto category(std::string_view category) -> TypeBuilder&
    {
        m_info->meta.category = category;
        return *this;
    }

    // What the editor says about the type while the mouse is over its name (TypeMeta::tooltip).
    auto tooltip(std::string_view tooltip) -> TypeBuilder&
    {
        m_info->meta.tooltip = tooltip;
        return *this;
    }

    // Marks the type as one every entity has and none can remove (TypeMeta::required).
    auto required() -> TypeBuilder&
    {
        m_info->meta.required = true;
        return *this;
    }

    // Records B as a base of T, so TypeInfo::as<B> can convert an instance's address to a B*.
    template<class B>
    auto base() -> TypeBuilder&
    {
        static_assert(std::derived_from<T, B>, "B must be a base class of T");
        m_info->upcasts[std::type_index{ typeid(B) }] = [](void* object) -> void* {
            return static_cast<B*>(static_cast<T*>(object));
        };
        return *this;
    }

    // Sets the version of the type's saved form (1 by default). Raise it when the saved form changes, and
    // add the migration from the previous version. TypeRegistry::validate checks the version against the migrations,
    // so the two may come in either order.
    auto version(std::uint32_t version) -> TypeBuilder&
    {
        if (version == 0)
            return fail(ErrorCode::InvalidVersion, std::format("type '{}' needs a version of at least 1", m_info->name));
        m_info->version = version;
        return *this;
    }

    // Adds the migration from version `from` to `from + 1`. TypeRegistry::validate checks that `from` is below the
    // type's version and that the migrations run without a gap up to it.
    auto migration(std::uint32_t from, Migration migrate) -> TypeBuilder&
    {
        if (from == 0)
            return fail(ErrorCode::InvalidVersion, std::format("type '{}' has no version 0 to migrate from", m_info->name));
        if (m_info->migrations.contains(from))
            return fail(ErrorCode::InvalidVersion, std::format("type '{}' already has a migration from version {}", m_info->name, from));
        m_info->migrations.emplace(from, std::move(migrate));
        return *this;
    }

    // Records an earlier name of the type, so TypeRegistry::find still finds it under that name.
    auto alias(std::string_view oldName) -> TypeBuilder&;

    // Records an earlier name of the field `name`, so files that use it still load.
    auto fieldAlias(std::string_view oldName, std::string_view name) -> TypeBuilder&
    {
        if (!m_info->findField(name))
            return fail(ErrorCode::UnknownField, std::format("type '{}' has no field '{}' to alias", m_info->name, name));
        if (m_info->findField(oldName))
            return fail(ErrorCode::DuplicateName, std::format("type '{}' already has a field '{}'", m_info->name, oldName));
        m_info->fieldAliases.emplace(std::string{ oldName }, std::string{ name });
        return *this;
    }

    // Attaches `data` to the type, found again with TypeInfo::attachment<X>(). A later attach replaces it.
    template<class X>
    auto attach(X data) -> TypeBuilder&
    {
        m_info->attachments[std::type_index{ typeid(X) }] = std::make_shared<const X>(std::move(data));
        return *this;
    }

    // Records the components C... as needed by T, a script, on its entity (TypeInfo::needs). Each may be registered later:
    // TypeRegistry::validate checks them. A second call adds to the first, so a derived class's `describe` can call its
    // base's. Fails with InvalidMeta for a type that is no script. In a `describe(auto& type)` the call is
    // `type.template needs<C>()`.
    template<class... C>
        requires(sizeof...(C) > 0)
    auto needs() -> TypeBuilder&
    {
        if (m_info->category != TypeCategory::Script)
            return fail(ErrorCode::InvalidMeta, std::format("type '{}' is no script: only a script needs components", m_info->name));
        for (const auto component : { std::type_index{ typeid(C) }... })
        {
            if (!std::ranges::contains(m_info->needs, component))
                m_info->needs.push_back(component);
        }
        return *this;
    }

    // Makes TypeRegistry::neededComponents refuse a needed component without an attachment X: what the code that runs the
    // scripts reaches it through (registerScript in aegis.scripting names the world's ComponentStorage).
    template<class X>
    auto neededAttachment() -> TypeBuilder&
    {
        m_info->neededAttachment = std::type_index{ typeid(X) };
        return *this;
    }

    // Ok while every call so far succeeded.
    [[nodiscard]] auto status() const -> const std::expected<void, Error>& { return m_status; }

    [[nodiscard]] auto info() const -> const TypeInfo& { return *m_info; }

private:
    friend class TypeRegistry;
    TypeBuilder(TypeRegistry* registry, TypeInfo* info) :
        m_registry(registry),
        m_info(info)
    {
    }

    // Registers the fields T declares with AEGIS_FIELD, then calls its static `describe`, if it has one, with the builder.
    // Neither leaves a field selected for what is chained on the builder later.
    auto registerDeclared() -> void
    {
        auto add = [this](std::string_view name, auto member, const FieldOptions& options) {
            field(name, member, options.meta());
            if (m_selection == Selection::Failed)
                return;
            if (options.state)
                state();
            if (!options.formerly.empty())
                fieldAlias(options.formerly, name);
        };
        FieldAccess::forEach<T>(add);
        m_selection = Selection::None;

        if constexpr (requires(TypeBuilder& type) { T::describe(type); })
        {
            T::describe(*this);
            m_selection = Selection::None;
        }
        else
        {
            static_assert(!detail::HasMemberDescribe<T> && !requires { &T::describe; } && !FieldAccess::canDescribe<T, TypeBuilder>(), "the type has a 'describe' the registry can't call: make it `public: static void describe(auto& type)`");
        }
    }

    // Starts the field `name` of member type Member for field() and property(): checks the name and `meta`, and fills
    // in what Member's FieldConversion gives (the kind, enum entries, asset types). None if a check failed, which the
    // status records; the caller adds the accessors, then addField.
    template<class Member>
    auto startField(std::string_view name, FieldMeta meta) -> std::optional<FieldInfo>
    {
        using Conversion = FieldConversion<Member>;

        m_selection = Selection::Failed;
        if (m_info->findField(name))
        {
            fail(ErrorCode::DuplicateName, std::format("type '{}' already has a field '{}'", m_info->name, name));
            return std::nullopt;
        }
        if (auto problem = metaProblem(Conversion::kind, meta); !problem.empty())
        {
            fail(ErrorCode::InvalidMeta, std::format("field '{}' of type '{}': {}", name, m_info->name, problem));
            return std::nullopt;
        }

        FieldInfo info{ .name = std::string{ name }, .kind = Conversion::kind, .meta = std::move(meta) };
        if constexpr (requires { Conversion::enumEntries(); })
            info.enumEntries = Conversion::enumEntries();
        if constexpr (requires { Conversion::assetType(); })
            info.assetType = std::string{ Conversion::assetType() };
        if constexpr (requires { Conversion::sourceType(); })
            info.sourceType = std::string{ Conversion::sourceType() };
        else
            info.sourceType = info.assetType;
        return info;
    }

    // Adds a field startField began, now with its accessors.
    auto addField(FieldInfo info) -> TypeBuilder&
    {
        m_info->fields.push_back(std::move(info));
        m_selection = Selection::Field;
        m_selected = m_info->fields.size() - 1;
        return *this;
    }

    // Why `meta` does not fit a field of `kind`, or empty if it does.
    [[nodiscard]] static auto metaProblem(FieldKind kind, const FieldMeta& meta) -> std::string_view
    {
        const bool scalar = kind == FieldKind::Int || kind == FieldKind::UInt || kind == FieldKind::Float || kind == FieldKind::Double;
        const bool vector = kind == FieldKind::Vec2 || kind == FieldKind::Vec3 || kind == FieldKind::Vec4;
        const bool limited = meta.min || meta.max || meta.step;
        if (limited && !scalar && !vector)
            return "only numbers and vectors take a min, max or step";
        if (meta.min && meta.max && *meta.min > *meta.max)
            return "min is above max";
        if (meta.step && !(*meta.step > 0.0))
            return "step must be positive";

        switch (meta.widget)
        {
        case FieldWidget::Default:
            return {};
        case FieldWidget::Color:
            return kind == FieldKind::Vec3 || kind == FieldKind::Vec4 ? std::string_view{} : "a Color widget needs a Vec3 or Vec4 field";
        case FieldWidget::Angle:
            return kind == FieldKind::Float || kind == FieldKind::Double ? std::string_view{} : "an Angle widget needs a Float or Double field";
        case FieldWidget::Slider:
            if (!scalar)
                return "a Slider widget needs a number field";
            return meta.min && meta.max ? std::string_view{} : "a Slider widget needs a min and a max";
        case FieldWidget::MultilineText:
            return kind == FieldKind::String ? std::string_view{} : "a MultilineText widget needs a String field";
        }
        return {};
    }

    // Keeps `error` as the status if it is the builder's first, and in the registry if it is the type's first
    auto fail(Error error) -> TypeBuilder&;

    auto fail(ErrorCode code, std::string message) -> TypeBuilder&
    {
        return fail(Error{ .code = code, .message = std::move(message) });
    }

    // What the last field, property or select call did, for activeWhen and state, which apply to its field
    enum class Selection
    {
        None,   // No call yet
        Field,  // The field is fields[m_selected]
        Failed, // It failed and gave none
    };

    TypeRegistry* m_registry;
    TypeInfo* m_info;
    std::expected<void, Error> m_status;
    Selection m_selection{ Selection::None };
    std::size_t m_selected{ 0 };
};

// The set of registered components, scripts, settings, controls and game state, found by name or by C++ type. Names are
// unique across all categories, and a C++ type registers once. Registration is expected at startup (the
// registry is not synchronized); after that it is read-only. TypeInfo pointers stay valid until the
// registry is destroyed. Each registration also registers the fields the type declares with AEGIS_FIELD and calls its
// static `describe` (aegis/reflect/field.h); what goes wrong there is in the returned builder's status.
class TypeRegistry
{
public:
    // Registers `T` as a component named `name`. Fails with DuplicateName / DuplicateType.
    template<class T>
    [[nodiscard]] auto component(std::string_view name) -> std::expected<TypeBuilder<T>, Error>
    {
        return add<T>(name, TypeCategory::Component);
    }

    // Registers `T` as a script named `name`; its persistent state goes in fields.
    template<class T>
    [[nodiscard]] auto script(std::string_view name) -> std::expected<TypeBuilder<T>, Error>
    {
        return add<T>(name, TypeCategory::Script);
    }

    // Registers `T` as settings named `name`: a system's runtime tunables, not attached to an entity.
    template<class T>
    [[nodiscard]] auto settings(std::string_view name) -> std::expected<TypeBuilder<T>, Error>
    {
        return add<T>(name, TypeCategory::Settings);
    }

    // Registers `T` as a UI control named `name` (aegis.ui registers its controls through ui::registerControl).
    template<class T>
    [[nodiscard]] auto control(std::string_view name) -> std::expected<TypeBuilder<T>, Error>
    {
        return add<T>(name, TypeCategory::Control);
    }

    // Registers `T` as game state named `name`: data of a game kept outside its worlds. A game registers its own through
    // scripting::registerGameState.
    template<std::default_initializable T>
    [[nodiscard]] auto gameState(std::string_view name) -> std::expected<TypeBuilder<T>, Error>
    {
        return add<T>(name, TypeCategory::GameState);
    }

    [[nodiscard]] auto find(std::string_view name) const -> const TypeInfo*
    {
        auto it = m_byName.find(name);
        return it == m_byName.end() ? nullptr : it->second;
    }

    [[nodiscard]] auto find(std::type_index type) const -> const TypeInfo*
    {
        auto it = m_byType.find(type);
        return it == m_byType.end() ? nullptr : it->second;
    }

    template<class T>
    [[nodiscard]] auto find() const -> const TypeInfo*
    {
        return find(std::type_index{ typeid(T) });
    }

    // Every registered type, in registration order.
    [[nodiscard]] auto types() const -> std::span<const TypeInfo* const> { return m_ordered; }

    // Checks every registered type, in registration order, and returns the first problem, naming the type: the first
    // error its builders recorded, a migration from its version or later, a gap in its migrations (they must run
    // without one from the lowest up to version - 1; a type may drop its oldest versions), or a needed component that is
    // none (neededComponents). Call it once registration is finished; TypeBuilder::status still reports a builder's own
    // error as it happens.
    [[nodiscard]] auto validate() const -> std::expected<void, Error>;

    // The components the script `script` needs (TypeBuilder::needs), in the order it names them. Fails with UnknownType,
    // naming both, when one isn't registered, isn't a component or lacks the attachment TypeInfo::neededAttachment.
    [[nodiscard]] auto neededComponents(const TypeInfo& script) const -> std::expected<std::vector<const TypeInfo*>, Error>;

private:
    template<class T>
    friend class TypeBuilder;

    // Keeps `error` for validate if it is the first one recorded for `info`
    auto recordError(const TypeInfo& info, const Error& error) -> void { m_builderErrors.try_emplace(&info, error); }

    // Makes `name` find `info` too. Fails like a registration under that name.
    auto addAlias(std::string_view name, TypeInfo& info) -> std::expected<void, Error>
    {
        if (name.empty())
            return makeError(ErrorCode::InvalidName, "a type alias needs a name");
        if (find(name))
            return makeError(ErrorCode::DuplicateName, std::format("a type named '{}' is already registered", name));
        info.aliases.emplace_back(name);
        m_byName.emplace(std::string{ name }, &info);
        return {};
    }

    template<class T>
    auto add(std::string_view name, TypeCategory category) -> std::expected<TypeBuilder<T>, Error>
    {
        if (name.empty())
            return makeError(ErrorCode::InvalidName, "a type needs a name");
        if (find(name))
            return makeError(ErrorCode::DuplicateName, std::format("a type named '{}' is already registered", name));
        if (const TypeInfo* existing = find<T>())
            return makeError(ErrorCode::DuplicateType, std::format("the type of '{}' is already registered as '{}'", name, existing->name));

        auto& info = *m_storage.emplace_back(std::make_unique<TypeInfo>(TypeInfo{ .name = std::string{ name }, .category = category, .type = std::type_index{ typeid(T) } }));
        if constexpr (std::default_initializable<T>)
            info.construct = [] { return std::shared_ptr<void>{ std::make_shared<T>() }; };
        m_byName.emplace(info.name, &info);
        m_byType.emplace(info.type, &info);
        m_ordered.push_back(&info);
        TypeBuilder<T> builder{ this, &info };
        builder.registerDeclared();
        return builder;
    }

    std::vector<std::unique_ptr<TypeInfo>> m_storage;
    std::vector<const TypeInfo*> m_ordered;
    std::map<std::string, const TypeInfo*, std::less<>> m_byName;
    std::unordered_map<std::type_index, const TypeInfo*> m_byType;
    std::unordered_map<const TypeInfo*, Error> m_builderErrors; // Each type's first builder error
};

template<class T>
auto TypeBuilder<T>::fail(Error error) -> TypeBuilder&
{
    m_registry->recordError(*m_info, error);
    if (m_status)
        m_status = std::unexpected{ std::move(error) };
    return *this;
}

template<class T>
auto TypeBuilder<T>::alias(std::string_view oldName) -> TypeBuilder&
{
    if (auto added = m_registry->addAlias(oldName, *m_info); !added)
        return fail(std::move(added.error()));
    return *this;
}
}
