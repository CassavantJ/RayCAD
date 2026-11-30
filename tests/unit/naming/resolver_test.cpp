// IResolver: Exact and Broken (task T-007). A reference never resolves to a different element.
#include <catch2/catch_test_macros.hpp>

#include "naming_test_util.h"

#include "../../support/bench_ratio.h"

#include <import_naming.h>
#include <naming_testing.h>
#include <resolver.h>
#include <shape_testing.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <memory>
#include <thread>
#include <vector>

using namespace ray;
using namespace ray::naming;
using ray::naming::test::take;

namespace {

const FeatureId kImport = test::featureId(21);
const BodyId kBody = test::bodyId(1);

std::vector<Vec2> grid4x4()
{
    std::vector<Vec2> out;
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            out.push_back(Vec2{20.0 + 20.0 * i, 20.0 + 20.0 * j});
    return out;
}

kernel::Shape plate(const std::vector<Vec2>& holes)
{
    return take(kernel::testing::makePlateWithHoles(Vec3{100, 100, 10}, 4.0, holes));
}

std::unique_ptr<IResolver> resolverFor(const kernel::Shape& shape, BodyId body = kBody)
{
    return makeResolver({ResolverBody{body, nameImported(kImport, shape), shape}});
}

Fingerprint lineAt(std::int64_t x)
{
    Fingerprint f = naming::detail::emptyFingerprint();
    f.surface = static_cast<kernel::SurfaceType>(kernel::CurveType::Line);
    f.qCx = x;
    f.qArea = 50'000;
    f.qAxisX = 1'000'000;
    f.neighbourCount = 2;
    return f;
}

// Two faces and three edges on both of them, the middle one at `middleX`: the edges are siblings with identical
// discriminators, so their names carry ordinals.
ElementMap siblingEdges(std::int64_t middleX)
{
    naming::detail::BodyFacts facts;
    facts.faceCount = 2;
    Fingerprint a = naming::detail::emptyFingerprint();
    a.surface = kernel::SurfaceType::Plane;
    a.qCz = 0;
    a.qAxisZ = 1'000'000;
    Fingerprint b = a;
    b.qCz = 100'000;
    facts.faces = {naming::detail::FaceFacts{0, a, {1}}, naming::detail::FaceFacts{1, b, {0}}};
    facts.edgeCount = 3;
    const std::array<std::int64_t, 3> xs{0, middleX, 100'000};
    for (std::uint32_t i = 0; i < 3; ++i) {
        naming::detail::EdgeFacts e;
        e.index = i;
        e.fingerprint = lineAt(xs[i]);
        e.faces = {0, 1};
        facts.edges.push_back(e);
    }
    return take(naming::detail::assignNames(kImport, facts));
}

} // namespace

TEST_CASE("Every element of an unchanged body resolves Exact to itself", "[naming][resolver]")
{
    const std::vector<Vec2> holes = grid4x4();
    for (const kernel::Shape& shape : {plate(holes), take(kernel::makeBox(Vec3{0, 0, 0}, Vec3{10, 10, 10})),
                                       take(kernel::testing::makeSphere(Vec3{0, 0, 0}, 5.0))}) {
        const ElementMap map = nameImported(kImport, shape);
        const auto resolver = makeResolver({ResolverBody{kBody, map, shape}});
        for (const kernel::SubId sub : test::allElements(shape)) {
            const TopoRef ref = resolver->makeRef(kBody, sub);
            REQUIRE(ref.names.size() == 1);
            CHECK(ref.body == kBody);
            CHECK(ref.kind == sub.kind);
            CHECK(ref.families.size() == 1);
            CHECK(ref.ambiguous.size() == 1);
            CHECK(ref.families[0] == map.record(ref.names[0])->family);
            CHECK(ref.ambiguous[0] == map.record(ref.names[0])->ambiguous());
            CHECK(ref.splitParents.empty());
            CHECK(ref.hint == map.fingerprintOf(sub));
            CHECK_FALSE(ref.repairConfirmed);
            CHECK(ref.neighbourNames.size() == kernel::adjacent(shape, sub, kernel::SubKind::Face).size());
            const Resolved r = resolver->resolve(ref);
            CHECK(r.state == ResolveState::Exact);
            CHECK(r.usable());
            REQUIRE(r.elements.size() == 1);
            CHECK(r.elements[0] == sub);
        }
    }
}

TEST_CASE("References survive a change of the kernel's sub-shape order", "[naming][resolver][order]")
{
    const kernel::Shape before = plate(grid4x4());
    const kernel::Shape after = take(kernel::testing::reorderFaces(before, 17));
    const auto pick = resolverFor(before);
    const auto now = resolverFor(after);
    for (const kernel::SubId sub : test::allElements(before)) {
        const Resolved r = now->resolve(pick->makeRef(kBody, sub));
        REQUIRE(r.state == ResolveState::Exact);
        REQUIRE(r.elements.size() == 1);
        CHECK(test::geometryOf(after, r.elements[0]) == test::geometryOf(before, sub));
    }
}

TEST_CASE("A reference to a missing name resolves Broken and never to another element", "[naming][resolver]")
{
    const std::vector<Vec2> holes = grid4x4();
    const kernel::Shape before = plate(holes);
    std::vector<Vec2> moved = holes;
    moved[5].x += 5.0; // one hole moves
    moved.pop_back();  // another one is gone
    const kernel::Shape after = plate(moved);

    const auto pick = resolverFor(before);
    const auto now = resolverFor(after);
    std::size_t exact = 0, broken = 0;
    for (const kernel::SubId sub : test::allElements(before)) {
        Resolved r{ResolveState::Broken, {}, {}};
        CHECK_NOTHROW(r = now->resolve(pick->makeRef(kBody, sub)));
        if (r.state == ResolveState::Exact) {
            ++exact;
            REQUIRE(r.elements.size() == 1);
            // The oracle is the kernel's own geometry, not the naming code: the element found must be the
            // element that was picked.
            INFO("element " << static_cast<int>(sub.kind) << ":" << sub.index);
            CHECK(test::sameGeometry(test::geometryOf(after, r.elements[0]), test::geometryOf(before, sub), 1e-9));
        } else {
            CHECK(r.state == ResolveState::Broken);
            CHECK(r.elements.empty());
            CHECK_FALSE(r.usable());
            CHECK_FALSE(r.reason.empty());
            ++broken;
        }
    }
    // The walls (and seams) of the 14 untouched holes and the four sides keep their names; everything on the
    // top and bottom faces, whose centroids moved, is lost.
    CHECK(exact >= 14 * 2 + 4);
    CHECK(broken > 0);
    std::printf("[naming] hole moved and hole removed: %zu Exact, %zu Broken of %zu references\n", exact, broken,
                exact + broken);

    // The moved hole's wall in particular.
    for (std::uint32_t i = 0; i < before.count(kernel::SubKind::Face); ++i) {
        const kernel::SubId face{kernel::SubKind::Face, i};
        const kernel::SurfaceInfo info = take(kernel::surfaceInfo(before, face));
        if (info.type == kernel::SurfaceType::Cylinder && std::abs(info.origin.x - holes[5].x) < 1e-6 &&
            std::abs(info.origin.y - holes[5].y) < 1e-6) {
            const Resolved r = now->resolve(pick->makeRef(kBody, face));
            CHECK(r.state == ResolveState::Broken);
        }
    }
}

TEST_CASE("An ambiguous name is trusted only while its fingerprint matches", "[naming][resolver][ambiguous]")
{
    SECTION("sibling edges told apart only by ordinal")
    {
        const ElementMap atPick = siblingEdges(50'000);
        const auto pick = makeResolver({ResolverBody{kBody, atPick, kernel::Shape{}}});
        const TopoRef ref = pick->makeRef(kBody, kernel::SubId{kernel::SubKind::Edge, 1});
        REQUIRE(ref.names.size() == 1);
        REQUIRE(ref.ambiguous[0]);

        // The middle edge moves by 0.5 um (inside the 1e-3 mm tolerance): same ordinal, same name; Repaired here
        // because the shape is empty (see below).
        const auto small = makeResolver({ResolverBody{kBody, siblingEdges(50'005), kernel::Shape{}}});
        Resolved r = small->resolve(ref);
        // expectation changed Exact -> Repaired, approved by the user 2026-11-28: a map-only resolver with an empty
        // shape records no sample or territory point, so the reference has no evidence and is Exact only by identity
        // (ruling 4); an ambiguous sibling-edge name is not identity.
        CHECK(r.state == ResolveState::Repaired);
        CHECK(r.elements == std::vector<kernel::SubId>{kernel::SubId{kernel::SubKind::Edge, 1}});

        // It moves by 5 um: the name still exists (same ordinal), but it is no longer trusted.
        const ElementMap later = siblingEdges(50'050);
        REQUIRE(later.find(ref.names[0]).has_value());
        const auto moved = makeResolver({ResolverBody{kBody, later, kernel::Shape{}}});
        r = moved->resolve(ref);
        CHECK(r.state == ResolveState::Broken);
        CHECK(r.elements.empty());
        CHECK_FALSE(r.usable());
        CHECK_FALSE(r.reason.empty());

        // It moves past its neighbour: the ordinals swap. The old name now names the other edge, whose
        // fingerprint does not match: Broken, not the wrong edge.
        const ElementMap swapped = siblingEdges(150'000);
        const auto other = makeResolver({ResolverBody{kBody, swapped, kernel::Shape{}}});
        r = other->resolve(ref);
        CHECK(r.state == ResolveState::Broken);
    }
    SECTION("a sphere's pole vertex")
    {
        const kernel::Shape shape = take(kernel::testing::makeSphere(Vec3{0, 0, 0}, 5.0));
        const auto resolver = resolverFor(shape);
        TopoRef ref = resolver->makeRef(kBody, kernel::SubId{kernel::SubKind::Vertex, 0});
        REQUIRE(ref.ambiguous.size() == 1);
        REQUIRE(ref.ambiguous[0]);
        CHECK(resolver->resolve(ref).state == ResolveState::Exact);
        ref.hint.qCz += 5; // 0.5 um: tolerance
        CHECK(resolver->resolve(ref).state == ResolveState::Exact);
        ref.hint.qCz += 50; // 5.5 um
        CHECK(resolver->resolve(ref).state == ResolveState::Broken);
        // The flag stored in the reference counts too, even if the record says otherwise.
        ref.ambiguous[0] = false;
        CHECK(resolver->resolve(ref).state == ResolveState::Broken);
    }
    SECTION("an unambiguous name does not depend on the hint")
    {
        const kernel::Shape box = take(kernel::makeBox(Vec3{0, 0, 0}, Vec3{10, 10, 10}));
        const auto resolver = resolverFor(box);
        TopoRef ref = resolver->makeRef(kBody, kernel::SubId{kernel::SubKind::Face, 0});
        REQUIRE_FALSE(ref.ambiguous[0]);
        ref.hint.qCx += 1'000'000;
        CHECK(resolver->resolve(ref).state == ResolveState::Exact);
    }
}

TEST_CASE("Malformed and unresolvable references are Broken and never exceptions", "[naming][resolver]")
{
    const kernel::Shape box = take(kernel::makeBox(Vec3{0, 0, 0}, Vec3{10, 10, 10}));
    const auto resolver = resolverFor(box);
    const TopoRef good = resolver->makeRef(kBody, kernel::SubId{kernel::SubKind::Face, 2});
    REQUIRE(resolver->resolve(good).state == ResolveState::Exact);

    auto expectBroken = [&](const TopoRef& ref) {
        Resolved r{ResolveState::Broken, {}, {}};
        CHECK_NOTHROW(r = resolver->resolve(ref));
        CHECK(r.state == ResolveState::Broken);
        CHECK(r.elements.empty());
        CHECK_FALSE(r.usable());
        CHECK_FALSE(r.reason.empty());
    };

    TopoRef ref = good;
    ref.body = test::bodyId(99);
    expectBroken(ref); // unknown body

    expectBroken(TopoRef{}); // nothing at all

    ref = good;
    ref.names.clear();
    expectBroken(ref);

    ref = good;
    ref.families.push_back(Hash256{});
    expectBroken(ref); // parallel vectors disagree

    ref = good;
    ref.kind = kernel::SubKind::Edge;
    expectBroken(ref); // the name is a face's

    // A reference with several names was picked on a merged element (T-081a).
    ref = good;
    ref.names.push_back(Hash256{});
    ref.families.push_back(Hash256{});
    ref.ambiguous.push_back(false);
    expectBroken(ref); // part of it is gone without a trace: whether it vanished or became something else is unknown

    ref = good;
    const TopoRef otherFace = resolver->makeRef(kBody, kernel::SubId{kernel::SubKind::Face, 3});
    ref.names.push_back(otherFace.names[0]);
    ref.families.push_back(otherFace.families[0]);
    ref.ambiguous.push_back(false);
    expectBroken(ref); // its names lead to two faces on different planes: not pieces of what was picked (a Split
                       // must lie on the picked element's carrier; the un-merge of coplanar faces is tested in
                       // propagate_test.cpp)
    ref.ambiguous.back() = true;
    expectBroken(ref);

    // makeRef on something that is not there gives a reference that resolves Broken.
    TopoRef none{};
    CHECK_NOTHROW(none = resolver->makeRef(kBody, kernel::SubId{kernel::SubKind::Face, 999}));
    CHECK(none.names.empty());
    expectBroken(none);
    CHECK_NOTHROW(none = resolver->makeRef(kBody, kernel::SubId{kernel::SubKind::Solid, 0}));
    expectBroken(none);
    CHECK_NOTHROW(none = resolver->makeRef(test::bodyId(42), kernel::SubId{kernel::SubKind::Face, 0}));
    expectBroken(none);

    // A body whose map is empty (nameImported failed) resolves nothing.
    const auto empty = makeResolver({ResolverBody{kBody, ElementMap{}, kernel::Shape{}}});
    CHECK(empty->resolve(good).state == ResolveState::Broken);
}

TEST_CASE("Elements that cannot be told apart are never resolved", "[naming][resolver][ambiguous]")
{
    naming::detail::BodyFacts facts;
    facts.faceCount = 3;
    Fingerprint same = naming::detail::emptyFingerprint();
    same.surface = kernel::SurfaceType::Plane;
    same.qAxisZ = 1'000'000;
    Fingerprint other = same;
    other.qCx = 70'000;
    facts.faces = {naming::detail::FaceFacts{0, same, {2}}, naming::detail::FaceFacts{1, same, {2}},
                   naming::detail::FaceFacts{2, other, {0, 1}}};
    const ElementMap map = take(naming::detail::assignNames(kImport, facts));
    const auto resolver = makeResolver({ResolverBody{kBody, map, kernel::Shape{}}});
    const TopoRef ref = resolver->makeRef(kBody, kernel::SubId{kernel::SubKind::Face, 0});
    REQUIRE(ref.names.size() == 1);
    const Resolved r = resolver->resolve(ref);
    CHECK(r.state == ResolveState::Broken);
    CHECK(r.elements.empty());
}

TEST_CASE("Two bodies: a reference resolves only in its own body", "[naming][resolver]")
{
    const kernel::Shape a = take(kernel::makeBox(Vec3{0, 0, 0}, Vec3{10, 10, 10}));
    const kernel::Shape b = take(kernel::makeBox(Vec3{0, 0, 0}, Vec3{10, 10, 10}));
    const BodyId idA = test::bodyId(1);
    const BodyId idB = test::bodyId(2);
    // Same import feature id on purpose: the names are identical, the body decides.
    const auto resolver =
        makeResolver({ResolverBody{idB, nameImported(kImport, b), b}, ResolverBody{idA, nameImported(kImport, a), a}});
    const TopoRef ref = resolver->makeRef(idA, kernel::SubId{kernel::SubKind::Edge, 4});
    TopoRef moved = ref;
    moved.body = idB;
    CHECK(resolver->resolve(ref).state == ResolveState::Exact);
    CHECK(resolver->resolve(moved).state == ResolveState::Exact); // the same name in body B
    CHECK(resolver->resolve(moved).elements == resolver->resolve(ref).elements);
    moved.body = test::bodyId(3);
    CHECK(resolver->resolve(moved).state == ResolveState::Broken);
}

namespace {

bool sameAnswer(const Resolved& a, const Resolved& b)
{
    return a.state == b.state && a.elements == b.elements && a.reason == b.reason &&
           a.repairConfirmed == b.repairConfirmed && a.identity == b.identity && a.derived == b.derived;
}

// Counts the cancel checks of the resolves on this thread (naming::testing::setCancelPollHook) and cancels `source` at
// check number `at` (0: never).
struct PollCounter {
    explicit PollCounter(CancelSource* s = nullptr, std::size_t cancelAt = 0) : source(s), at(cancelAt)
    {
        naming::testing::setCancelPollHook([this] {
            if (++polls == at && source != nullptr)
                source->cancel();
        });
    }
    ~PollCounter() { naming::testing::setCancelPollHook({}); }
    PollCounter(const PollCounter&) = delete;
    PollCounter& operator=(const PollCounter&) = delete;
    CancelSource* source;
    std::size_t at;
    std::size_t polls = 0;
};

// Switches the caches resolvers of one shape share (naming::testing::setSharedTerritoriesEnabled), back on at the end.
struct SharedTerritories {
    explicit SharedTerritories(bool on) { naming::testing::setSharedTerritoriesEnabled(on); }
    ~SharedTerritories() { naming::testing::setSharedTerritoriesEnabled(true); }
    SharedTerritories(const SharedTerritories&) = delete;
    SharedTerritories& operator=(const SharedTerritories&) = delete;
};

} // namespace

// M6: a cancelled rebuild must not wait for its references. A resolve cancelled at any of its checks (each part of an
// element the resolver's cache makes, each kernel distance) answers Error{Cancelled}, never Broken nor another answer,
// and the resolver it ran on then answers every reference as one that was never cancelled does: what the cancelled
// resolve had not finished making is not kept. (Each resolver with caches of its own, so that each cancel lands on
// empty ones; the shared caches are the next case's.)
TEST_CASE("A cancelled resolve is Cancelled, never an answer, and keeps nothing half made",
          "[naming][resolver][cancel]")
{
    const SharedTerritories own(false);
    const std::vector<Vec2> holes = grid4x4();
    // A plate (planes and cylinders: point tests without the kernel) and a sphere (point tests by kernel distance).
    for (const kernel::Shape& shape : {plate(holes), take(kernel::testing::makeSphere(Vec3{0, 0, 0}, 5.0))}) {
        const ElementMap map = nameImported(kImport, shape);
        const auto fresh = [&] {
            return makeResolver({ResolverBody{kBody, map, shape}});
        };
        const auto elements = test::allElements(shape);
        std::vector<TopoRef> refs;
        for (const kernel::SubId sub : elements)
            refs.push_back(fresh()->makeRef(kBody, sub));
        std::vector<Resolved> expected;
        {
            const auto resolver = fresh();
            for (const TopoRef& ref : refs)
                expected.push_back(resolver->resolve(ref));
        }
        // With a token that is never cancelled: the same answers.
        {
            const auto resolver = fresh();
            const CancelSource source;
            for (std::size_t i = 0; i < refs.size(); ++i) {
                const Result<Resolved> got = resolver->resolve(refs[i], source.token());
                REQUIRE(got);
                CHECK(sameAnswer(*got, expected[i]));
            }
        }
        // With a token already cancelled: Cancelled, before any work.
        {
            CancelSource source;
            source.cancel();
            const PollCounter counter;
            const Result<Resolved> got = fresh()->resolve(refs.front(), source.token());
            REQUIRE_FALSE(got);
            CHECK(got.error().code == ErrorCode::Cancelled);
            CHECK(counter.polls == 0);
        }
        // Cancelled at its k-th check, the first resolve on a resolver (its cache empty): Cancelled; then that
        // reference and others, on the same resolver, get the answers of one never cancelled.
        const std::size_t picks[] = {0, refs.size() / 3, refs.size() / 2, refs.size() - 1};
        for (const std::size_t pick : picks) {
            std::size_t checks = 0;
            {
                const CancelSource source;
                const PollCounter counter;
                const Result<Resolved> got = fresh()->resolve(refs[pick], source.token());
                REQUIRE(got);
                checks = counter.polls;
            }
            INFO("reference " << pick << " (" << checks << " checks when not cancelled)");
            if (elements[pick].kind == kernel::SubKind::Face)
                CHECK(checks > 0);
            const std::size_t stride = std::max<std::size_t>(1, checks / 24);
            for (std::size_t k = 1; k <= checks; k += stride) {
                INFO("cancelled at check " << k);
                const auto resolver = fresh();
                {
                    CancelSource source;
                    const PollCounter counter(&source, k);
                    const Result<Resolved> got = resolver->resolve(refs[pick], source.token());
                    REQUIRE_FALSE(got);
                    CHECK(got.error().code == ErrorCode::Cancelled);
                    CHECK(counter.polls == k); // it stopped at the check that saw the cancel
                }
                const Result<Resolved> again = resolver->resolve(refs[pick], CancelSource().token());
                REQUIRE(again);
                CHECK(sameAnswer(*again, expected[pick]));
                CHECK(sameAnswer(resolver->resolve(refs[pick]), expected[pick]));
                for (std::size_t i = k % 7; i < refs.size(); i += 7)
                    CHECK(sameAnswer(resolver->resolve(refs[i]), expected[i]));
            }
        }
    }
}

// M6: the resolvers of one shape share its caches (territory.h sharedTerritories), so what a cancelled resolve finished
// making serves the next resolver of the shape (a rebuild cancelled and started again). Resolves on new resolvers, each
// cancelled one check later than the one before, until one is not: the answers are those of resolvers that never shared
// nor were cancelled.
TEST_CASE("Resolvers of one shape share its caches, and a cancelled resolve leaves only what it finished in them",
          "[naming][resolver][cancel]")
{
    const std::vector<Vec2> holes = grid4x4();
    // New shapes, whose shared caches no resolver has filled yet.
    for (const kernel::Shape& shape : {plate(holes), take(kernel::testing::makeSphere(Vec3{0, 0, 0}, 5.0))}) {
        const ElementMap map = nameImported(kImport, shape);
        const auto fresh = [&] {
            return makeResolver({ResolverBody{kBody, map, shape}});
        };
        const auto elements = test::allElements(shape);
        std::vector<TopoRef> refs;
        std::vector<Resolved> expected;
        {
            const SharedTerritories own(false);
            for (const kernel::SubId sub : elements)
                refs.push_back(fresh()->makeRef(kBody, sub));
            const auto resolver = fresh();
            for (const TopoRef& ref : refs)
                expected.push_back(resolver->resolve(ref));
        }
        for (const std::size_t pick : {std::size_t{0}, refs.size() / 2}) {
            std::size_t cancelled = 0;
            for (std::size_t k = 1;; ++k) {
                CancelSource source;
                const PollCounter counter(&source, k);
                const Result<Resolved> got = fresh()->resolve(refs[pick], source.token());
                if (got) {
                    CHECK(sameAnswer(*got, expected[pick]));
                    break;
                }
                CHECK(got.error().code == ErrorCode::Cancelled);
                CHECK(counter.polls == k);
                ++cancelled;
                REQUIRE(k < 100000);
            }
            INFO("reference " << pick << ": cancelled " << cancelled << " times");
            CHECK(cancelled > 0);
        }
        const auto resolver = fresh();
        for (std::size_t i = 0; i < refs.size(); ++i)
            CHECK(sameAnswer(resolver->resolve(refs[i]), expected[i]));
        // What the resolvers before made, a new one does not make again: it checks the token less often than one with
        // caches of its own (each check before a part it makes; what is left are those before kernel distances).
        {
            const CancelSource source;
            const PollCounter counter;
            REQUIRE(fresh()->resolve(refs.front(), source.token()));
            const std::size_t warm = counter.polls;
            const SharedTerritories own(false);
            const PollCounter cold;
            REQUIRE(fresh()->resolve(refs.front(), source.token()));
            CHECK(warm < cold.polls);
        }
    }
}

// M6: the shared caches on several threads at once, some of whose resolves are cancelled at one of their first checks
// while the others go on: every resolve not cancelled gives the answer of a resolver alone, uncancelled.
TEST_CASE("Resolvers of one shape on eight threads, some resolves cancelled, answer as one alone does",
          "[naming][resolver][cancel]")
{
    const kernel::Shape shape = plate(grid4x4()); // (new: its shared caches are empty)
    const ElementMap map = nameImported(kImport, shape);
    const auto fresh = [&] {
        return makeResolver({ResolverBody{kBody, map, shape}});
    };
    std::vector<TopoRef> refs;
    std::vector<Resolved> expected;
    {
        const SharedTerritories own(false);
        for (const kernel::SubId sub : test::allElements(shape))
            refs.push_back(fresh()->makeRef(kBody, sub));
        const auto resolver = fresh();
        for (const TopoRef& ref : refs)
            expected.push_back(resolver->resolve(ref));
    }
    std::atomic<std::size_t> answered{0}, cancelled{0}, wrong{0};
    std::vector<std::thread> threads;
    for (std::size_t t = 0; t < 8; ++t)
        threads.emplace_back([&, t] {
            for (int round = 0; round < 3; ++round) {
                const auto resolver = fresh();
                for (std::size_t i = 0; i < refs.size(); ++i) {
                    CancelSource source;
                    const bool cancel = (i + t) % 3 == 0;
                    const PollCounter counter(&source, cancel ? 1 + (7 * i + t) % 5 : 0);
                    const Result<Resolved> got = resolver->resolve(refs[i], source.token());
                    if (got) {
                        ++answered;
                        wrong += sameAnswer(*got, expected[i]) ? 0 : 1;
                    } else {
                        ++cancelled;
                        wrong += cancel && got.error().code == ErrorCode::Cancelled ? 0 : 1;
                    }
                }
            }
        });
    for (std::thread& t : threads)
        t.join();
    INFO(answered.load() << " answered, " << cancelled.load() << " cancelled");
    CHECK(wrong.load() == 0);
    CHECK(cancelled.load() > 0);
    CHECK(answered.load() > cancelled.load());
    const auto resolver = fresh();
    for (std::size_t i = 0; i < refs.size(); ++i)
        CHECK(sameAnswer(resolver->resolve(refs[i]), expected[i]));
}

namespace {
// Release only: unoptimised builds and sanitizers are far slower than the budgets below assume.
bool optimisedBuild()
{
#if !defined(NDEBUG) || defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
    return false;
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer) || __has_feature(undefined_behavior_sanitizer)
    return false;
#else
    return true;
#endif
#else
    return true;
#endif
}
} // namespace

// [wallclock]: run alone, as ray_naming_tests_wallclock (tests/tiers.cmake). The budgets are twice the times measured
// in Release on an idle development machine after T-081b's post-condition was given its caches (makeRef about
// 2.3 s, resolve about 0.36 s; before them resolve took about 100 s: the post-condition scanned every element of the
// shape, through a locked map, for every sample of every reference; at 71d2232, before the post-condition, 0.40 s).
TEST_CASE("Runtime of makeRef and resolve on a body with a few thousand faces", "[naming][resolver][perf][wallclock]")
{
    using Clock = std::chrono::steady_clock;
    const kernel::Shape star = take(kernel::testing::makeStarPrism(1500, 200.0, 180.0, 25.0));
    const auto elements = test::allElements(star);
    std::vector<TopoRef> refs;
    refs.reserve(elements.size());
    // The references made on a resolver of their own, then resolved on it, with the reference workload
    // (tests/support/bench_ratio.h; the resolver works on the calling thread) before, between and after: the makeRef
    // sample is bracketed by the first two, the resolve sample by the last two. Taken again, on a new resolver, while
    // either pair disagrees. The allowed ratios keep the budgets on the development machine, quiet (reference 18.0 ms
    // there): makeRef 4600 / 18.0 = 256, resolve 720 / 18.0 = 40.0. Each try's resolver has caches of its own (none
    // shared with the resolvers before it), as the first resolver of a shape has.
    const SharedTerritories own(false);
    bench::Sample made, resolved;
    std::size_t exact = 0;
    for (int attempt = 0; attempt < (bench::absoluteMode() ? 1 : bench::kMaxTries); ++attempt) {
        const auto fresh = resolverFor(star);
        refs.clear();
        exact = 0;
        const bench::PinToProcessor pin; // references and work on one core
        const bench::Timed r0 = bench::reference();
        made.refBeforeMs = r0.wallMs;
        made.refBeforeThreadMs = r0.threadMs;
        bench::Span making;
        for (const kernel::SubId sub : elements)
            refs.push_back(fresh->makeRef(kBody, sub));
        making.stretch();
        made.setWork(making.elapsed());
        const bench::Timed r1 = bench::reference();
        made.refAfterMs = resolved.refBeforeMs = r1.wallMs;
        made.refAfterThreadMs = resolved.refBeforeThreadMs = r1.threadMs;
        bench::Span resolving;
        for (const TopoRef& ref : refs)
            exact += fresh->resolve(ref).state == ResolveState::Exact ? 1 : 0;
        resolving.stretch();
        resolved.setWork(resolving.elapsed());
        const bench::Timed r2 = bench::reference();
        resolved.refAfterMs = r2.wallMs;
        resolved.refAfterThreadMs = r2.threadMs;
        if (made.steady() && resolved.steady())
            break;
    }
    CHECK(exact == elements.size());
    std::printf("[naming perf] %zu references: makeRef %.1f ms, resolve %.1f ms\n", elements.size(), made.ms,
                resolved.ms);
    if (optimisedBuild()) {
        bench::judge({"makeRef of every element", 4600.0}, made);
        bench::judge({"resolve of every reference", 720.0}, resolved);
    }
    bench::finish();
}
