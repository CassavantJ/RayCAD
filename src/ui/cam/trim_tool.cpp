// The trim mode of the CAM workspace (cam/trim_tool.h, feature gap B16).
#include "trim_tool.h"

#include "../app_context.h"
#include "../palette_commands.h"
#include "../scene_controller.h"
#include "../selection_model.h"
#include "../session.h"
#include "../ui_commands.h"
#include "../units.h"
#include "fixtures_tool.h"
#include "operation_tool.h"
#include "operation_view.h"
#include "setup_tool.h"
#include "setup_tree.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QVariantMap>

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

namespace ray::ui {

namespace {

QString trm(const char* text)
{
    return QCoreApplication::translate("ray::ui::TrimToolModel", text);
}

QString qs(const std::string& s)
{
    return QString::fromStdString(s);
}

// clang-format off
constexpr UiCommand kCamTrimCommands[] = {
    {"cam.trim.edit", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Edit Toolpath…"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "CAM"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Removes passes or regions from the toolpath of the operation selected in the CAM tree: pick them in the view"), "", CommandContext::Cam, "cam.operation.trim"},
    {"cam.trim.clear", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Clear Toolpath Edits"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "CAM"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Gives the operation selected in the CAM tree its whole toolpath back: the passes and regions removed from it are cut again"), "", CommandContext::Cam, ""},
};
// clang-format on

// The most moves of a pass the hover highlight draws (one draw each).
constexpr std::size_t kMaxHighlightMoves = 20000;
constexpr float kOverlayWidthPx = 2.5f;

} // namespace

std::span<const UiCommand> camTrimUiCommands()
{
    return kCamTrimCommands;
}

// ---------- construction ----------
TrimToolModel::TrimToolModel(SceneController* scene, SelectionModel* selection, Session* session, AppContext* context,
                             QObject* parent)
    : QObject(parent), scene_(scene), selection_(selection), session_(session), context_(context)
{
    if (selection_) {
        connect(selection_, &SelectionModel::pathPicked, this,
                [this](const render::PickHit& hit) { onPathPicked(hit); });
        connect(selection_, &SelectionModel::pathBoxPicked, this,
                [this](const std::vector<Vec3>& rays) { onPathBox(rays); });
        connect(selection_, &SelectionModel::highlightChanged, this, [this] { onHighlight(); });
        // The G-code viewer turns path picking off when it closes: on again while the mode is open.
        connect(selection_, &SelectionModel::filterChanged, this, [this] {
            if (active() && selection_ && !selection_->pathPicking())
                selection_->setPathPicking(true);
        });
    }
    if (context_) {
        connect(context_, &AppContext::workspaceChanged, this, [this] {
            if (active() && context_ && context_->workspace() != kCamWorkspace)
                cancel();
        });
    }
    if (session_) {
        connect(session_, &Session::documentChanged, this, [this] {
            if (active() && session_ && session_->documentId().toStdString() != docId_)
                cancel();
        });
    }
}

TrimToolModel::~TrimToolModel()
{
    if (commands_)
        commands_->setUiHandler(QStringLiteral("cam.trim."), {});
    removeOverlay();
}

TrimToolModel* TrimToolModel::create(QQmlEngine* qml, QJSEngine*)
{
    SceneController* scene = nullptr;
    SelectionModel* selection = nullptr;
    Session* session = nullptr;
    AppContext* context = nullptr;
    CommandCatalog* commands = nullptr;
    SetupTreeModel* tree = nullptr;
    ToolpathDisplay* display = nullptr;
    OperationToolModel* operation = nullptr;
    SetupToolModel* setup = nullptr;
    FixturesToolModel* fixtures = nullptr;
    UnitsObject* units = nullptr;
    if (qml != nullptr) {
        const QString uri = QStringLiteral("RayCad.Ui");
        scene = qml->singletonInstance<SceneController*>(uri, QStringLiteral("Scene"));
        selection = qml->singletonInstance<SelectionModel*>(uri, QStringLiteral("Selection"));
        session = qml->singletonInstance<Session*>(uri, QStringLiteral("Session"));
        context = qml->singletonInstance<AppContext*>(uri, QStringLiteral("AppContext"));
        commands = qml->singletonInstance<CommandCatalog*>(uri, QStringLiteral("Commands"));
        tree = qml->singletonInstance<SetupTreeModel*>(uri, QStringLiteral("CamTreeModel"));
        display = qml->singletonInstance<ToolpathDisplay*>(uri, QStringLiteral("CamToolpaths"));
        operation = qml->singletonInstance<OperationToolModel*>(uri, QStringLiteral("CamOperation"));
        setup = qml->singletonInstance<SetupToolModel*>(uri, QStringLiteral("CamSetup"));
        fixtures = qml->singletonInstance<FixturesToolModel*>(uri, QStringLiteral("CamFixtures"));
        units = qml->singletonInstance<UnitsObject*>(uri, QStringLiteral("Units"));
    }
    auto* model = new TrimToolModel(scene, selection, session, context);
    model->setCommands(commands);
    model->setPanels(tree, display, operation, setup, fixtures, units);
    return model; // owned by the engine
}

void TrimToolModel::setCommands(CommandCatalog* commands)
{
    commands_ = commands;
    if (!commands_)
        return;
    QPointer<TrimToolModel> self(this);
    commands_->setUiHandler(
        QStringLiteral("cam.trim."),
        CommandCatalog::UiHandler{[self](const QString& id) {
                                      return self ? self->commandReason(id) : trm("The trim mode is not available");
                                  },
                                  [self](const QString& id) { return self && self->runCommand(id); }});
}

void TrimToolModel::setPanels(SetupTreeModel* tree, ToolpathDisplay* display, OperationToolModel* operation,
                              SetupToolModel* setup, FixturesToolModel* fixtures, UnitsObject* units)
{
    tree_ = tree;
    display_ = display;
    operation_ = operation;
    setup_ = setup;
    fixtures_ = fixtures;
    units_ = units;
    if (tree_) {
        // The mode is the current operation's: another row made current ends it.
        connect(tree_, &SetupTreeModel::currentChanged, this, [this] {
            if (active() && tree_ && tree_->currentOperation() != op_)
                cancel();
        });
    }
    if (display_)
        connect(display_, &ToolpathDisplay::changed, this, [this] { displayChanged(); });
    // One CAM panel at a time.
    if (operation_) {
        connect(operation_, &OperationToolModel::activeChanged, this, [this] {
            if (active() && operation_ && operation_->active())
                cancel();
        });
    }
    if (setup_) {
        connect(setup_, &SetupToolModel::activeChanged, this, [this] {
            if (active() && setup_ && setup_->active())
                cancel();
        });
    }
    if (fixtures_) {
        connect(fixtures_, &FixturesToolModel::shownChanged, this, [this] {
            if (active() && fixtures_ && fixtures_->shown())
                cancel();
        });
    }
}

// ---------- the document ----------
api::IApp* TrimToolModel::app() const
{
    return context_ ? context_->app() : nullptr;
}

doc::Document* TrimToolModel::liveDoc() const
{
    api::IApp* a = app();
    api::OpenDocument* od = a ? a->active() : nullptr;
    return od != nullptr ? od->document.get() : nullptr;
}

const cam::Operation* TrimToolModel::liveOperation(const OperationId& id) const
{
    doc::Document* d = liveDoc();
    const doc::DocStatePtr state = d ? d->state() : nullptr;
    if (!state || !state->cam)
        return nullptr;
    const auto it = state->cam->operations.find(id);
    return it == state->cam->operations.end() ? nullptr : &it->second;
}

std::optional<OperationId> TrimToolModel::resolve(const QString& operationId) const
{
    if (!operationId.isEmpty())
        return OperationId{Uuid::fromString(operationId.toStdString())};
    return tree_ ? tree_->currentOperation() : std::nullopt;
}

QString TrimToolModel::refusal(const OperationId& id) const
{
    if (app() == nullptr || liveDoc() == nullptr)
        return trm("Open or import a part first");
    const cam::Operation* op = liveOperation(id);
    if (op == nullptr)
        return trm("Select an operation in the CAM tree first");
    if (op->type == "drill")
        return trm("A drilling operation's canned cycles are not trimmed: leave holes out of its picks instead");
    api::OpenDocument* od = app()->active();
    if (od != nullptr && od->readOnly)
        return trm("The document is read-only");
    return {};
}

// ---------- open, apply, cancel ----------
bool TrimToolModel::findShown()
{
    if (!display_ || !op_)
        return false;
    for (const ToolpathDisplay::Shown& s : display_->shown()) {
        if (s.op != *op_ || s.preview || s.part != 0 || !s.toolpath || !s.backplot || s.item == 0)
            continue;
        if (s.toolpath != path_ || s.item != item_) {
            path_ = s.toolpath;
            backplot_ = s.backplot;
            item_ = s.item;
            passes_ = api::cam_trim::passesOf(*path_);
            frame_ = api::cam_trim::modelFromWcs(*path_, *backplot_);
            hovered_.reset();
        }
        return true;
    }
    return false;
}

bool TrimToolModel::open(const QString& operationId)
{
    const std::optional<OperationId> id = resolve(operationId);
    if (!id) {
        setMessage(trm("Select an operation in the CAM tree first"));
        return false;
    }
    if (const QString why = refusal(*id); !why.isEmpty()) {
        setMessage(why);
        return false;
    }
    if ((operation_ && operation_->active()) || (setup_ && setup_->active())) {
        setMessage(trm("Close the operation or setup panel first"));
        return false;
    }
    if (active())
        close();
    if (fixtures_ && fixtures_->shown())
        fixtures_->close();
    op_ = id;
    path_.reset();
    backplot_.reset();
    item_ = 0;
    if (!findShown()) {
        op_.reset();
        setMessage(trm("Generate the operation's toolpath first: the view shows none to pick from"));
        return false;
    }
    const cam::Operation* op = liveOperation(*id);
    opName_ = op != nullptr ? qs(op->name) : QString();
    toolDiameter_ = 0;
    if (doc::Document* d = liveDoc(); d != nullptr && d->state() && d->state()->cam && op != nullptr) {
        const auto t = d->state()->cam->tools.find(op->tool.tool);
        if (t != d->state()->cam->tools.end())
            toolDiameter_ = t->second.item.diameter;
    }
    api::OpenDocument* od = app()->active();
    docId_ = od != nullptr ? od->id : std::string();
    entries_.clear();
    if (op != nullptr) {
        for (api::cam_trim::EditInfo& e : api::cam_trim::storedEdits(*op))
            entries_.push_back(Entry{std::move(e), false});
    }
    changed_ = false;
    removedStored_.clear();
    watchDocument();
    if (selection_) {
        savedFilter_ = static_cast<std::uint8_t>(selection_->filterMask() &
                                                 ~static_cast<std::uint8_t>(render::PickFilter::Toolpath));
        savedPathPicking_ = selection_->pathPicking();
        selection_->setFilterMask(0); // the toolpath alone (path picking adds it)
        selection_->setPathPicking(true);
        selection_->setPathBoxPicking(true);
    }
    setMessage(QString());
    emit activeChanged();
    emit editsChanged();
    updateOverlay();
    onHighlight(true);
    return true;
}

void TrimToolModel::close()
{
    if (!active())
        return;
    op_.reset();
    unwatchDocument();
    removedStored_.clear();
    if (selection_) {
        selection_->setPathBoxPicking(false);
        selection_->setToolHighlight({});
        selection_->setPathPicking(savedPathPicking_);
        selection_->setFilterMask(savedFilter_);
    }
    removeOverlay();
    path_.reset();
    backplot_.reset();
    item_ = 0;
    passes_.clear();
    frame_.reset();
    entries_.clear();
    changed_ = false;
    hovered_.reset();
    hoverText_.clear();
    emit activeChanged();
    emit editsChanged();
    emit hoverChanged();
}

void TrimToolModel::cancel()
{
    close();
}

bool TrimToolModel::apply()
{
    if (!active())
        return false;
    if (!changed_) {
        close();
        return true;
    }
    std::vector<std::string> edits;
    for (const Entry& e : entries_)
        edits.push_back(e.info.json);
    const OperationId op = *op_;
    const std::size_t added = static_cast<std::size_t>(
        std::count_if(entries_.begin(), entries_.end(), [](const Entry& e) { return e.pending; }));
    close();
    if (!runTrim(op, edits, trm("Trim toolpath")))
        return false;
    setMessage(added == 1  ? trm("1 edit applied: the toolpath is generated again with it")
               : added > 1 ? trm("%1 edits applied: the toolpath is generated again with them").arg(added)
                           : trm("The toolpath edits were changed: the toolpath is generated again"));
    return true;
}

bool TrimToolModel::clear(const QString& operationId)
{
    const std::optional<OperationId> id = resolve(operationId);
    if (!id) {
        setMessage(trm("Select an operation in the CAM tree first"));
        return false;
    }
    const cam::Operation* op = liveOperation(*id);
    if (op == nullptr || api::cam_trim::storedEdits(*op).empty()) {
        setMessage(trm("The operation's toolpath has no edits"));
        return false;
    }
    if (active() && op_ == id)
        close();
    if (!runTrim(*id, {}, trm("Clear toolpath edits")))
        return false;
    setMessage(trm("The toolpath edits were cleared: the whole toolpath is generated again"));
    return true;
}

bool TrimToolModel::runTrim(const OperationId& op, const std::vector<std::string>& edits, const QString& label)
{
    api::IApp* a = app();
    if (a == nullptr)
        return false;
    JobHandle<api::ActionResult> job =
        a->actions().invoke("cam.operation.trim", api::cam_trim::trimArgsJson(op, edits), api::Caller::User);
    if (!job.valid())
        return false;
    QPointer<TrimToolModel> self(this);
    job.then([self, op, label](Result<api::ActionResult> r) {
        if (!self)
            return;
        if (!r) {
            self->setMessage(trm("%1 failed: %2").arg(label, qs(r.error().message)));
            return;
        }
        // Generated again at once, so the view shows the trimmed toolpath.
        if (self->tree_) {
            const int row = self->tree_->rowOf(QString::fromStdString(op.value.toString()));
            if (row >= 0)
                self->tree_->generate(row);
        }
    });
    return true;
}

void TrimToolModel::watchDocument()
{
    unwatchDocument();
    watched_ = liveDoc();
    if (watched_ == nullptr)
        return;
    const std::uint64_t generation = ++watchGeneration_;
    QPointer<TrimToolModel> self(this);
    // Every change of the state (an edit, undo, redo) and every published build, on the UI thread.
    docListener_ = watched_->subscribe([self, generation](doc::DocStatePtr, doc::BuildResultPtr) {
        if (self && self->watchGeneration_ == generation)
            self->refreshFromDocument();
    });
}

void TrimToolModel::unwatchDocument()
{
    ++watchGeneration_;
    // Only while that document is still open (one closed a moment ago is destroyed already).
    api::IApp* a = app();
    api::OpenDocument* od = a != nullptr ? a->findDocument(docId_) : nullptr;
    if (watched_ != nullptr && docListener_ != 0 && od != nullptr && od->document.get() == watched_)
        watched_->unsubscribe(docListener_);
    watched_ = nullptr;
    docListener_ = 0;
}

void TrimToolModel::refreshFromDocument()
{
    if (!active())
        return;
    const cam::Operation* op = liveOperation(*op_);
    if (op == nullptr) {
        cancel(); // the operation is gone (an undo of its adding, a removal)
        return;
    }
    std::vector<Entry> next;
    std::vector<std::string> removed = removedStored_; // dropped here: still dropped (an undo and a redo bring it back)
    for (api::cam_trim::EditInfo& e : api::cam_trim::storedEdits(*op)) {
        if (const auto it = std::find(removed.begin(), removed.end(), e.json); it != removed.end()) {
            removed.erase(it);
            continue;
        }
        next.push_back(Entry{std::move(e), false});
    }
    for (const Entry& e : entries_) {
        if (e.pending)
            next.push_back(e);
    }
    if (const QString name = qs(op->name); name != opName_) {
        opName_ = name;
        emit activeChanged();
    }
    const bool same =
        std::equal(next.begin(), next.end(), entries_.begin(), entries_.end(),
                   [](const Entry& a, const Entry& b) { return a.pending == b.pending && a.info.json == b.info.json; });
    if (same)
        return;
    entries_ = std::move(next);
    emit editsChanged();
    updateOverlay();
    onHighlight(true);
}

void TrimToolModel::setMessage(const QString& message)
{
    if (message == message_)
        return;
    message_ = message;
    emit messageChanged();
}

// ---------- the edits ----------
QVariantList TrimToolModel::edits() const
{
    QVariantList out;
    for (const Entry& e : entries_) {
        QVariantMap row;
        QString text;
        if (e.info.region) {
            text = trm("Region of %1 corners").arg(e.info.polygon.size());
        } else {
            text = trm("Pass through %1").arg(pointText(e.info.at));
        }
        row.insert(QStringLiteral("text"), text);
        row.insert(QStringLiteral("pending"), e.pending);
        row.insert(QStringLiteral("region"), e.info.region);
        out.push_back(row);
    }
    return out;
}

QString TrimToolModel::pointText(Vec3 at) const
{
    if (units_)
        return units_->formatPoint(at.x, at.y, at.z);
    return QStringLiteral("%1, %2, %3 mm").arg(at.x, 0, 'f', 3).arg(at.y, 0, 'f', 3).arg(at.z, 0, 'f', 3);
}

std::vector<std::size_t> TrimToolModel::markedPasses() const
{
    std::set<std::size_t> out;
    if (!path_)
        return {};
    for (const Entry& e : entries_) {
        if (!e.pending || e.info.region)
            continue;
        if (auto k = api::cam_trim::matchPass(*path_, e.info.at, toolDiameter_))
            out.insert(*k);
    }
    return std::vector<std::size_t>(out.begin(), out.end());
}

bool TrimToolModel::togglePassAt(std::uint32_t move)
{
    if (!active() || !path_)
        return false;
    const std::optional<std::size_t> k = api::cam_trim::passOfMove(passes_, move);
    if (!k)
        return false;
    // Marked already: unmarked.
    for (auto it = entries_.begin(); it != entries_.end(); ++it) {
        if (!it->pending || it->info.region)
            continue;
        if (api::cam_trim::matchPass(*path_, it->info.at, toolDiameter_) == k) {
            entries_.erase(it);
            changed_ = true;
            emit editsChanged();
            updateOverlay();
            onHighlight(true);
            return true;
        }
    }
    const std::string json = api::cam_trim::passEditJson(*path_, *k, move);
    auto info = api::cam_trim::editInfo(json);
    if (!info)
        return false;
    entries_.push_back(Entry{std::move(*info), true});
    changed_ = true;
    emit editsChanged();
    updateOverlay();
    onHighlight(true);
    return true;
}

bool TrimToolModel::addRegion(const std::vector<Vec2>& polygon)
{
    if (!active() || polygon.size() < 3)
        return false;
    auto info = api::cam_trim::editInfo(api::cam_trim::regionEditJson(polygon));
    if (!info) {
        setMessage(trm("That region cannot be used: draw it over the part"));
        return false;
    }
    entries_.push_back(Entry{std::move(*info), true});
    changed_ = true;
    setMessage(QString());
    emit editsChanged();
    updateOverlay();
    return true;
}

void TrimToolModel::remove(int index)
{
    if (index < 0 || index >= static_cast<int>(entries_.size()))
        return;
    if (!entries_[static_cast<std::size_t>(index)].pending)
        removedStored_.push_back(entries_[static_cast<std::size_t>(index)].info.json);
    entries_.erase(entries_.begin() + index);
    changed_ = true;
    emit editsChanged();
    updateOverlay();
    onHighlight(true);
}

// ---------- the view's picks ----------
void TrimToolModel::onPathPicked(const render::PickHit& hit)
{
    if (!active() || hit.item != item_)
        return;
    if (selection_)
        selection_->setPathHighlight(std::nullopt); // the pass's own marks show it
    if (!togglePassAt(hit.moveIndex))
        setMessage(trm("That is a link or a retract, not a cut: pick a cutting move of the pass"));
    else
        setMessage(QString());
}

void TrimToolModel::onPathBox(const std::vector<Vec3>& rays)
{
    if (!active() || rays.size() != 8 || !path_)
        return;
    if (!frame_) {
        setMessage(trm("The toolpath's frame is not known yet: try again"));
        return;
    }
    const double top = planeZ();
    std::vector<Vec2> polygon;
    for (std::size_t k = 0; k < 4; ++k) {
        const Vec3 o = api::cam_trim::applyInverse(*frame_, rays[2 * k]);
        const Vec3 tip = api::cam_trim::applyInverse(*frame_, Vec3{rays[2 * k].x + rays[2 * k + 1].x,
                                                                   rays[2 * k].y + rays[2 * k + 1].y,
                                                                   rays[2 * k].z + rays[2 * k + 1].z});
        const Vec3 d{tip.x - o.x, tip.y - o.y, tip.z - o.z};
        if (std::abs(d.z) < 1e-6) {
            setMessage(trm("Drag the region in a view that looks onto the toolpath from above"));
            return;
        }
        const double t = (top - o.z) / d.z;
        if (t < 0) {
            setMessage(trm("Drag the region in a view that looks onto the toolpath from above"));
            return;
        }
        polygon.push_back(Vec2{o.x + t * d.x, o.y + t * d.y});
    }
    addRegion(polygon);
}

double TrimToolModel::planeZ() const
{
    // Above everything the toolpath reaches (its start and every move): a region's outline drawn there is never
    // hidden under the part, and lies on screen under the box the user drew whatever the view.
    double top = path_ ? toMm(path_->startZ) : 0.0;
    if (path_)
        for (const cam::Move& m : path_->moves)
            top = std::max(top, toMm(m.z));
    return top;
}

void TrimToolModel::onHighlight(bool force)
{
    if (!active() || inHighlight_ || !selection_)
        return;
    const std::optional<render::PickHit> hover = selection_->hover();
    std::optional<std::size_t> pass;
    if (hover && hover->item == item_)
        pass = api::cam_trim::passOfMove(passes_, hover->moveIndex);
    if (!force && pass == hovered_ && !hoverText_.isEmpty() == hovered_.has_value())
        return;
    hovered_ = pass;
    if (hovered_) {
        const std::vector<std::size_t> marked = markedPasses();
        const bool isMarked = std::find(marked.begin(), marked.end(), *hovered_) != marked.end();
        const api::cam_trim::Pass& p = passes_[*hovered_];
        hoverText_ = (isMarked ? trm("Pass %1 of %2 (%3 moves): marked, click to keep it")
                               : trm("Pass %1 of %2 (%3 moves): click to remove it"))
                         .arg(*hovered_ + 1)
                         .arg(passes_.size())
                         .arg(p.last - p.first + 1);
    } else {
        hoverText_.clear();
    }
    updateHighlight();
    emit hoverChanged();
}

void TrimToolModel::updateHighlight()
{
    if (!selection_)
        return;
    std::vector<render::PickHit> hits;
    if (active() && hovered_ && *hovered_ < passes_.size()) {
        const api::cam_trim::Pass& p = passes_[*hovered_];
        for (std::uint32_t m = p.first; m <= p.last && hits.size() < kMaxHighlightMoves; ++m)
            hits.push_back(render::PickHit{item_, kernel::SubKind::Edge, m, Vec3{}, m});
    }
    inHighlight_ = true;
    selection_->setToolHighlight(std::move(hits));
    inHighlight_ = false;
}

// ---------- the marks drawn in the view ----------
void TrimToolModel::removeOverlay()
{
    render::IRenderViewport* viewport = scene_ ? scene_->viewport() : nullptr;
    if (viewport != nullptr && viewport == overlayViewport_) {
        for (render::ItemId id : overlay_)
            viewport->remove(id);
    }
    overlay_.clear();
    overlayViewport_ = nullptr;
}

void TrimToolModel::updateOverlay()
{
    removeOverlay();
    render::IRenderViewport* viewport = scene_ ? scene_->viewport() : nullptr;
    if (!active() || viewport == nullptr || !backplot_ || !path_)
        return;
    std::vector<Vec3> segments;
    // The passes marked: their backplot segments.
    const auto& v = backplot_->lineVertices;
    const auto& first = backplot_->moveFirstVertex;
    for (const std::size_t k : markedPasses()) {
        const api::cam_trim::Pass& p = passes_[k];
        if (p.last + 1 >= first.size())
            continue;
        const std::uint32_t a = std::max<std::uint32_t>(first[p.first], 1) - 1;
        const std::uint32_t b = std::min<std::uint32_t>(first[p.last + 1], static_cast<std::uint32_t>(v.size()));
        for (std::uint32_t s = a; s + 1 < b; ++s) {
            segments.push_back(Vec3{v[s].x, v[s].y, v[s].z});
            segments.push_back(Vec3{v[s + 1].x, v[s + 1].y, v[s + 1].z});
        }
    }
    // The regions: their outlines in the plane the box was projected on (so they lie under the box drawn).
    if (frame_) {
        const double top = planeZ();
        for (const Entry& e : entries_) {
            if (!e.info.region)
                continue;
            const std::size_t n = e.info.polygon.size();
            for (std::size_t i = 0; i < n; ++i) {
                const Vec2 p = e.info.polygon[i], q = e.info.polygon[(i + 1) % n];
                segments.push_back(api::cam_trim::apply(*frame_, Vec3{p.x, p.y, top}));
                segments.push_back(api::cam_trim::apply(*frame_, Vec3{q.x, q.y, top}));
            }
        }
    }
    if (segments.empty())
        return;
    const render::ItemId id = viewport->addLines(segments, render::Token::Error, kOverlayWidthPx, true);
    if (id != 0) {
        viewport->setPickMode(id, render::PickMode::Never); // picks go through to the toolpath under it
        overlay_.push_back(id);
        overlayViewport_ = viewport;
    }
}

void TrimToolModel::displayChanged()
{
    if (!active())
        return;
    const auto before = path_;
    if (!findShown()) {
        // The view no longer shows it (another document, the row's setup collapsed): the mode ends.
        cancel();
        return;
    }
    if (path_ != before) {
        updateOverlay();
        onHighlight(true);
    }
}

// ---------- commands ----------
QString TrimToolModel::commandReason(const QString& id) const
{
    if (context_ && context_->workspace() != kCamWorkspace)
        return trm("Open the CAM workspace first");
    const std::optional<OperationId> op = resolve(QString());
    if (!op)
        return trm("Select an operation in the CAM tree first");
    if (const QString why = refusal(*op); !why.isEmpty())
        return why;
    if (id == QLatin1String("cam.trim.clear")) {
        const cam::Operation* o = liveOperation(*op);
        if (o == nullptr || api::cam_trim::storedEdits(*o).empty())
            return trm("The operation's toolpath has no edits");
    }
    return {};
}

bool TrimToolModel::runCommand(const QString& id)
{
    if (id == QLatin1String("cam.trim.edit"))
        return open();
    if (id == QLatin1String("cam.trim.clear"))
        return clear();
    return false;
}

} // namespace ray::ui
