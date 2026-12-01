// The `Scene` QML singleton (task T-020): the set of bodies the viewport shows, their display meshes, and the
// model tree.
//
// ONE entry point feeds it: setBodies(). The session (session.h, T-019) feeds it from the active document through
// syncFromDocument(), which turns a build result into the body list (api::viewer::bodiesFromDocument) and also
// lists the features in the tree.
//
// Meshing never runs on the UI thread. Each new body set is meshed coarse first (0.2 mm / 20 degrees, PLAN.md 9)
// on the job system and shown as soon as that finishes, then refined in the background to the tier preset's
// tolerance. Both steps show in the status bar's job slot (AppContext::setJob) and Esc / Cancel stops them; a
// cancelled or superseded mesh job is abandoned (its result is dropped when it arrives, PLAN.md 7).
//
// A new body set keeps the meshes and viewport items of the bodies it shares with the one shown: same body id and the
// same kernel::Shape object. The rebuilder hands a body no edited feature touched back as the shape object it cached
// (a cache hit), so after a document edit only the bodies whose geometry was rebuilt are tessellated and uploaded
// again. A body rebuilt to the same geometry is a new shape object and is meshed again (hashing every shape to find
// out would cost about as much as meshing it).
#pragma once

#include "app_context.h"
#include "scene_jobs.h"

#include <ray_api/viewer.h>
#include <ray_render/viewport.h>

#include <QtCore/QAbstractListModel>
#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QString>
#include <QtQml/QQmlEngine>

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace ray::ui {

class AppContext;
class BodyOverlay;
class SceneController;

// An immutable view of the current bodies, shared with jobs (selection references, the properties read-out).
struct SceneSnapshot {
    std::uint64_t generation = 0;
    std::vector<api::viewer::Body> bodies;
    std::shared_ptr<const api::viewer::SelectionResolver> resolver;
};

// One mesh job's result: the body slots it meshed and their meshes, in step (a null mesh is a body that failed).
struct SceneMeshBatch {
    std::vector<std::size_t> indices; // into the scene's bodies
    std::vector<std::shared_ptr<const kernel::Mesh>> meshes;
};

// The model tree's rows: section headers, features (when a document is attached) and bodies, flattened.
class SceneTreeModel : public QAbstractListModel {
    Q_OBJECT
public:
    enum Role {
        KindRole = Qt::UserRole + 1, // "header", "feature" or "body"
        NameRole,
        DepthRole,
        ExpandableRole,
        ExpandedRole,
        VisibleRole,  // bodies: shown in the viewport
        SelectedRole, // bodies: the selection holds the body or one of its elements
        BodyIndexRole,
        FeatureIndexRole,
        DetailRole, // secondary text: feature type and status, body face count
        SectionRole,
    };
    explicit SceneTreeModel(SceneController* scene);

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    Q_INVOKABLE void toggleSection(const QString& section);
    Q_INVOKABLE int rowOfBody(int bodyIndex) const; // -1 if collapsed or unknown

    void rebuild();
    void refreshBodies(); // visibility and selection changed: same rows

private:
    struct Row {
        QString kind, section;
        int body = -1, feature = -1;
    };
    SceneController* scene_;
    std::vector<Row> rows_;
    bool featuresExpanded_ = true;
    bool bodiesExpanded_ = true;
};

class SceneController : public QObject {
    Q_OBJECT
    QML_NAMED_ELEMENT(Scene)
    QML_SINGLETON

    Q_PROPERTY(int bodyCount READ bodyCount NOTIFY bodiesChanged)
    Q_PROPERTY(QString sourceName READ sourceName NOTIFY bodiesChanged)
    Q_PROPERTY(bool hasDocument READ hasDocument NOTIFY bodiesChanged)
    Q_PROPERTY(QAbstractItemModel* tree READ tree CONSTANT)
    // A coarse mesh job runs (nothing of the current bodies is shown yet).
    Q_PROPERTY(bool meshing READ meshing NOTIFY stateChanged)
    // The background refinement to the tier tolerance runs.
    Q_PROPERTY(bool refining READ refining NOTIFY stateChanged)
    // Every body of the current set has a display mesh (coarse or fine).
    Q_PROPERTY(bool ready READ ready NOTIFY stateChanged)
    Q_PROPERTY(QString tierName READ tierName NOTIFY presetChanged)

public:
    struct Feature {
        QString name, type;
        bool suppressed = false;
        QString status;
    };

    // `jobs` returns the job system to use; `context` gets the job slot. Both outlive this object.
    SceneController(JobsProvider jobs, AppContext* context, QObject* parent = nullptr);
    ~SceneController() override;

    static SceneController* create(QQmlEngine* qml, QJSEngine* js);
    static void provideFor(QQmlEngine* engine, SceneController* scene);

    // ---- the one entry point ----
    // Replaces everything shown. `sourceName` is a label for the tree and the status bar ("part.step").
    void setBodies(std::vector<api::viewer::Body> bodies, const QString& sourceName = {});
    // Adapter for T-017/T-019: the bodies of the document's latest build, plus its features for the tree.
    void syncFromDocument(const doc::DocStatePtr& state, const doc::BuildResultPtr& build);
    Q_INVOKABLE void clear();

    // ---- the viewport ----
    // The scene pushes its meshes into the attached viewport (one at a time; the viewport item attaches itself).
    void attachViewport(render::IRenderViewport* viewport);
    void detachViewport(render::IRenderViewport* viewport);
    render::IRenderViewport* viewport() const { return viewport_; }
    // Display tier: fed to the viewport and used as the refinement tolerance. Detected on first use.
    render::TierPreset preset() const { return preset_; }
    void setPreset(const render::TierPreset& preset);
    QString tierName() const;

    // ---- queries ----
    int bodyCount() const { return static_cast<int>(slots_.size()); }
    QString sourceName() const { return sourceName_; }
    bool hasDocument() const { return !features_.empty() || hasDocument_; }
    QAbstractItemModel* tree() const { return tree_; }
    bool meshing() const { return coarse_.valid(); }
    bool refining() const { return fine_.valid(); }
    bool ready() const;
    const api::viewer::Body* body(int index) const;
    QString bodyName(int index) const;
    bool bodyVisible(int index) const;
    Q_INVOKABLE void setBodyVisible(int index, bool visible);
    int bodyIndexForItem(render::ItemId item) const; // -1 if unknown
    render::ItemId itemForBody(int index) const;     // 0 if not shown
    std::shared_ptr<const kernel::Mesh> meshOf(int index) const;
    bool meshIsFine(int index) const;
    const std::vector<Feature>& features() const { return features_; }
    std::shared_ptr<const SceneSnapshot> snapshot() const { return snapshot_; }
    IJobSystem* jobs() const { return jobs_ ? jobs_() : nullptr; }
    AppContext* context() const { return context_; }

    // Bounds of the given selection hits in world coordinates (from the display meshes); nullopt if none.
    std::optional<Box3> boundsOf(std::span<const render::PickHit> hits) const;

    // The one preview slot (model/preview.h): bodies shown in place of the scene's own, such as a feature tool's
    // live preview. Its items never answer picks; the scene bodies it hides still do.
    BodyOverlay& preview() const { return *preview_; }

    // Cancels the running mesh jobs (the job slot's Cancel and Esc). `quiet`: no status message.
    void cancelJobs(bool quiet = false);
    // While held, a new body set is not framed (firstMeshesShown) and does not count as the framed set: a tool shows a
    // passing set (Session::showModel) and the view stays where it is, also when the old set comes back.
    void setFramingHeld(bool held) { framingHeld_ = held; }
    // B10: the open document the scene shows (Session sets it). documentKeyChanged(previous, next) is emitted before
    // the scene is cleared for the next one, so the viewport and the selection keep what they had for the previous
    // document and give it back when it is shown again.
    void setDocumentKey(const QString& key)
    {
        if (key == documentKey_)
            return;
        const QString previous = documentKey_;
        documentKey_ = key;
        emit documentKeyChanged(previous, key);
    }
    QString documentKey() const
    {
        return documentKey_;
    } // The selection tells the tree which bodies hold selected elements.
    void setSelectedBodies(std::vector<int> bodies);
    bool bodySelected(int index) const;

    // Bodies tessellated by this scene's mesh jobs so far, coarse and fine passes counted separately (tests and
    // diagnostics: a document edit re-meshes only the bodies whose shape changed).
    std::uint64_t bodiesMeshed() const { return meshed_->load(); }

signals:
    void documentKeyChanged(const QString& previous, const QString& next);
    void bodiesChanged(); // a new body set (the selection clears itself)
    void bodyVisibilityChanged(int index);
    void stateChanged();
    void presetChanged();
    void firstMeshesShown(); // a new body set became visible: the viewport fits it (not for the same bodies again)

private:
    struct Slot {
        std::shared_ptr<const kernel::Mesh> mesh;
        bool fine = false;
        render::ItemId item = 0;
        bool visible = true;
    };
    // Shared, so JobHandle hands the result over without copying the meshes.
    using Meshes = std::shared_ptr<const SceneMeshBatch>;

    void startCoarse();
    void startFine();
    void ensurePreset();
    void showMeshes(const Meshes& meshes, bool fine);
    void frameIfNew(); // the first meshes of a new body set are up: fit the view if the set differs (T-092)
    void pushToViewport(int index);
    void updateJobSlot();
    void setFeatures(std::vector<Feature> features);

    JobsProvider jobs_;
    QPointer<AppContext> context_;
    render::IRenderViewport* viewport_ = nullptr;
    std::vector<Slot> slots_;          // parallel to snapshot_->bodies
    std::vector<int> selectedBodies_;  // sorted
    std::vector<BodyId> framedBodies_; // the body set the view last framed (sorted ids), T-092
    QString documentKey_;
    std::vector<Feature> features_;
    bool hasDocument_ = false;
    QString sourceName_;
    std::shared_ptr<const SceneSnapshot> snapshot_;
    std::uint64_t generation_ = 0;
    std::uint64_t jobSerial_ = 0, coarseSerial_ = 0, fineSerial_ = 0, presetSerial_ = 0;
    JobHandle<Meshes> coarse_;
    JobHandle<Meshes> fine_;
    QString jobTitle_;
    double jobProgress_ = -1;
    render::TierPreset preset_;
    bool presetKnown_ = false;
    bool presetPending_ = false;
    bool fineWanted_ = false;
    bool framePending_ = false; // set by setBodies, cleared once its bodies are shown
    std::shared_ptr<std::atomic<std::uint64_t>> meshed_ = std::make_shared<std::atomic<std::uint64_t>>(0);
    bool framingHeld_ = false;
    SceneTreeModel* tree_ = nullptr;
    std::unique_ptr<BodyOverlay> preview_;
};

} // namespace ray::ui
