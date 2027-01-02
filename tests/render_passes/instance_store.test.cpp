#include <doctest/doctest.h>

import std;
import aegis.assets;
import aegis.math;
import aegis.render_passes.scene;
import aegis.rhi;

// Meshes need a device, so these instances have none, and no material either, only a model matrix and a variant:
// the store compares and counts them by pointer and never dereferences them.

namespace
{
namespace math = aegis::math;
using aegis::assets::BoundingSphere;
using aegis::assets::Material;
using aegis::assets::MaterialTemplate;
using aegis::assets::MaterialVariant;
using aegis::render_passes::DirtyRange;
using aegis::render_passes::Instance;
using aegis::render_passes::InstanceFlags;
using aegis::render_passes::InstanceId;
using aegis::render_passes::InstanceStore;

auto makeVariant() -> MaterialVariant
{
    return MaterialVariant{ .materialTemplate = std::make_shared<const MaterialTemplate>() };
}

auto at(float x = 0.0f) -> Instance
{
    Instance instance;
    instance.model[0, 3] = x; // Row 0 of the model matrix holds the x translation in .w
    return instance;
}

auto add(InstanceStore& store, const MaterialVariant& variant, float x = 0.0f,
    bool dynamic = false) -> InstanceId
{
    auto id = store.add(at(x), variant, dynamic);
    REQUIRE(id.has_value());
    return *id;
}

auto add(InstanceStore& store, const MaterialVariant& variant, const math::Float3x4& model, bool dynamic = false) -> InstanceId
{
    Instance instance;
    instance.model = model;
    auto id = store.add(instance, variant, dynamic);
    REQUIRE(id.has_value());
    return *id;
}

// Model matrices by their rows, translation in .w: scaled by (2, 4, 3) and moved by (1, 0, 0); a quarter turn about +z
// and moved by (0, 5, 0); mirrored in x and moved by (0, 0, 3).
auto scaled() -> math::Float3x4
{
    return math::Float3x4::fromRows(math::Float4{ 2.0f, 0.0f, 0.0f, 1.0f }, math::Float4{ 0.0f, 4.0f, 0.0f, 0.0f }, math::Float4{ 0.0f, 0.0f, 3.0f, 0.0f });
}

auto rotated() -> math::Float3x4
{
    return math::Float3x4::fromRows(math::Float4{ 0.0f, -1.0f, 0.0f, 0.0f }, math::Float4{ 1.0f, 0.0f, 0.0f, 5.0f }, math::Float4{ 0.0f, 0.0f, 1.0f, 0.0f });
}

auto mirrored() -> math::Float3x4
{
    return math::Float3x4::fromRows(math::Float4{ -1.0f, 0.0f, 0.0f, 0.0f }, math::Float4{ 0.0f, 1.0f, 0.0f, 0.0f }, math::Float4{ 0.0f, 0.0f, 1.0f, 3.0f });
}

// Each position's transform and bounds are those of the instance there: no mesh, so a sphere of radius 0 at its origin.
auto checkCached(const InstanceStore& store) -> void
{
    using aegis::render_passes::detail::toGpuTransform;
    using aegis::render_passes::detail::worldBoundingSphere;
    const std::array sets{
        std::tuple{ store.staticInstances(), store.staticTransforms(), store.staticBounds() },
        std::tuple{ store.dynamicInstances(), store.dynamicTransforms(), store.dynamicBounds() },
    };
    for (const auto& [instances, transforms, bounds] : sets)
    {
        REQUIRE(transforms.size() == instances.size());
        REQUIRE(bounds.size() == instances.size());
        for (std::size_t i = 0; i < instances.size(); ++i)
        {
            const auto expected = toGpuTransform(instances[i].model);
            CHECK(transforms[i].model == expected.model);
            CHECK(transforms[i].normalRow0 == expected.normalRow0);
            CHECK(transforms[i].normalRow1 == expected.normalRow1);
            CHECK(transforms[i].normalRow2 == expected.normalRow2);
            CHECK(transforms[i].flags == expected.flags);
            const auto sphere = worldBoundingSphere(instances[i].model, BoundingSphere{});
            CHECK(bounds[i].center == sphere.center);
            CHECK(bounds[i].radius == sphere.radius);
        }
    }
}

// Each batch's instances, static and dynamic, hold the slots [0, its instance count) once each.
auto checkSlotsDense(const InstanceStore& store) -> void
{
    std::vector<std::vector<int>> taken(store.batches().size());
    for (std::uint32_t batch = 0; batch < store.batches().size(); ++batch)
        taken[batch].resize(store.batches()[batch].instanceCount, 0);
    for (const auto instances : { store.staticInstances(), store.dynamicInstances() })
    {
        for (const auto& instance : instances)
        {
            REQUIRE(instance.batchSlot < taken[instance.drawBatch].size());
            ++taken[instance.drawBatch][instance.batchSlot];
        }
    }
    for (const auto& slots : taken)
        CHECK(std::ranges::all_of(slots, [](int count) { return count == 1; }));
}
}

TEST_SUITE("render_passes::DirtyRange")
{
    TEST_CASE("merging covers both ranges and ignores an empty one")
    {
        CHECK(DirtyRange{ 2, 4 }.merged({ 7, 9 }) == DirtyRange{ 2, 9 });
        CHECK(DirtyRange{}.merged({ 3, 5 }) == DirtyRange{ 3, 5 });
        CHECK(DirtyRange{ 3, 5 }.merged({}) == DirtyRange{ 3, 5 });
    }

    TEST_CASE("clipping keeps the part below the count")
    {
        CHECK(DirtyRange{ 2, 9 }.clipped(5) == DirtyRange{ 2, 5 });
        CHECK(DirtyRange{ 6, 9 }.clipped(5).empty());
        CHECK(DirtyRange::all().clipped(3) == DirtyRange{ 0, 3 });
    }
}

TEST_SUITE("render_passes::InstanceStore")
{
    TEST_CASE("each material template gets its own batch, numbered in order of first use")
    {
        InstanceStore store;
        const auto opaque = makeVariant();
        const auto glass = makeVariant();
        add(store, opaque);
        add(store, glass);
        add(store, opaque);

        CHECK(store.batchCount() == 2);
        CHECK(store.batchId(opaque) == std::optional<std::uint32_t>{ 0 });
        CHECK(store.batchId(glass) == std::optional<std::uint32_t>{ 1 });
        CHECK(store.batches()[0].instanceCount == 2);
        CHECK(store.batches()[1].instanceCount == 1);
        CHECK(store.staticInstances()[1].drawBatch == 1);
    }

    TEST_CASE("an unknown template has no batch")
    {
        const InstanceStore store;
        CHECK(!store.batchId(makeVariant()).has_value());
    }

    TEST_CASE("batches tile the instances: each starts where the previous ends")
    {
        InstanceStore store;
        const auto first = makeVariant();
        const auto second = makeVariant();
        add(store, first);
        const auto moved = add(store, second, 0.0f, true);
        add(store, first, 0.0f, true);
        add(store, second);

        CHECK(store.batches()[0].firstInstance == 0);
        CHECK(store.batches()[1].firstInstance == 2);
        store.remove(moved);
        CHECK(store.batches()[1].firstInstance == 2);
        CHECK(store.batches()[1].instanceCount == 1);
        store.remove(InstanceId{ 0 });
        CHECK(store.batches()[0].instanceCount == 1);
        CHECK(store.batches()[1].firstInstance == 1);
    }

    TEST_CASE("each instance takes the next slot of its batch, in both sets")
    {
        InstanceStore store;
        const auto first = makeVariant();
        const auto second = makeVariant();
        const auto a = add(store, first);
        const auto b = add(store, second);
        const auto c = add(store, first, 0.0f, true);
        const auto d = add(store, first);

        CHECK(store.get(a).batchSlot == 0);
        CHECK(store.get(b).batchSlot == 0);
        CHECK(store.get(c).batchSlot == 1);
        CHECK(store.get(d).batchSlot == 2);
        checkSlotsDense(store);
    }

    TEST_CASE("removing an instance gives its slot to its batch's last instance and marks that one dirty")
    {
        InstanceStore store;
        const auto first = makeVariant();
        const auto second = makeVariant();
        const auto a = add(store, first);
        add(store, second);
        add(store, second);
        const auto d = add(store, first, 0.0f, true);
        const auto e = add(store, first);
        store.endFrame();

        store.remove(a);
        CHECK(store.get(e).batchSlot == 0);
        CHECK(store.get(d).batchSlot == 1);
        checkSlotsDense(store);
        // e moved from position 3 to a's position 0, which marks it dirty anyway; the dynamic d kept its slot.
        CHECK(store.staticDirty() == DirtyRange{ 0, 1 });
        CHECK(store.dynamicDirty().empty());

        store.endFrame();
        store.remove(e);
        CHECK(store.get(d).batchSlot == 0);
        CHECK(store.dynamicDirty() == DirtyRange{ 0, 1 });
        checkSlotsDense(store);
    }

    TEST_CASE("an update to another batch takes its last slot and gives the old slot to the old batch's last instance")
    {
        InstanceStore store;
        const auto first = makeVariant();
        const auto second = makeVariant();
        const auto a = add(store, first);
        const auto b = add(store, first);
        const auto c = add(store, second);
        store.endFrame();

        REQUIRE(store.update(a, at(), second).has_value());
        CHECK(store.get(a).drawBatch == 1);
        CHECK(store.get(a).batchSlot == 1);
        CHECK(store.get(b).batchSlot == 0);
        CHECK(store.get(c).batchSlot == 0);
        CHECK(store.staticDirty() == DirtyRange{ 0, 2 });
        checkSlotsDense(store);
    }

    TEST_CASE("slots stay dense through adds, removes, updates and moves between the sets")
    {
        InstanceStore store;
        const std::array variants{ makeVariant(), makeVariant(), makeVariant() };
        std::vector<InstanceId> ids;
        for (std::uint32_t i = 0; i < 24; ++i)
            ids.push_back(add(store, variants[i % 3], 0.0f, i % 4 == 0));
        for (std::uint32_t i = 0; i < 24; i += 5)
            store.remove(ids[i]);
        for (std::uint32_t i = 1; i < 24; i += 5)
            REQUIRE(store.update(ids[i], at(), variants[(i + 1) % 3]).has_value());
        for (std::uint32_t i = 2; i < 24; i += 5)
            store.setDynamic(ids[i], !store.isDynamic(ids[i]));
        checkSlotsDense(store);
    }

    TEST_CASE("static and dynamic instances are counted apart")
    {
        InstanceStore store;
        const auto material = makeVariant();
        add(store, material);
        add(store, material, 0.0f, true);
        add(store, material);

        CHECK(store.instanceCount() == 3);
        CHECK(store.staticInstanceCount() == 2);
        CHECK(store.dynamicInstanceCount() == 1);
    }

    TEST_CASE("removing an instance moves the last one into its place and keeps every id")
    {
        InstanceStore store;
        const auto material = makeVariant();
        const auto a = add(store, material, 1.0f);
        const auto b = add(store, material, 2.0f);
        const auto c = add(store, material, 3.0f);
        store.endFrame();

        store.remove(a);
        CHECK(!store.contains(a));
        REQUIRE(store.staticInstanceCount() == 2);
        CHECK(store.staticInstances()[0].model[0, 3] == 3.0f);
        CHECK(store.get(b).model[0, 3] == 2.0f);
        CHECK(store.get(c).model[0, 3] == 3.0f);
        CHECK(store.staticDirty() == DirtyRange{ 0, 1 });
    }

    TEST_CASE("removing the last instance leaves nothing dirty")
    {
        InstanceStore store;
        const auto material = makeVariant();
        add(store, material);
        const auto last = add(store, material);
        store.endFrame();

        store.remove(last);
        CHECK(store.staticDirty().empty());
        CHECK(store.staticInstanceCount() == 1);
    }

    TEST_CASE("a removed id is reused by the next add")
    {
        InstanceStore store;
        const auto material = makeVariant();
        const auto first = add(store, material);
        add(store, material);
        store.remove(first);
        CHECK(add(store, material) == first);
    }

    TEST_CASE("new instances are dirty until the dirty ranges are cleared")
    {
        InstanceStore store;
        const auto material = makeVariant();
        add(store, material);
        add(store, material);
        add(store, material, 0.0f, true);
        CHECK(store.staticDirty() == DirtyRange{ 0, 2 });
        CHECK(store.dynamicDirty() == DirtyRange{ 0, 1 });

        store.endFrame();
        CHECK(store.staticDirty().empty());
        CHECK(store.dynamicDirty().empty());
    }

    TEST_CASE("markAllDirty marks every instance dirty until the dirty ranges are cleared")
    {
        InstanceStore store;
        const auto material = makeVariant();
        add(store, material);
        add(store, material);
        add(store, material, 0.0f, true);
        store.endFrame();

        store.markAllDirty();
        CHECK(store.staticDirty() == DirtyRange{ 0, 2 });
        CHECK(store.dynamicDirty() == DirtyRange{ 0, 1 });
        add(store, material); // Beyond the old count: still covered
        CHECK(store.staticDirty() == DirtyRange{ 0, 3 });

        store.endFrame();
        CHECK(store.staticDirty().empty());
        CHECK(store.dynamicDirty().empty());
    }

    TEST_CASE("an update marks the instance dirty only when it changes")
    {
        InstanceStore store;
        const auto material = makeVariant();
        add(store, material);
        const auto id = add(store, material, 1.0f);
        store.endFrame();

        REQUIRE(store.update(id, at(1.0f), material));
        CHECK(store.staticDirty().empty());

        REQUIRE(store.update(id, at(5.0f), material));
        CHECK(store.staticDirty() == DirtyRange{ 1, 2 });
        CHECK(store.get(id).model[0, 3] == 5.0f);
    }

    TEST_CASE("an update to another tint marks the instance dirty once, in its set alone, and a move between the sets keeps it")
    {
        InstanceStore store;
        const auto variant = makeVariant();
        add(store, variant);
        const auto fixed = add(store, variant, 1.0f);
        const auto moving = add(store, variant, 2.0f, true);
        CHECK(store.get(fixed).tint == aegis::render_passes::InstanceTint{});
        store.endFrame();

        auto tinted = at(1.0f);
        tinted.tint.color = 0;
        REQUIRE(store.update(fixed, tinted, variant));
        CHECK(store.get(fixed).tint == tinted.tint);
        CHECK(store.staticDirty() == DirtyRange{ 1, 2 });
        CHECK(store.dynamicDirty().empty());
        store.endFrame();
        CHECK(store.staticDirty().empty());

        REQUIRE(store.update(fixed, tinted, variant));
        CHECK(store.staticDirty().empty());
        store.setDynamic(fixed, true);
        CHECK(store.get(fixed).tint == tinted.tint);
        CHECK(store.get(moving).tint == aegis::render_passes::InstanceTint{});
    }

    TEST_CASE("a new instance has no motion: its previous model is its model")
    {
        InstanceStore store;
        auto instance = at(3.0f);
        instance.previousModel[0, 3] = 9.0f; // Ignored
        const auto id = store.add(std::move(instance), makeVariant(), false);
        REQUIRE(id.has_value());
        CHECK(store.get(*id).previousModel[0, 3] == 3.0f);
    }

    TEST_CASE("an update keeps the previous model until the end of the frame, which marks the instance dirty again")
    {
        InstanceStore store;
        const auto material = makeVariant();
        add(store, material);
        const auto id = add(store, material, 1.0f);
        store.endFrame();

        REQUIRE(store.update(id, at(5.0f), material));
        CHECK(store.get(id).model[0, 3] == 5.0f);
        CHECK(store.get(id).previousModel[0, 3] == 1.0f);

        // The GPU copies hold the old previous model: they must be written once more.
        store.endFrame();
        CHECK(store.get(id).previousModel[0, 3] == 5.0f);
        CHECK(store.staticDirty() == DirtyRange{ 1, 2 });

        store.endFrame();
        CHECK(store.staticDirty().empty());
    }

    TEST_CASE("updates within one frame move from the model at the frame's start")
    {
        InstanceStore store;
        const auto material = makeVariant();
        const auto id = add(store, material, 1.0f);
        store.endFrame();

        REQUIRE(store.update(id, at(2.0f), material));
        REQUIRE(store.update(id, at(3.0f), material));
        CHECK(store.get(id).previousModel[0, 3] == 1.0f);
        store.endFrame();
        CHECK(store.get(id).previousModel[0, 3] == 3.0f);

        // Back where it started within the frame: no motion, nothing to catch up.
        REQUIRE(store.update(id, at(4.0f), material));
        REQUIRE(store.update(id, at(3.0f), material));
        store.endFrame();
        CHECK(store.get(id).previousModel[0, 3] == 3.0f);
        CHECK(store.staticDirty().empty());
    }

    TEST_CASE("a moved instance catches up at its new position after another's removal moves it")
    {
        InstanceStore store;
        const auto material = makeVariant();
        const auto first = add(store, material);
        const auto moved = add(store, material, 1.0f);
        store.endFrame();

        REQUIRE(store.update(moved, at(2.0f), material));
        store.remove(first); // 'moved' takes position 0
        store.endFrame();
        CHECK(store.get(moved).previousModel[0, 3] == 2.0f);
        CHECK(store.staticDirty() == DirtyRange{ 0, 1 });
    }

    TEST_CASE("a moved instance keeps its previous model when it changes sets")
    {
        InstanceStore store;
        const auto material = makeVariant();
        const auto id = add(store, material, 1.0f);
        store.endFrame();

        REQUIRE(store.update(id, at(2.0f), material));
        store.setDynamic(id, true);
        CHECK(store.get(id).previousModel[0, 3] == 1.0f);
        store.endFrame();
        CHECK(store.get(id).previousModel[0, 3] == 2.0f);
        CHECK(store.dynamicDirty() == DirtyRange{ 0, 1 });
    }

    TEST_CASE("markAllDirty forgets the motion: each previous model becomes the model")
    {
        InstanceStore store;
        const auto material = makeVariant();
        const auto id = add(store, material, 1.0f);
        store.endFrame();

        REQUIRE(store.update(id, at(2.0f), material));
        store.markAllDirty();
        CHECK(store.get(id).previousModel[0, 3] == 2.0f);
        store.endFrame();
        CHECK(store.staticDirty().empty());
    }

    TEST_CASE("an update to another template moves the instance to that batch")
    {
        InstanceStore store;
        const auto opaque = makeVariant();
        const auto glass = makeVariant();
        const auto id = add(store, opaque);

        REQUIRE(store.update(id, at(), glass));
        CHECK(store.get(id).drawBatch == *store.batchId(glass));
        CHECK(!store.batchId(opaque).has_value());
        CHECK(store.batches()[*store.batchId(glass)].instanceCount == 1);
        CHECK(store.batchCount() == 1);
        CHECK(store.instanceCount() == 1);
    }

    TEST_CASE("variants of one template with another cull or alpha mode get batches of their own")
    {
        InstanceStore store;
        const auto culled = makeVariant();
        auto twoSided = culled;
        twoSided.cullMode = aegis::rhi::CullMode::None;
        auto masked = culled;
        masked.alphaMode = aegis::assets::AlphaMode::Mask;
        add(store, culled);
        add(store, twoSided);
        add(store, masked);
        add(store, twoSided);

        CHECK(store.batchCount() == 3);
        CHECK(store.batchId(culled) == std::optional<std::uint32_t>{ 0 });
        CHECK(store.batchId(twoSided) == std::optional<std::uint32_t>{ 1 });
        CHECK(store.batchId(masked) == std::optional<std::uint32_t>{ 2 });
        CHECK(store.batches()[1].instanceCount == 2);
        CHECK(store.batches()[1].variant == twoSided);
        CHECK(store.batches()[2].firstInstance == 3);
    }

    TEST_CASE("an update to another variant of the same template moves the instance and marks it dirty")
    {
        InstanceStore store;
        const auto culled = makeVariant();
        auto twoSided = culled;
        twoSided.cullMode = aegis::rhi::CullMode::None;
        add(store, culled);
        const auto id = add(store, culled, 1.0f);
        store.endFrame();

        REQUIRE(store.update(id, at(1.0f), twoSided));
        CHECK(store.get(id).drawBatch == *store.batchId(twoSided));
        CHECK(store.batches()[*store.batchId(culled)].instanceCount == 1);
        CHECK(store.batches()[*store.batchId(twoSided)].instanceCount == 1);
        CHECK(store.staticDirty() == DirtyRange{ 1, 2 });
    }

    TEST_CASE("without materials, syncing variants changes nothing")
    {
        InstanceStore store;
        add(store, makeVariant());
        store.endFrame();
        REQUIRE(store.syncVariants());
        CHECK(store.batchCount() == 1);
        CHECK(store.staticDirty().empty());
    }

    TEST_CASE("setDynamic moves the instance between the sets and keeps its id")
    {
        InstanceStore store;
        const auto material = makeVariant();
        const auto id = add(store, material, 4.0f);
        add(store, material);
        store.endFrame();

        store.setDynamic(id, true);
        CHECK(store.isDynamic(id));
        CHECK(store.staticInstanceCount() == 1);
        CHECK(store.dynamicInstanceCount() == 1);
        CHECK(store.get(id).model[0, 3] == 4.0f);
        CHECK(store.staticDirty() == DirtyRange{ 0, 1 });
        CHECK(store.dynamicDirty() == DirtyRange{ 0, 1 });

        store.endFrame();
        store.setDynamic(id, true);
        CHECK(store.dynamicDirty().empty());
        CHECK(store.batches()[0].instanceCount == 2);
    }

    TEST_CASE("the template beyond the batch limit returns an error and adds nothing")
    {
        InstanceStore store;
        std::vector<MaterialVariant> templates;
        for (std::uint32_t i = 0; i < InstanceStore::maxDrawBatches; ++i)
        {
            templates.push_back(makeVariant());
            add(store, templates.back());
        }

        const auto extra = makeVariant();
        CHECK(!store.add(at(), extra, false).has_value());
        CHECK(store.batchCount() == InstanceStore::maxDrawBatches);
        CHECK(store.instanceCount() == InstanceStore::maxDrawBatches);
        CHECK(!store.batchId(extra).has_value());

        // An existing template still accepts instances, and an update to the extra one changes nothing.
        const auto id = add(store, templates.front());
        CHECK(!store.update(id, at(), extra).has_value());
        CHECK(store.get(id).drawBatch == 0);
        CHECK(store.batches()[0].instanceCount == 2);
    }

    TEST_CASE("removing the last instance of a batch frees its id for the next new variant")
    {
        InstanceStore store;
        const auto first = makeVariant();
        const auto second = makeVariant();
        const auto third = makeVariant();
        const auto a = add(store, first);
        add(store, second);

        store.remove(a);
        CHECK(!store.batchId(first).has_value());
        CHECK(store.batchCount() == 1);
        CHECK(store.batches()[0].instanceCount == 0);
        CHECK(!store.batches()[0].variant.materialTemplate);

        const auto c = add(store, third);
        CHECK(store.batchId(third) == std::optional<std::uint32_t>{ 0 });
        CHECK(store.get(c).drawBatch == 0);
        CHECK(store.batches()[0].variant == third);
        CHECK(store.batchCount() == 2);
    }

    TEST_CASE("more variants than the batch limit over time are all stored while at most the limit are live")
    {
        InstanceStore store;
        std::deque<std::pair<InstanceId, MaterialVariant>> live;
        for (std::uint32_t i = 0; i < 3 * InstanceStore::maxDrawBatches; ++i)
        {
            if (live.size() == InstanceStore::maxDrawBatches)
            {
                store.remove(live.front().first);
                CHECK(!store.batchId(live.front().second).has_value());
                live.pop_front();
            }
            auto variant = makeVariant();
            const auto id = store.add(at(), variant, i % 2 == 0);
            REQUIRE(id.has_value());
            const auto batch = store.batchId(variant);
            REQUIRE(batch.has_value());
            CHECK(*batch < InstanceStore::maxDrawBatches);
            CHECK(store.get(*id).drawBatch == *batch);
            live.emplace_back(*id, std::move(variant));
        }

        CHECK(store.batchCount() == InstanceStore::maxDrawBatches);
        CHECK(store.batches().size() == InstanceStore::maxDrawBatches);
        for (const auto& [id, variant] : live)
        {
            const auto& batch = store.batches()[store.get(id).drawBatch];
            CHECK(batch.variant == variant);
            CHECK(batch.instanceCount == 1);
        }
    }

    TEST_CASE("at the batch limit, an update moving a batch's last instance to a new variant reuses its id")
    {
        InstanceStore store;
        std::vector<InstanceId> ids;
        for (std::uint32_t i = 0; i < InstanceStore::maxDrawBatches; ++i)
            ids.push_back(add(store, makeVariant()));

        const auto extra = makeVariant();
        const auto batch = store.get(ids.back()).drawBatch;
        REQUIRE(store.update(ids.back(), at(), extra));
        CHECK(store.batchId(extra) == std::optional{ batch });
        CHECK(store.batches()[batch].variant == extra);
        CHECK(store.batchCount() == InstanceStore::maxDrawBatches);
    }

    TEST_CASE("clear removes every instance and batch")
    {
        InstanceStore store;
        const auto material = makeVariant();
        const auto id = add(store, material);
        add(store, material, 0.0f, true);

        store.clear();
        CHECK(store.instanceCount() == 0);
        CHECK(store.batchCount() == 0);
        CHECK(!store.contains(id));
        CHECK(store.materials().empty());
    }

    TEST_CASE("holds materials by themselves, each once, in place of the ones held before")
    {
        InstanceStore store;
        const auto templ = std::make_shared<const MaterialTemplate>();
        const std::shared_ptr<const Material> first = Material::create(templ);
        const std::shared_ptr<const Material> second = Material::create(templ);
        store.holdMaterials({ first, second, first });
        CHECK(store.heldMaterials().size() == 2);
        CHECK(std::ranges::contains(store.heldMaterials(), first));
        CHECK(std::ranges::contains(store.heldMaterials(), second));
        // They are no instances' materials
        CHECK(store.materials().empty());
        CHECK(store.instanceCount() == 0);
        CHECK(store.batchCount() == 0);

        store.holdMaterials({ second });
        REQUIRE(store.heldMaterials().size() == 1);
        CHECK(store.heldMaterials()[0] == second);

        store.clear();
        CHECK(store.heldMaterials().empty());
    }

    TEST_CASE("an instance without a material adds no material")
    {
        InstanceStore store;
        add(store, makeVariant());
        CHECK(store.materials().empty());
    }

    TEST_CASE("each instance's transform and bounds follow its model: a scaled, a rotated and a mirrored instance")
    {
        InstanceStore store;
        const auto material = makeVariant();
        add(store, material, scaled());
        add(store, material, rotated());
        add(store, material, mirrored(), true);

        checkCached(store);
        CHECK(store.staticTransforms()[0].flags == InstanceFlags::None);
        CHECK(store.dynamicTransforms()[0].flags == InstanceFlags::Mirrored);
        // Without a mesh the sphere is the model's origin.
        CHECK(store.staticBounds()[0].center.x == doctest::Approx(1.0f));
        CHECK(store.staticBounds()[0].radius == 0.0f);
    }

    TEST_CASE("the instance a remove moves into the removed one's position takes its transform and bounds along")
    {
        InstanceStore store;
        const auto material = makeVariant();
        const auto first = add(store, material, scaled());
        add(store, material, rotated());
        const auto last = add(store, material, mirrored());

        store.remove(first); // 'last' takes position 0
        REQUIRE(store.staticInstanceCount() == 2);
        checkCached(store);
        CHECK(store.staticTransforms()[0].flags == InstanceFlags::Mirrored);
        CHECK(store.staticBounds()[0].center.z == doctest::Approx(store.get(last).model[2, 3]));
    }

    TEST_CASE("setDynamic carries the transform and bounds to the other set, and the set's last into the gap")
    {
        InstanceStore store;
        const auto material = makeVariant();
        const auto id = add(store, material, mirrored());
        add(store, material, scaled());
        add(store, material, rotated(), true);

        store.setDynamic(id, true);
        REQUIRE(store.dynamicInstanceCount() == 2);
        checkCached(store);
        CHECK(store.dynamicTransforms()[1].flags == InstanceFlags::Mirrored);

        store.setDynamic(id, false);
        checkCached(store);
        CHECK(store.staticTransforms()[1].flags == InstanceFlags::Mirrored);
    }

    TEST_CASE("an update recomputes the transform and bounds of a moved instance")
    {
        InstanceStore store;
        const auto material = makeVariant();
        const auto id = add(store, material, scaled());
        add(store, material, rotated());

        Instance moved;
        moved.model = mirrored();
        REQUIRE(store.update(id, moved, material));
        checkCached(store);
        CHECK(store.staticTransforms()[0].flags == InstanceFlags::Mirrored);
    }
}

TEST_SUITE("render_passes::detail::worldBoundingSphere")
{
    using aegis::render_passes::detail::worldBoundingSphere;
    constexpr BoundingSphere local{ .center = { 1.0f, -1.0f, 0.5f }, .radius = 2.0f };

    TEST_CASE("the centre moves by the model matrix")
    {
        // Scaled by 2 and moved by (10, 20, 30): rows of the model matrix with the translation in .w.
        const auto model = math::Float3x4::fromRows(
            math::Float4{ 2.0f, 0.0f, 0.0f, 10.0f },
            math::Float4{ 0.0f, 2.0f, 0.0f, 20.0f },
            math::Float4{ 0.0f, 0.0f, 2.0f, 30.0f });
        const auto sphere = worldBoundingSphere(model, local);
        CHECK(sphere.center.x == doctest::Approx(12.0f));
        CHECK(sphere.center.y == doctest::Approx(18.0f));
        CHECK(sphere.center.z == doctest::Approx(31.0f));
        CHECK(sphere.radius == doctest::Approx(4.0f));
    }

    TEST_CASE("a non-uniform scale grows the radius by its largest axis")
    {
        CHECK(worldBoundingSphere(scaled(), local).radius == doctest::Approx(8.0f));
    }

    TEST_CASE("a rotation keeps the radius and turns the centre")
    {
        const auto sphere = worldBoundingSphere(rotated(), local);
        CHECK(sphere.radius == doctest::Approx(2.0f));
        // A quarter turn about +z takes (1, -1) to (1, 1); the translation adds (0, 5, 0).
        CHECK(sphere.center.x == doctest::Approx(1.0f));
        CHECK(sphere.center.y == doctest::Approx(6.0f));
        CHECK(sphere.center.z == doctest::Approx(0.5f));
    }

    TEST_CASE("a mirror keeps the radius positive")
    {
        const auto sphere = worldBoundingSphere(mirrored(), local);
        CHECK(sphere.radius == doctest::Approx(2.0f));
        CHECK(sphere.center.x == doctest::Approx(-1.0f));
    }

    TEST_CASE("the overload taking the whole matrix agrees")
    {
        const auto model = math::Float4x4{ rotated() };
        const auto sphere = worldBoundingSphere(model, local);
        CHECK(sphere.center.y == doctest::Approx(worldBoundingSphere(rotated(), local).center.y));
        CHECK(sphere.radius == doctest::Approx(2.0f));
    }
}

TEST_SUITE("render_passes::detail::materialBlockStride")
{
    TEST_CASE("is the parameter block rounded up to 16 bytes, and 16 for an empty one")
    {
        using aegis::render_passes::detail::materialBlockStride;
        MaterialTemplate empty;
        CHECK(materialBlockStride(empty) == 16);

        MaterialTemplate twenty;
        REQUIRE(twenty.addParameter("a", math::Float4{}).has_value());
        REQUIRE(twenty.addParameter("b", 0.0f).has_value());
        CHECK(materialBlockStride(twenty) == 32);
    }
}

TEST_SUITE("render_passes::detail::MaterialBlockTable")
{
    using aegis::render_passes::detail::MaterialBlockTable;
    using aegis::rhi::BufferHandle;

    auto makeMaterial() -> std::shared_ptr<Material>
    {
        return Material::create(std::make_shared<const MaterialTemplate>());
    }

    TEST_CASE("a material has no block until one is added, then frame slots it has not written")
    {
        MaterialBlockTable table;
        const auto material = makeMaterial();
        CHECK(table.find(*material) == nullptr);

        CHECK(!table.add(material, BufferHandle{ 1, 0 }, 4096, 16, 2).has_value());
        auto* block = table.find(*material);
        REQUIRE(block != nullptr);
        CHECK(block->buffer == BufferHandle{ 1, 0 });
        CHECK(block->address == 4096);
        CHECK(block->written.size() == 2);
        CHECK(table.size() == 1);
    }

    TEST_CASE("a slot is written once per change count")
    {
        MaterialBlockTable table;
        const auto material = makeMaterial();
        (void)table.add(material, BufferHandle{ 1, 0 }, 4096, 16, 2);
        auto& block = *table.find(*material);

        CHECK(MaterialBlockTable::claimSlot(block, material->changeCount(), 0));
        CHECK(!MaterialBlockTable::claimSlot(block, material->changeCount(), 0));
        CHECK(MaterialBlockTable::claimSlot(block, material->changeCount(), 1)); // Each slot on its own

        material->setAlphaMode(aegis::assets::AlphaMode::Blend);
        CHECK(MaterialBlockTable::claimSlot(block, material->changeCount(), 0));
        CHECK(MaterialBlockTable::claimSlot(block, material->changeCount(), 1));
        CHECK(!MaterialBlockTable::claimSlot(block, material->changeCount(), 1));
    }

    TEST_CASE("drops the blocks of materials that died, keeping the others")
    {
        MaterialBlockTable table;
        auto dying = makeMaterial();
        const auto living = makeMaterial();
        (void)table.add(dying, BufferHandle{ 1, 0 }, 4096, 16, 2);
        (void)table.add(living, BufferHandle{ 2, 0 }, 8192, 16, 2);

        CHECK(table.dropExpired().empty());
        dying.reset();
        CHECK(table.dropExpired() == std::vector{ BufferHandle{ 1, 0 } });
        CHECK(table.size() == 1);
        CHECK(table.find(*living) != nullptr);
        CHECK(table.dropExpired().empty());
    }

    TEST_CASE("a new material at a dead one's address gets a block of its own")
    {
        // Two owners of one Material object stand for two materials at the same address: the table tells them apart
        // by the owner its weak_ptr watches, as it would a material allocated where a dead one was.
        const auto object = makeMaterial();
        MaterialBlockTable table;
        auto first = std::shared_ptr<const Material>{ std::make_shared<int>(), object.get() };
        (void)table.add(first, BufferHandle{ 1, 0 }, 4096, 16, 2);
        REQUIRE(table.find(*object) != nullptr);
        (void)MaterialBlockTable::claimSlot(*table.find(*object), 0, 0);

        first.reset();
        CHECK(table.find(*object) == nullptr); // Not the dead one's block

        const auto second = std::shared_ptr<const Material>{ std::make_shared<int>(), object.get() };
        CHECK(table.add(second, BufferHandle{ 2, 0 }, 8192, 16, 2) == BufferHandle{ 1, 0 });
        const auto* block = table.find(*object);
        REQUIRE(block != nullptr);
        CHECK(block->buffer == BufferHandle{ 2, 0 });
        CHECK(!block->written[0].has_value());
        CHECK(table.size() == 1);
    }

    TEST_CASE("dropAll empties the table and returns every buffer")
    {
        MaterialBlockTable table;
        const auto a = makeMaterial();
        const auto b = makeMaterial();
        (void)table.add(a, BufferHandle{ 1, 0 }, 4096, 16, 2);
        (void)table.add(b, BufferHandle{ 2, 0 }, 8192, 16, 2);

        auto buffers = table.dropAll();
        std::ranges::sort(buffers, {}, &BufferHandle::value);
        CHECK(buffers == std::vector{ BufferHandle{ 1, 0 }, BufferHandle{ 2, 0 } });
        CHECK(table.size() == 0);
    }
}
