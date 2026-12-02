// The drawing data model's helpers (model.h).
#include <ray_drawing/model.h>

#include <cmath>
#include <set>

namespace ray::drawing {
namespace {

Vec3 add(Vec3 a, Vec3 b)
{
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}
Vec3 mul(double k, Vec3 a)
{
    return {k * a.x, k * a.y, k * a.z};
}
double dot(Vec3 a, Vec3 b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
Vec3 cross(Vec3 a, Vec3 b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
std::optional<Vec3> unit(Vec3 a)
{
    const double n = std::sqrt(dot(a, a));
    if (!(n > 1e-12) || !std::isfinite(n)) {
        return std::nullopt;
    }
    return mul(1 / n, a);
}

// dir and up made orthonormal (up keeps its side of dir).
Result<ViewFrame> orthonormal(Vec3 dir, Vec3 up)
{
    auto d = unit(dir);
    if (!d) {
        return tl::unexpected(Error{ErrorCode::InvalidArgument, "A view direction must not be zero", {}});
    }
    auto u = unit(add(up, mul(-dot(up, *d), *d)));
    if (!u) {
        return tl::unexpected(
            Error{ErrorCode::InvalidArgument, "A view's up direction must not be along its view direction", {}});
    }
    return ViewFrame{*d, *u};
}

Vec3 neg(Vec3 a)
{
    return {-a.x, -a.y, -a.z};
}

} // namespace

Vec3 ViewFrame::right() const
{
    return cross(dir, up);
}

const Drawing* DrawingSet::find(const DrawingId& id) const
{
    for (const Drawing& d : drawings) {
        if (d.id == id) {
            return &d;
        }
    }
    return nullptr;
}

Vec2 sheetSizeMm(const Sheet& sheet)
{
    Vec2 s{};
    switch (sheet.size) {
    case SheetSize::A4:
        s = {297, 210};
        break;
    case SheetSize::A3:
        s = {420, 297};
        break;
    case SheetSize::A2:
        s = {594, 420};
        break;
    case SheetSize::A1:
        s = {841, 594};
        break;
    case SheetSize::A0:
        s = {1189, 841};
        break;
    case SheetSize::AnsiA:
        s = {279.4, 215.9};
        break;
    case SheetSize::AnsiB:
        s = {431.8, 279.4};
        break;
    case SheetSize::AnsiC:
        s = {558.8, 431.8};
        break;
    case SheetSize::AnsiD:
        s = {863.6, 558.8};
        break;
    case SheetSize::AnsiE:
        s = {1117.6, 863.6};
        break;
    case SheetSize::Custom:
        return {sheet.width, sheet.height};
    }
    if (sheet.orientation == Orientation::Portrait) {
        std::swap(s.x, s.y);
    }
    return s;
}

const char* sheetSizeName(SheetSize size)
{
    switch (size) {
    case SheetSize::A4:
        return "A4";
    case SheetSize::A3:
        return "A3";
    case SheetSize::A2:
        return "A2";
    case SheetSize::A1:
        return "A1";
    case SheetSize::A0:
        return "A0";
    case SheetSize::AnsiA:
        return "ANSI A";
    case SheetSize::AnsiB:
        return "ANSI B";
    case SheetSize::AnsiC:
        return "ANSI C";
    case SheetSize::AnsiD:
        return "ANSI D";
    case SheetSize::AnsiE:
        return "ANSI E";
    case SheetSize::Custom:
        return "Custom";
    }
    return "Custom";
}

Result<ViewFrame> baseFrame(const View& view)
{
    const double s = 1 / std::sqrt(3.0);
    switch (view.orient) {
    case Orient::Front:
        return ViewFrame{{0, 1, 0}, {0, 0, 1}};
    case Orient::Back:
        return ViewFrame{{0, -1, 0}, {0, 0, 1}};
    case Orient::Right:
        return ViewFrame{{-1, 0, 0}, {0, 0, 1}};
    case Orient::Left:
        return ViewFrame{{1, 0, 0}, {0, 0, 1}};
    case Orient::Top:
        return ViewFrame{{0, 0, -1}, {0, 1, 0}};
    case Orient::Bottom:
        return ViewFrame{{0, 0, 1}, {0, -1, 0}};
    case Orient::Iso:
        return orthonormal({-s, s, -s}, {0, 0, 1});
    case Orient::Custom:
        return orthonormal(view.dir, view.up);
    }
    return ViewFrame{};
}

ViewFrame projectedFrame(const ViewFrame& p, Side side)
{
    const Vec3 r = p.right();
    switch (side) {
    case Side::Right:
        return {neg(r), p.up};
    case Side::Left:
        return {r, p.up};
    case Side::Top:
        return {neg(p.up), p.dir};
    case Side::Bottom:
        return {p.up, neg(p.dir)};
    }
    return p;
}

Vec2 auxiliaryLook(Vec2 a, Vec2 b, bool flip)
{
    const double dx = b.x - a.x, dy = b.y - a.y;
    const double n = std::hypot(dx, dy);
    if (!(n > 1e-12) || !std::isfinite(n)) {
        return {0, 0};
    }
    const Vec2 t{dx / n, dy / n};
    return flip ? Vec2{t.y, -t.x} : Vec2{-t.y, t.x};
}

Result<ViewFrame> auxiliaryFrame(const ViewFrame& p, Vec2 a, Vec2 b, bool flip)
{
    const Vec2 look = auxiliaryLook(a, b, flip);
    if (look.x == 0 && look.y == 0) {
        return tl::unexpected(
            Error{ErrorCode::InvalidArgument, "An auxiliary view's edge must have two different ends", {}});
    }
    // The edge as it reads left to right (straight up and down: downwards, an arbitrary but fixed choice), and the
    // side it is seen from: up is the parent's view direction when that side is a quarter turn counter-clockwise from
    // the edge so read (the view then unfolds from its parent as a projected view does, turned the least to read
    // level), else its opposite. Then right = dir x up runs along the edge.
    const double n = std::hypot(b.x - a.x, b.y - a.y);
    Vec2 t{(b.x - a.x) / n, (b.y - a.y) / n};
    if (t.x < -1e-12 || (std::abs(t.x) <= 1e-12 && t.y > 0)) {
        t = {-t.x, -t.y};
    }
    const Vec2 ccw{-t.y, t.x};
    const double sign = look.x * ccw.x + look.y * ccw.y > 0 ? 1.0 : -1.0;
    const Vec3 r = p.right();
    const Vec3 look3 = add(mul(look.x, r), mul(look.y, p.up));
    return orthonormal(neg(look3), mul(sign, p.dir));
}

Side placementSide(Side side, ProjectionAngle angle)
{
    if (angle == ProjectionAngle::Third) {
        return side;
    }
    switch (side) {
    case Side::Right:
        return Side::Left;
    case Side::Left:
        return Side::Right;
    case Side::Top:
        return Side::Bottom;
    case Side::Bottom:
        return Side::Top;
    }
    return side;
}

const View* findView(const Sheet& sheet, const ViewId& id)
{
    for (const View& v : sheet.views) {
        if (v.id == id) {
            return &v;
        }
    }
    return nullptr;
}

const TitleTemplate& titleTemplateOf(const Drawing& d, std::size_t sheetIndex)
{
    static const TitleTemplate fallback = defaultTitleTemplate();
    if (sheetIndex < d.sheets.size() && d.sheets[sheetIndex].titleBlock) {
        return *d.sheets[sheetIndex].titleBlock;
    }
    return d.titleBlock ? *d.titleBlock : fallback;
}

namespace {

Result<ViewFrame> frameOf(const Sheet& sheet, const View& view, std::map<ViewId, ViewFrame>& done,
                          std::set<ViewId>& busy)
{
    if (auto it = done.find(view.id); it != done.end()) {
        return it->second;
    }
    if (view.kind == ViewKind::Base) {
        auto f = baseFrame(view);
        if (f) {
            done[view.id] = *f;
        }
        return f;
    }
    const View* parent = view.parent ? findView(sheet, *view.parent) : nullptr;
    if (parent == nullptr) {
        return tl::unexpected(
            Error{ErrorCode::InvalidArgument, "The view '" + view.name + "' has no parent view on its sheet", {}});
    }
    if (!busy.insert(view.id).second) {
        return tl::unexpected(Error{ErrorCode::InvalidArgument, "The view '" + view.name + "' is its own parent", {}});
    }
    auto pf = frameOf(sheet, *parent, done, busy);
    if (!pf) {
        return pf;
    }
    ViewFrame f = *pf;
    if (view.kind == ViewKind::Projected) {
        f = projectedFrame(*pf, view.side);
    } else if (view.kind == ViewKind::Section) {
        const Vec3 r = pf->right();
        const Vec3 u = pf->up;
        auto t = unit(add(mul(view.cutB.x - view.cutA.x, r), mul(view.cutB.y - view.cutA.y, u)));
        if (!t) {
            return tl::unexpected(
                Error{ErrorCode::InvalidArgument, "The section line of '" + view.name + "' has no length", {}});
        }
        // Looking along a->b turned a quarter turn counter-clockwise on the parent ((d x u) x d = u), or the other way.
        Vec3 w = cross(*t, pf->dir);
        if (view.flip) {
            w = neg(w);
        }
        // Up: of t, -t, d, -d, the one nearest the up of the projected view looking the same way.
        const double wr = dot(w, r);
        const double wu = dot(w, u);
        const Side from =
            std::abs(wr) >= std::abs(wu) ? (wr < 0 ? Side::Right : Side::Left) : (wu < 0 ? Side::Top : Side::Bottom);
        const Vec3 want = projectedFrame(*pf, from).up;
        const Vec3 candidates[] = {*t, neg(*t), pf->dir, neg(pf->dir)};
        Vec3 best = candidates[0];
        double bestDot = -2;
        for (const Vec3& c : candidates) {
            if (dot(c, want) > bestDot) {
                bestDot = dot(c, want);
                best = c;
            }
        }
        f = ViewFrame{w, best};
    } else if (view.kind == ViewKind::Auxiliary) {
        auto af = auxiliaryFrame(*pf, view.edgeA, view.edgeB, view.flip);
        if (!af) {
            return tl::unexpected(
                Error{ErrorCode::InvalidArgument, "The reference edge of '" + view.name + "' has no length", {}});
        }
        f = *af;
    }
    busy.erase(view.id);
    done[view.id] = f;
    return f;
}

} // namespace

Result<std::map<ViewId, ViewFrame>> viewFrames(const Sheet& sheet)
{
    std::map<ViewId, ViewFrame> done;
    for (const View& v : sheet.views) {
        std::set<ViewId> busy;
        auto f = frameOf(sheet, v, done, busy);
        if (!f) {
            return tl::unexpected(f.error());
        }
    }
    return done;
}

const Annotation* findAnnotation(const Sheet& sheet, const AnnotationId& id)
{
    for (const Annotation& a : sheet.annotations) {
        if (a.id == id) {
            return &a;
        }
    }
    return nullptr;
}

DimStyle defaultDimStyle(DimStandard standard, UnitSystem units)
{
    DimStyle s;
    s.standard = standard;
    s.decimals = units == UnitSystem::Inch ? 3 : 2;
    if (standard == DimStandard::Asme) {
        s.placement = TextPlacement::InLine;
        s.unidirectional = true;
        s.extensionGap = 1.5;
        s.extensionOvershoot = 3;
    }
    return s;
}

Scale viewScale(const Sheet& sheet, const View& view)
{
    const View* at = &view;
    for (int guard = 0; at != nullptr && guard < 64; ++guard) {
        if (at->scale) {
            return *at->scale;
        }
        if (at->kind == ViewKind::Base || at->kind == ViewKind::Detail || !at->parent) {
            break;
        }
        at = findView(sheet, *at->parent);
    }
    if (view.kind == ViewKind::Detail && at == &view) {
        // A detail view without a scale of its own: twice its parent's.
        if (view.parent) {
            if (const View* p = findView(sheet, *view.parent)) {
                const Scale ps = viewScale(sheet, *p);
                return ps.den % 2 == 0 ? Scale{ps.num, ps.den / 2} : Scale{ps.num * 2, ps.den};
            }
        }
    }
    return sheet.scale;
}

std::string scaleText(Scale s)
{
    return std::to_string(s.num) + ":" + std::to_string(s.den);
}

bool hasLetter(ViewKind k)
{
    return k == ViewKind::Section || k == ViewKind::Detail || k == ViewKind::Auxiliary;
}

bool canBreak(ViewKind k)
{
    return k != ViewKind::Detail;
}

bool labelShown(const View& v)
{
    return v.showLabel.value_or(hasLetter(v.kind));
}

std::string viewCaption(const View& v)
{
    if (!v.caption.empty()) {
        return v.caption;
    }
    if (v.kind == ViewKind::Section) {
        return "SECTION " + v.label + "-" + v.label;
    }
    if (v.kind == ViewKind::Detail) {
        return "DETAIL " + v.label;
    }
    if (v.kind == ViewKind::Auxiliary) {
        return "VIEW " + v.label;
    }
    std::string s = v.name;
    for (char& ch : s) {
        if (ch >= 'a' && ch <= 'z') {
            ch = static_cast<char>(ch - 'a' + 'A');
        }
    }
    return s;
}

std::string nextViewLetter(const Drawing& d)
{
    std::set<std::string> used;
    for (const Sheet& s : d.sheets) {
        for (const View& v : s.views) {
            if (hasLetter(v.kind)) {
                used.insert(v.label);
            }
        }
    }
    std::vector<std::string> letters;
    for (char c = 'A'; c <= 'Z'; ++c) {
        if (c != 'I' && c != 'O' && c != 'Q') {
            letters.emplace_back(1, c);
        }
    }
    for (const std::string& l : letters) {
        if (!used.count(l)) {
            return l;
        }
    }
    for (const std::string& a : letters) {
        for (const std::string& b : letters) {
            if (!used.count(a + b)) {
                return a + b;
            }
        }
    }
    return "A";
}

} // namespace ray::drawing
