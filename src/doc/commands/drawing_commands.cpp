// The drawing commands (2D drawings, feature-gaps.md 2.4): each is one undo step on DocState::drawings. The arguments'
// drawing and view objects have the stored form (drawing_json.h). A state whose last drawing is removed stores none
// (DocState::drawings null), so it hashes like one that never had any. Drawings never change toolpaths or G-code.
//
//   drawing.add          {"drawing": Drawing}                       a new drawing (its id must be new)
//   drawing.set          {"drawing": Drawing}                       replaces the drawing with that id (any edit)
//   drawing.remove       {"id": "<drawing>"}
//   drawing.view.add     {"drawing", "sheet", "view": View}         a view on a sheet (its parent on that sheet)
//   drawing.view.move    {"drawing", "view", "position": [x, y]}    sheet mm
//   drawing.view.remove  {"drawing", "view"}                        with the views made from it (their children)
//                                                                   and the annotations on them
//   drawing.annotation.add     {"drawing", "sheet", "annotation": Annotation}   a dimension or annotation on a view of
//                                                                               the sheet (its id must be new)
//   drawing.annotation.edit    {"drawing", "annotation": Annotation}  replaces the annotation with that id (its view
//                                                                     on the same sheet)
//   drawing.annotation.remove  {"drawing", "ids": ["<annotation>"...]}  one or more, from any sheet
//   drawing.annotation.move    {"drawing", "id", "position": [x, y]}  its text position, sheet mm from its view's
//                                                                     position
//   drawing.annotation.remember {"drawings": [{"drawing", "values"?: [{"id", "text": ["..."]}...],
//                                "views"?: [{"id", "edge": [[x, y], [x, y]]}...]}...]}  the last good values kept with
//                                annotations of one or more drawings (Annotation::lastGood; [] clears), and the edges
//                                of auxiliary views as they now are on their parents (View::edgeA, edgeB: they follow
//                                the model edge they were picked from). The app folds it into the step that changed
//                                them (Document::amendTop), so it is not an action of its own (ray_api/drawing.h
//                                lastGoodAmendment).
// The title block, each a change of the drawing as it is when the command runs (so quick edits of several fields one
// after another all land):
//   drawing.titleblock.field     {"drawing", "key", "text"}          a field's text; "" removes it (automatic again)
//   drawing.titleblock.template  {"drawing", "template": T|null, "sheet"?, "keepSheets"?}  the drawing's template
//                                (null: the default; the sheets' own are dropped, unless "keepSheets": true, as the
//                                template editor's edits keep them), or with "sheet" that sheet's own (null: none)
//   drawing.revision.add         {"drawing", "revision": {"rev","description","date","approved"}}  after the last
//   drawing.revision.edit        {"drawing", "index", "revision"}    the members of the row given ({"date": "..."}
//                                                                    changes the date only)
//   drawing.revision.remove      {"drawing", "index"}
#include "args.h"
#include "commands.h"
#include "drawing_json.h"

#include <ray_drawing/model.h>

#include <algorithm>
#include <cmath>
#include <set>

namespace ray::doc::commands {
namespace {

using json::Value;
using namespace ray::drawing;

#define RAY_DRW_TRY(var, expr)                                                                                         \
    auto var = (expr);                                                                                                 \
    if (!var) {                                                                                                        \
        return tl::unexpected(var.error());                                                                            \
    }

using ApplyFn = Result<DocStatePtr> (*)(const DocState& before, std::string_view argsJson);

class DrawingCommand final : public ICommandHandler {
public:
    DrawingCommand(std::string_view name, std::string schema, ApplyFn fn)
        : name_(name), schema_(std::move(schema)), fn_(fn)
    {
    }
    std::string_view name() const override { return name_; }
    std::string_view argsSchemaJson() const override { return schema_; }
    bool changesToolpathsOrGcode() const override { return false; }
    Result<DocStatePtr> apply(DocStatePtr before, std::string_view argsJson) const override
    {
        if (!before) {
            return invalidArgument(std::string(name_) + ": there is no document snapshot to apply it to");
        }
        try {
            return fn_(*before, argsJson);
        } catch (const std::bad_alloc&) {
            return tl::unexpected(Error{ErrorCode::Internal, std::string(name_) + ": out of memory", {}});
        } catch (...) {
            return tl::unexpected(Error{ErrorCode::Internal, std::string(name_) + ": unexpected failure", {}});
        }
    }

private:
    std::string_view name_;
    std::string schema_;
    ApplyFn fn_;
};

constexpr std::string_view kAdd = "drawing.add";
constexpr std::string_view kSet = "drawing.set";
constexpr std::string_view kRemove = "drawing.remove";
constexpr std::string_view kViewAdd = "drawing.view.add";
constexpr std::string_view kViewMove = "drawing.view.move";
constexpr std::string_view kViewRemove = "drawing.view.remove";
constexpr std::string_view kAnnAdd = "drawing.annotation.add";
constexpr std::string_view kAnnEdit = "drawing.annotation.edit";
constexpr std::string_view kAnnRemove = "drawing.annotation.remove";
constexpr std::string_view kAnnMove = "drawing.annotation.move";
constexpr std::string_view kAnnRemember = "drawing.annotation.remember";
constexpr std::string_view kTitleField = "drawing.titleblock.field";
constexpr std::string_view kTitleTemplate = "drawing.titleblock.template";
constexpr std::string_view kRevAdd = "drawing.revision.add";
constexpr std::string_view kRevEdit = "drawing.revision.edit";
constexpr std::string_view kRevRemove = "drawing.revision.remove";

// The state being edited: a copy of the snapshot with its own copy of the drawings.
struct Edit {
    std::shared_ptr<DocState> doc;
    std::shared_ptr<DrawingSet> set;
    DocStatePtr finish()
    {
        doc->drawings = set->drawings.empty() ? nullptr : std::shared_ptr<const DrawingSet>(set);
        return doc;
    }
};
Edit edit(const DocState& before)
{
    Edit e;
    e.doc = std::make_shared<DocState>(before);
    e.set = before.drawings ? std::make_shared<DrawingSet>(*before.drawings) : std::make_shared<DrawingSet>();
    return e;
}

Drawing* findDrawing(DrawingSet& set, const DrawingId& id)
{
    for (Drawing& d : set.drawings) {
        if (d.id == id) {
            return &d;
        }
    }
    return nullptr;
}

Result<Drawing*> existing(const Args& args, DrawingSet& set, std::string_view key)
{
    RAY_DRW_TRY(id, args.id(key));
    Drawing* d = findDrawing(set, DrawingId{*id});
    if (d == nullptr) {
        return args.error(key, "names no drawing of this document (" + id->toString() + ")");
    }
    return d;
}

Result<Drawing> drawingArg(const Args& args)
{
    RAY_DRW_TRY(v, args.optValue("drawing"));
    if (*v == nullptr) {
        return args.error("drawing", "is missing");
    }
    return drawingjson::readDrawing(**v, args.command(), true);
}

Result<DocStatePtr> add(const DocState& before, std::string_view argsJson)
{
    RAY_DRW_TRY(args, Args::parse(kAdd, argsJson, {"drawing"}));
    RAY_DRW_TRY(d, drawingArg(*args));
    Edit e = edit(before);
    if (findDrawing(*e.set, d->id) != nullptr) {
        return args->error("drawing", "has the id of a drawing the document has (" + d->id.value.toString() + ")");
    }
    e.set->drawings.push_back(std::move(*d));
    return e.finish();
}

Result<DocStatePtr> set(const DocState& before, std::string_view argsJson)
{
    RAY_DRW_TRY(args, Args::parse(kSet, argsJson, {"drawing"}));
    RAY_DRW_TRY(d, drawingArg(*args));
    Edit e = edit(before);
    Drawing* at = findDrawing(*e.set, d->id);
    if (at == nullptr) {
        return args->error("drawing", "names no drawing of this document (" + d->id.value.toString() + ")");
    }
    *at = std::move(*d);
    return e.finish();
}

Result<DocStatePtr> remove(const DocState& before, std::string_view argsJson)
{
    RAY_DRW_TRY(args, Args::parse(kRemove, argsJson, {"id"}));
    Edit e = edit(before);
    RAY_DRW_TRY(d, existing(*args, *e.set, "id"));
    const DrawingId id = (*d)->id;
    std::erase_if(e.set->drawings, [&](const Drawing& x) { return x.id == id; });
    return e.finish();
}

// The sheet holding `view`, and its index there.
Sheet* sheetOf(Drawing& d, const ViewId& view, std::size_t* index = nullptr)
{
    for (Sheet& s : d.sheets) {
        for (std::size_t i = 0; i < s.views.size(); ++i) {
            if (s.views[i].id == view) {
                if (index != nullptr) {
                    *index = i;
                }
                return &s;
            }
        }
    }
    return nullptr;
}

Result<DocStatePtr> viewAdd(const DocState& before, std::string_view argsJson)
{
    RAY_DRW_TRY(args, Args::parse(kViewAdd, argsJson, {"drawing", "sheet", "view"}));
    Edit e = edit(before);
    RAY_DRW_TRY(d, existing(*args, *e.set, "drawing"));
    RAY_DRW_TRY(sheetId, args->id("sheet"));
    Sheet* sheet = nullptr;
    for (Sheet& s : (*d)->sheets) {
        if (s.id.value == *sheetId) {
            sheet = &s;
        }
    }
    if (sheet == nullptr) {
        return args->error("sheet", "names no sheet of the drawing (" + sheetId->toString() + ")");
    }
    RAY_DRW_TRY(v, args->optValue("view"));
    if (*v == nullptr) {
        return args->error("view", "is missing");
    }
    RAY_DRW_TRY(view, drawingjson::readView(**v, std::string(kViewAdd), true));
    sheet->views.push_back(std::move(*view));
    if (auto ok = drawingjson::checkDrawing(**d, std::string(kViewAdd), true); !ok) {
        return tl::unexpected(ok.error());
    }
    return e.finish();
}

Result<DocStatePtr> viewMove(const DocState& before, std::string_view argsJson)
{
    RAY_DRW_TRY(args, Args::parse(kViewMove, argsJson, {"drawing", "view", "position"}));
    Edit e = edit(before);
    RAY_DRW_TRY(d, existing(*args, *e.set, "drawing"));
    RAY_DRW_TRY(viewId, args->id("view"));
    std::size_t index = 0;
    Sheet* sheet = sheetOf(**d, ViewId{*viewId}, &index);
    if (sheet == nullptr) {
        return args->error("view", "names no view of the drawing (" + viewId->toString() + ")");
    }
    RAY_DRW_TRY(p, args->optValue("position"));
    const Value* pos = *p;
    if (pos == nullptr || !pos->isArray() || pos->asArray().size() != 2 || !pos->asArray()[0].isNumber() ||
        !pos->asArray()[1].isNumber() || !std::isfinite(pos->asArray()[0].asNumber()) ||
        !std::isfinite(pos->asArray()[1].asNumber())) {
        return args->error("position", "must be [x, y] in mm");
    }
    sheet->views[index].position = {pos->asArray()[0].asNumber(), pos->asArray()[1].asNumber()};
    return e.finish();
}

Result<DocStatePtr> viewRemove(const DocState& before, std::string_view argsJson)
{
    RAY_DRW_TRY(args, Args::parse(kViewRemove, argsJson, {"drawing", "view"}));
    Edit e = edit(before);
    RAY_DRW_TRY(d, existing(*args, *e.set, "drawing"));
    RAY_DRW_TRY(viewId, args->id("view"));
    Sheet* sheet = sheetOf(**d, ViewId{*viewId});
    if (sheet == nullptr) {
        return args->error("view", "names no view of the drawing (" + viewId->toString() + ")");
    }
    // The view and every view made from it, at any depth.
    std::set<ViewId> gone{ViewId{*viewId}};
    for (bool grew = true; grew;) {
        grew = false;
        for (const View& v : sheet->views) {
            if (v.parent && gone.count(*v.parent) != 0 && gone.insert(v.id).second) {
                grew = true;
            }
        }
    }
    std::erase_if(sheet->views, [&](const View& v) { return gone.count(v.id) != 0; });
    std::erase_if(sheet->annotations, [&](const Annotation& a) { return gone.count(a.view) != 0; });
    return e.finish();
}

// The sheet holding the annotation `id`, and its index there.
Sheet* sheetOfAnnotation(Drawing& d, const AnnotationId& id, std::size_t* index = nullptr)
{
    for (Sheet& s : d.sheets) {
        for (std::size_t i = 0; i < s.annotations.size(); ++i) {
            if (s.annotations[i].id == id) {
                if (index != nullptr) {
                    *index = i;
                }
                return &s;
            }
        }
    }
    return nullptr;
}

Result<Annotation> annotationArg(const Args& args)
{
    RAY_DRW_TRY(v, args.optValue("annotation"));
    if (*v == nullptr) {
        return args.error("annotation", "is missing");
    }
    return drawingjson::readAnnotation(**v, args.command(), true);
}

Result<DocStatePtr> annotationAdd(const DocState& before, std::string_view argsJson)
{
    RAY_DRW_TRY(args, Args::parse(kAnnAdd, argsJson, {"annotation", "drawing", "sheet"}));
    Edit e = edit(before);
    RAY_DRW_TRY(d, existing(*args, *e.set, "drawing"));
    RAY_DRW_TRY(sheetId, args->id("sheet"));
    Sheet* sheet = nullptr;
    for (Sheet& s : (*d)->sheets) {
        if (s.id.value == *sheetId) {
            sheet = &s;
        }
    }
    if (sheet == nullptr) {
        return args->error("sheet", "names no sheet of the drawing (" + sheetId->toString() + ")");
    }
    RAY_DRW_TRY(a, annotationArg(*args));
    if (findView(*sheet, a->view) == nullptr) {
        return args->error("annotation", "is on a view the sheet does not have (" + a->view.value.toString() + ")");
    }
    sheet->annotations.push_back(std::move(*a));
    if (auto ok = drawingjson::checkDrawing(**d, std::string(kAnnAdd), true); !ok) {
        return tl::unexpected(ok.error());
    }
    return e.finish();
}

Result<DocStatePtr> annotationEdit(const DocState& before, std::string_view argsJson)
{
    RAY_DRW_TRY(args, Args::parse(kAnnEdit, argsJson, {"annotation", "drawing"}));
    Edit e = edit(before);
    RAY_DRW_TRY(d, existing(*args, *e.set, "drawing"));
    RAY_DRW_TRY(a, annotationArg(*args));
    std::size_t index = 0;
    Sheet* sheet = sheetOfAnnotation(**d, a->id, &index);
    if (sheet == nullptr) {
        return args->error("annotation", "has the id of no annotation of the drawing (" + a->id.value.toString() + ")");
    }
    if (findView(*sheet, a->view) == nullptr) {
        return args->error("annotation", "is on a view its sheet does not have (" + a->view.value.toString() + ")");
    }
    sheet->annotations[index] = std::move(*a);
    return e.finish();
}

Result<DocStatePtr> annotationRemove(const DocState& before, std::string_view argsJson)
{
    RAY_DRW_TRY(args, Args::parse(kAnnRemove, argsJson, {"drawing", "ids"}));
    Edit e = edit(before);
    RAY_DRW_TRY(d, existing(*args, *e.set, "drawing"));
    RAY_DRW_TRY(v, args->optValue("ids"));
    const Value* ids = *v;
    if (ids == nullptr || !ids->isArray() || ids->asArray().empty()) {
        return args->error("ids", "must be an array of at least one annotation id");
    }
    std::set<AnnotationId> gone;
    for (const Value& x : ids->asArray()) {
        const Uuid u = x.isString() ? Uuid::fromString(x.asString()) : Uuid{};
        if (!x.isString() || u.toString() != x.asString() || u == Uuid{}) {
            return args->error("ids", "must be an array of annotation ids");
        }
        if (sheetOfAnnotation(**d, AnnotationId{u}) == nullptr) {
            return args->error("ids", "names no annotation of the drawing (" + u.toString() + ")");
        }
        gone.insert(AnnotationId{u});
    }
    for (Sheet& s : (*d)->sheets) {
        std::erase_if(s.annotations, [&](const Annotation& a) { return gone.count(a.id) != 0; });
    }
    return e.finish();
}

Result<DocStatePtr> annotationMove(const DocState& before, std::string_view argsJson)
{
    RAY_DRW_TRY(args, Args::parse(kAnnMove, argsJson, {"drawing", "id", "position"}));
    Edit e = edit(before);
    RAY_DRW_TRY(d, existing(*args, *e.set, "drawing"));
    RAY_DRW_TRY(id, args->id("id"));
    std::size_t index = 0;
    Sheet* sheet = sheetOfAnnotation(**d, AnnotationId{*id}, &index);
    if (sheet == nullptr) {
        return args->error("id", "names no annotation of the drawing (" + id->toString() + ")");
    }
    RAY_DRW_TRY(p, args->optValue("position"));
    const Value* pos = *p;
    if (pos == nullptr || !pos->isArray() || pos->asArray().size() != 2 || !pos->asArray()[0].isNumber() ||
        !pos->asArray()[1].isNumber() || !std::isfinite(pos->asArray()[0].asNumber()) ||
        !std::isfinite(pos->asArray()[1].asNumber()) || std::abs(pos->asArray()[0].asNumber()) > 1e9 ||
        std::abs(pos->asArray()[1].asNumber()) > 1e9) {
        return args->error("position", "must be [x, y] in mm");
    }
    sheet->annotations[index].textPos = {pos->asArray()[0].asNumber(), pos->asArray()[1].asNumber()};
    return e.finish();
}

// A lower-case UUID other than the nil one, else the nil one.
Uuid uuidValue(const Value* v)
{
    const Uuid u = v != nullptr && v->isString() ? Uuid::fromString(v->asString()) : Uuid{};
    return u != Uuid{} && u.toString() == v->asString() ? u : Uuid{};
}

Result<DocStatePtr> annotationRemember(const DocState& before, std::string_view argsJson)
{
    RAY_DRW_TRY(args, Args::parse(kAnnRemember, argsJson, {"drawings"}));
    Edit e = edit(before);
    RAY_DRW_TRY(g, args->optValue("drawings"));
    const Value* groups = *g;
    if (groups == nullptr || !groups->isArray() || groups->asArray().empty()) {
        return args->error("drawings", "must be an array of at least one {\"drawing\", \"values\"}");
    }
    std::set<Uuid> drawings;
    for (const Value& group : groups->asArray()) {
        const Value* drawingId = group.isObject() ? group.find("drawing") : nullptr;
        const Value* values = group.isObject() ? group.find("values") : nullptr;
        const Value* views = group.isObject() ? group.find("views") : nullptr;
        const Uuid du = uuidValue(drawingId);
        const std::size_t members = 1 + (values != nullptr ? 1 : 0) + (views != nullptr ? 1 : 0);
        if (du == Uuid{} || group.asObject().size() != members || (values == nullptr && views == nullptr) ||
            (values != nullptr && (!values->isArray() || values->asArray().empty())) ||
            (views != nullptr && (!views->isArray() || views->asArray().empty()))) {
            return args->error("drawings", "must be an array of {\"drawing\": \"<drawing>\", \"values\": [{\"id\", "
                                           "\"text\"}...], \"views\": [{\"id\", \"edge\"}...]}, at least one value "
                                           "or view each");
        }
        if (!drawings.insert(du).second) {
            return args->error("drawings", "names the drawing " + du.toString() + " twice");
        }
        Drawing* d = findDrawing(*e.set, DrawingId{du});
        if (d == nullptr) {
            return args->error("drawings", "names no drawing of this document (" + du.toString() + ")");
        }
        // An auxiliary view's edge as it now is on its parent (it follows the model edge it was picked from).
        for (const Value& x : views != nullptr ? views->asArray() : Value::Array{}) {
            const Value* id = x.isObject() ? x.find("id") : nullptr;
            const Value* edge = x.isObject() ? x.find("edge") : nullptr;
            const Uuid u = uuidValue(id);
            const auto point = [](const Value& p) {
                return p.isArray() && p.asArray().size() == 2 && p.asArray()[0].isNumber() &&
                       p.asArray()[1].isNumber() && std::isfinite(p.asArray()[0].asNumber()) &&
                       std::isfinite(p.asArray()[1].asNumber());
            };
            if (u == Uuid{} || edge == nullptr || x.asObject().size() != 2 || !edge->isArray() ||
                edge->asArray().size() != 2 || !point(edge->asArray()[0]) || !point(edge->asArray()[1])) {
                return args->error("drawings",
                                   "views must be an array of {\"id\": \"<view>\", \"edge\": [[x, y], [x, y]]}");
            }
            std::size_t index = 0;
            Sheet* sheet = sheetOf(*d, ViewId{u}, &index);
            if (sheet == nullptr || sheet->views[index].kind != ViewKind::Auxiliary) {
                return args->error("drawings", "names no auxiliary view of the drawing (" + u.toString() + ")");
            }
            const Vec2 a{edge->asArray()[0].asArray()[0].asNumber(), edge->asArray()[0].asArray()[1].asNumber()};
            const Vec2 b{edge->asArray()[1].asArray()[0].asNumber(), edge->asArray()[1].asArray()[1].asNumber()};
            if (std::hypot(b.x - a.x, b.y - a.y) < 1e-6) {
                return args->error("drawings", "an auxiliary view's edge must have two different ends");
            }
            sheet->views[index].edgeA = a;
            sheet->views[index].edgeB = b;
        }
        for (const Value& x : values != nullptr ? values->asArray() : Value::Array{}) {
            const Value* id = x.isObject() ? x.find("id") : nullptr;
            const Value* text = x.isObject() ? x.find("text") : nullptr;
            const Uuid u = uuidValue(id);
            if (u == Uuid{} || text == nullptr || x.asObject().size() != 2) {
                return args->error("drawings",
                                   "values must be an array of {\"id\": \"<annotation>\", \"text\": [\"...\"]}");
            }
            std::size_t index = 0;
            Sheet* sheet = sheetOfAnnotation(*d, AnnotationId{u}, &index);
            if (sheet == nullptr) {
                return args->error("drawings", "names no annotation of the drawing (" + u.toString() + ")");
            }
            RAY_DRW_TRY(lines, drawingjson::readLastGood(*text, args->command() + " text", true));
            sheet->annotations[index].lastGood = std::move(*lines);
        }
    }
    return e.finish();
}

// ---------- The title block ----------
bool fieldKeyOk(const std::string& s)
{
    if (s.empty() || s.size() > 64 || !((s[0] >= 'a' && s[0] <= 'z') || (s[0] >= 'A' && s[0] <= 'Z'))) {
        return false;
    }
    return std::all_of(s.begin(), s.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.' ||
               c == '-';
    });
}

Result<DocStatePtr> titleField(const DocState& before, std::string_view argsJson)
{
    RAY_DRW_TRY(args, Args::parse(kTitleField, argsJson, {"drawing", "key", "text"}));
    Edit e = edit(before);
    RAY_DRW_TRY(d, existing(*args, *e.set, "drawing"));
    RAY_DRW_TRY(key, args->text("key"));
    if (!fieldKeyOk(*key)) {
        return args->error("key", "must be a field name: a letter, then letters, digits, '_', '.' or '-'");
    }
    RAY_DRW_TRY(text, args->string("text"));
    if (text->size() > 2000) {
        return args->error("text", "is too long (at most 2000 bytes)");
    }
    if (text->empty()) {
        (*d)->fields.erase(*key);
    } else {
        (*d)->fields[*key] = *text;
    }
    return e.finish();
}

// A template's pictures share their bytes with the same pictures of the drawing's templates before (an edit of a
// template with a logo keeps one copy of it, not one per undo step).
void sharePictures(TitleTemplate& t, const Drawing& before)
{
    std::vector<const RasterImage*> known;
    const auto collect = [&](const std::optional<TitleTemplate>& from) {
        if (from) {
            for (const TitleCell& c : from->cells) {
                if (!c.image.empty()) {
                    known.push_back(&c.image);
                }
            }
        }
    };
    collect(before.titleBlock);
    for (const Sheet& s : before.sheets) {
        collect(s.titleBlock);
    }
    for (TitleCell& c : t.cells) {
        for (const RasterImage* k : known) {
            if (!c.image.empty() && c.image == *k) {
                c.image.bytes = k->bytes;
                break;
            }
        }
    }
}

Result<DocStatePtr> titleTemplate(const DocState& before, std::string_view argsJson)
{
    RAY_DRW_TRY(args, Args::parse(kTitleTemplate, argsJson, {"drawing", "keepSheets", "sheet", "template"}));
    Edit e = edit(before);
    RAY_DRW_TRY(d, existing(*args, *e.set, "drawing"));
    if (!args->has("template")) {
        return args->error("template", "is missing (a template, or null for the default)");
    }
    RAY_DRW_TRY(v, args->optValue("template"));
    RAY_DRW_TRY(keepSheets, args->optBool("keepSheets"));
    std::optional<TitleTemplate> t;
    if (!(*v)->isNull()) {
        RAY_DRW_TRY(read, drawingjson::readTitleBlock(**v, args->command() + " template", true));
        t = std::move(*read);
        sharePictures(*t, **d);
    }
    if (args->has("sheet")) {
        if (keepSheets->has_value()) {
            return args->error("keepSheets", "is for the drawing's template, not a sheet's own");
        }
        RAY_DRW_TRY(sheetId, args->id("sheet"));
        Sheet* sheet = nullptr;
        for (Sheet& s : (*d)->sheets) {
            if (s.id.value == *sheetId) {
                sheet = &s;
            }
        }
        if (sheet == nullptr) {
            return args->error("sheet", "names no sheet of the drawing (" + sheetId->toString() + ")");
        }
        sheet->titleBlock = std::move(t);
        return e.finish();
    }
    // The whole drawing: the default is not stored, and no sheet keeps one of its own (unless "keepSheets": an edit of
    // the drawing's template leaves the sheets that have their own as they are).
    (*d)->titleBlock = t && *t == defaultTitleTemplate() ? std::nullopt : std::move(t);
    if (!keepSheets->value_or(false)) {
        for (Sheet& s : (*d)->sheets) {
            s.titleBlock.reset();
        }
    }
    return e.finish();
}

Result<Revision> revisionArg(const Args& args)
{
    RAY_DRW_TRY(v, args.optValue("revision"));
    if (*v == nullptr) {
        return args.error("revision", "is missing");
    }
    return drawingjson::readRevision(**v, args.command() + " revision", true);
}

Result<DocStatePtr> revisionAdd(const DocState& before, std::string_view argsJson)
{
    RAY_DRW_TRY(args, Args::parse(kRevAdd, argsJson, {"drawing", "revision"}));
    Edit e = edit(before);
    RAY_DRW_TRY(d, existing(*args, *e.set, "drawing"));
    RAY_DRW_TRY(r, revisionArg(*args));
    if ((*d)->revisions.size() >= 1000) {
        return args->error("revision", "is one too many (a drawing keeps at most 1000)");
    }
    (*d)->revisions.push_back(std::move(*r));
    return e.finish();
}

Result<DocStatePtr> revisionEdit(const DocState& before, std::string_view argsJson)
{
    RAY_DRW_TRY(args, Args::parse(kRevEdit, argsJson, {"drawing", "index", "revision"}));
    Edit e = edit(before);
    RAY_DRW_TRY(d, existing(*args, *e.set, "drawing"));
    RAY_DRW_TRY(index, args->optIndex("index", 999));
    if (!*index || **index >= (*d)->revisions.size()) {
        return args->error("index", "names no revision row of the drawing");
    }
    RAY_DRW_TRY(r, revisionArg(*args));
    // Only the members given change (quick edits of two fields of one row both land).
    RAY_DRW_TRY(v, args->optValue("revision"));
    Revision& row = (*d)->revisions[**index];
    if ((*v)->find("rev") != nullptr) {
        row.rev = r->rev;
    }
    if ((*v)->find("description") != nullptr) {
        row.description = r->description;
    }
    if ((*v)->find("date") != nullptr) {
        row.date = r->date;
    }
    if ((*v)->find("approved") != nullptr) {
        row.approved = r->approved;
    }
    if (!r->extraJson.empty()) {
        row.extraJson = r->extraJson;
    }
    return e.finish();
}

Result<DocStatePtr> revisionRemove(const DocState& before, std::string_view argsJson)
{
    RAY_DRW_TRY(args, Args::parse(kRevRemove, argsJson, {"drawing", "index"}));
    Edit e = edit(before);
    RAY_DRW_TRY(d, existing(*args, *e.set, "drawing"));
    RAY_DRW_TRY(index, args->optIndex("index", 999));
    if (!*index || **index >= (*d)->revisions.size()) {
        return args->error("index", "names no revision row of the drawing");
    }
    (*d)->revisions.erase((*d)->revisions.begin() + static_cast<std::ptrdiff_t>(**index));
    return e.finish();
}

std::string schema(std::string_view required, std::string_view properties)
{
    return R"({"type":"object","additionalProperties":false,"required":[)" + std::string(required) +
           R"(],"properties":{)" + std::string(properties) + "}}";
}

} // namespace

std::vector<std::unique_ptr<ICommandHandler>> makeDrawingCommandHandlers()
{
    const std::string uuid =
        R"({"type":"string","pattern":"^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$"})";
    const std::string object =
        R"x({"type":"object","description":"The stored form (src/doc/commands/drawing_json.h)"})x";
    const std::string point = R"({"type":"array","items":{"type":"number"},"minItems":2,"maxItems":2})";
    std::vector<std::unique_ptr<ICommandHandler>> out;
    out.push_back(std::make_unique<DrawingCommand>(kAdd, schema(R"("drawing")", R"("drawing":)" + object), &add));
    out.push_back(std::make_unique<DrawingCommand>(kSet, schema(R"("drawing")", R"("drawing":)" + object), &set));
    out.push_back(std::make_unique<DrawingCommand>(kRemove, schema(R"("id")", R"("id":)" + uuid), &remove));
    out.push_back(std::make_unique<DrawingCommand>(
        kViewAdd,
        schema(R"("drawing","sheet","view")", R"("drawing":)" + uuid + R"(,"sheet":)" + uuid + R"(,"view":)" + object),
        &viewAdd));
    out.push_back(std::make_unique<DrawingCommand>(
        kViewMove,
        schema(R"("drawing","view","position")",
               R"("drawing":)" + uuid + R"(,"view":)" + uuid + R"(,"position":)" + point),
        &viewMove));
    out.push_back(std::make_unique<DrawingCommand>(
        kViewRemove, schema(R"("drawing","view")", R"("drawing":)" + uuid + R"(,"view":)" + uuid), &viewRemove));
    out.push_back(std::make_unique<DrawingCommand>(
        kAnnAdd,
        schema(R"("drawing","sheet","annotation")",
               R"("drawing":)" + uuid + R"(,"sheet":)" + uuid + R"(,"annotation":)" + object),
        &annotationAdd));
    out.push_back(std::make_unique<DrawingCommand>(
        kAnnEdit, schema(R"("drawing","annotation")", R"("drawing":)" + uuid + R"(,"annotation":)" + object),
        &annotationEdit));
    out.push_back(std::make_unique<DrawingCommand>(
        kAnnRemove,
        schema(R"("drawing","ids")",
               R"("drawing":)" + uuid + R"(,"ids":{"type":"array","minItems":1,"items":)" + uuid + "}"),
        &annotationRemove));
    out.push_back(std::make_unique<DrawingCommand>(
        kAnnMove,
        schema(R"("drawing","id","position")", R"("drawing":)" + uuid + R"(,"id":)" + uuid + R"(,"position":)" + point),
        &annotationMove));
    out.push_back(std::make_unique<DrawingCommand>(
        kAnnRemember,
        schema(R"("drawings")",
               R"("drawings":{"type":"array","minItems":1,"items":{"type":"object","additionalProperties":false,)"
               R"("required":["drawing"],"properties":{"drawing":)" +
                   uuid +
                   R"(,"values":{"type":"array","minItems":1,"items":{"type":"object","additionalProperties":false,)"
                   R"("required":["id","text"],"properties":{"id":)" +
                   uuid +
                   R"(,"text":{"type":"array","maxItems":64,"items":{"type":"string"}}}}})"
                   R"(,"views":{"type":"array","minItems":1,"items":{"type":"object","additionalProperties":false,)"
                   R"("required":["id","edge"],"properties":{"id":)" +
                   uuid + R"(,"edge":{"type":"array","minItems":2,"maxItems":2,"items":)" + point + "}}}}}}}"),
        &annotationRemember));
    const std::string text = R"({"type":"string"})";
    const std::string index = R"({"type":"integer","minimum":0})";
    out.push_back(std::make_unique<DrawingCommand>(
        kTitleField,
        schema(R"("drawing","key","text")", R"("drawing":)" + uuid + R"(,"key":)" + text + R"(,"text":)" + text),
        &titleField));
    out.push_back(std::make_unique<DrawingCommand>(
        kTitleTemplate,
        schema(
            R"("drawing","template")",
            R"("drawing":)" + uuid + R"(,"sheet":)" + uuid +
                R"x(,"keepSheets":{"type":"boolean","description":"The drawing's template changed without dropping the sheets' own"})x"
                R"x(,"template":{"type":["object","null"],"description":"A title block template (ray_drawing/titleblock.h), null for the default"})x"),
        &titleTemplate));
    out.push_back(std::make_unique<DrawingCommand>(
        kRevAdd, schema(R"("drawing","revision")", R"("drawing":)" + uuid + R"(,"revision":)" + object), &revisionAdd));
    out.push_back(std::make_unique<DrawingCommand>(
        kRevEdit,
        schema(R"("drawing","index","revision")",
               R"("drawing":)" + uuid + R"(,"index":)" + index + R"(,"revision":)" + object),
        &revisionEdit));
    out.push_back(std::make_unique<DrawingCommand>(
        kRevRemove, schema(R"("drawing","index")", R"("drawing":)" + uuid + R"(,"index":)" + index), &revisionRemove));
    return out;
}

} // namespace ray::doc::commands
