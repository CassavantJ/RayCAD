// The `NcProgram` QML singleton (feature gap 9): open, backplot and edit an NC program written outside RayCAD
// (qml/cam/NcProgramView.qml). Needs no document and no CAM setup; works in every workspace.
//
//   Open       "Open NC Program..." (nc.open, File menu and the palette): any file, read as text. Its encoding (UTF-8,
//              UTF-8 with a byte order mark, else Latin-1) and line endings (CRLF, LF or CR) are kept and written back
//              by Save and Save As exactly as the text is edited (a file with mixed endings is written with the most
//              common one, and the viewer says so).
//   Read       the product's G-code reader (src/gcode, ray_gcode/reader.h) through api::nc_program on the job system,
//              never on the UI thread: at open, and 400 ms after the last edit (a newer read cancels an older one).
//   Backplot   the reading's backplot (sim::buildBackplot) in the view (IViewport::addBackplot, drawn by move type),
//              framed on open. Linked both ways: the editor's current line highlights its first move
//              (SelectionModel::setPathHighlight); a move clicked in the view (path picking, on while the viewer is
//              open) makes its line current (lineRequested). The timeline scrubs the program: moves up to the current
//              one are drawn (setBackplotRange), a marker stands at its end, its line is shown; Play steps through it.
//   Summary    the travel in X, Y and Z, the tools, work offsets, an estimated time from the feeds (rapids at an
//   assumed
//              rate, said so), and every issue of the reading by line (errors, warnings, notes; the lines RayCAD did
//              not understand are counted apart).
// The viewer says plainly that the backplot is RayCAD's reading of the program, not a guarantee of what a control
// will do. No material-removal simulation in this first cut.
#pragma once

#include <ray/api.h>
#include <ray/render.h>
#include <ray_api/nc_program.h>

#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QString>
#include <QtCore/QTimer>
#include <QtCore/QUrl>
#include <QtCore/QVariantList>
#include <QtQml/QQmlEngine>
#include <QtQuick/QQuickTextDocument>

#include <memory>
#include <optional>
#include <vector>

namespace ray::render {
class IRenderViewport;
}

namespace ray::ui {

class AppContext;
class CommandCatalog;
class SceneController;
class SelectionModel;
class ViewportItem;

class NcProgramModel : public QObject {
    Q_OBJECT
    QML_NAMED_ELEMENT(NcProgram)
    QML_SINGLETON

    Q_PROPERTY(bool open READ isOpen NOTIFY openChanged)
    Q_PROPERTY(QString fileName READ fileName NOTIFY fileChanged)
    Q_PROPERTY(QString path READ path NOTIFY fileChanged)
    Q_PROPERTY(QString formatText READ formatText NOTIFY fileChanged) // "UTF-8, CRLF"
    Q_PROPERTY(bool modified READ modified NOTIFY modifiedChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY readingChanged)
    Q_PROPERTY(bool hasReading READ hasReading NOTIFY readingChanged)
    Q_PROPERTY(QVariantList summary READ summary NOTIFY readingChanged) // [{label, value}]
    Q_PROPERTY(QVariantList issues READ issues NOTIFY readingChanged)   // [{line (1-based), severity, text}]
    Q_PROPERTY(int errorCount READ errorCount NOTIFY readingChanged)
    Q_PROPERTY(int warningCount READ warningCount NOTIFY readingChanged)
    Q_PROPERTY(int unrecognisedCount READ unrecognisedCount NOTIFY readingChanged)
    Q_PROPERTY(int moveCount READ moveCount NOTIFY readingChanged)
    Q_PROPERTY(QString message READ message NOTIFY messageChanged) // the last open or save problem, "" none
    // The editor's current line (0-based, -1 none) and what it says about it (its move, its issues).
    Q_PROPERTY(int currentLine READ currentLine NOTIFY currentChanged)
    Q_PROPERTY(QString lineInfo READ lineInfo NOTIFY currentChanged)
    // The timeline: -1 shows the whole program; else moves 0..currentMove are drawn and the marker is at its end.
    Q_PROPERTY(int currentMove READ currentMove NOTIFY timelineChanged)
    Q_PROPERTY(bool playing READ playing NOTIFY timelineChanged)
    // Reading options (each change reads again).
    Q_PROPERTY(int dialect READ dialect WRITE setDialect NOTIFY optionsChanged) // 0 Fanuc/Mazak/ISO, 1 Haas
    Q_PROPERTY(bool defaultInch READ defaultInch WRITE setDefaultInch NOTIFY optionsChanged)
    Q_PROPERTY(bool blockDelete READ blockDelete WRITE setBlockDelete NOTIFY optionsChanged)
    Q_PROPERTY(bool leastIncrement READ leastIncrement WRITE setLeastIncrement NOTIFY optionsChanged)
    Q_PROPERTY(QObject* view READ view WRITE setView NOTIFY viewChanged)
    // Whether the text is in the editor (editable). A file over kEditLimitBytes opens read-only in a line list instead
    // (`lines`): the Qt Quick text editor lays out the whole text on the UI thread (measured: about 6 s for 5 MB), and
    // the list shows any length at once. editLarge() puts it into the editor anyway, at that cost, when asked.
    Q_PROPERTY(bool editable READ editable NOTIFY editableChanged)
    Q_PROPERTY(QObject* lines READ lines CONSTANT)
    Q_PROPERTY(int lineCount READ lineCount NOTIFY fileChanged)

public:
    NcProgramModel(SceneController* scene, SelectionModel* selection, AppContext* context, QObject* parent = nullptr);
    ~NcProgramModel() override;
    static NcProgramModel* create(QQmlEngine* qml, QJSEngine* js);
    void setCommands(CommandCatalog* commands);

    bool isOpen() const { return open_; }
    QString fileName() const;
    QString path() const { return path_; }
    QString formatText() const;
    bool modified() const { return modified_; }
    bool busy() const { return job_.valid() && !job_.done(); }
    bool hasReading() const { return reading_ != nullptr; }
    QVariantList summary() const;
    QVariantList issues() const;
    int errorCount() const;
    int warningCount() const;
    int unrecognisedCount() const;
    int moveCount() const;
    QString message() const { return message_; }
    int currentLine() const { return currentLine_; }
    QString lineInfo() const;
    int currentMove() const { return currentMove_; }
    bool playing() const { return playTimer_.isActive(); }
    int dialect() const { return dialect_; }
    void setDialect(int d);
    bool defaultInch() const { return defaultInch_; }
    void setDefaultInch(bool on);
    bool blockDelete() const { return blockDelete_; }
    void setBlockDelete(bool on);
    bool leastIncrement() const { return leastIncrement_; }
    void setLeastIncrement(bool on);
    QObject* view() const;
    void setView(QObject* view);
    bool editable() const { return editable_; }
    QObject* lines() const;
    int lineCount() const { return static_cast<int>(lineStarts_.size()); }
    static constexpr qsizetype kEditLimitBytes = 512 * 1024;

    // ---- QML ----
    Q_INVOKABLE void chooseFile(); // asks the view for the open dialog (fileDialogRequested)
    Q_INVOKABLE bool openFile(const QVariant& pathOrUrl);
    Q_INVOKABLE void textEdited(const QString& text); // the editor's text after a change
    // The editor's document after a change, as textEdited with its raw text: every character kept (TextEdit.text turns
    // a no-break space into a space), paragraph separators as line feeds.
    Q_INVOKABLE void documentEdited(QQuickTextDocument* document);
    Q_INVOKABLE bool save();
    Q_INVOKABLE void chooseSaveAs(); // asks for the save dialog (saveDialogRequested)
    Q_INVOKABLE bool saveAs(const QVariant& pathOrUrl);
    Q_INVOKABLE void close();                       // closes without asking (the view asks first when modified)
    Q_INVOKABLE void selectLine(int line);          // the editor's current line changed
    Q_INVOKABLE int positionOfLine(int line) const; // the text position where `line` starts (0-based), -1 none
    Q_INVOKABLE void setCurrentMove(int move);      // the timeline; -1 shows the whole program
    Q_INVOKABLE void stepMove(int delta);
    Q_INVOKABLE void togglePlay();
    Q_INVOKABLE void frame(); // frames the backplot in the view
    // The text the editor shows after textLoaded: the file as opened when editable, else nothing (the list shows it).
    Q_INVOKABLE QString editorText() const { return editable_ ? text_ : QString(); }
    Q_INVOKABLE void editLarge(); // a large file into the editor after all
    QString lineText(int line) const;

    // ---- C++ (tests) ----
    const api::nc_program::Reading* reading() const { return reading_.get(); }
    QString text() const { return text_; }
    std::optional<render::ItemId> backplotItem() const;

signals:
    void openChanged();
    void fileChanged();
    void modifiedChanged();
    void readingChanged();
    void messageChanged();
    void currentChanged();
    void timelineChanged();
    void optionsChanged();
    void viewChanged();
    void editableChanged();
    // An opened file is ready: the editor takes editorText() (empty for a large file, which the line list shows).
    void textLoaded();
    // The editor should make `line` current and bring it into sight (a move was picked or the timeline moved).
    void lineRequested(int line);
    void fileDialogRequested(const QUrl& folder);
    void saveDialogRequested(const QUrl& folder, const QString& name);

private:
    enum class Encoding { Utf8, Utf8Bom, Latin1 };
    enum class Ending { Lf, CrLf, Cr };
    gcode::ReadOptions options() const;
    void scheduleRead(int delayMs);
    void startRead();
    void setReading(std::shared_ptr<const api::nc_program::Reading> reading);
    void showBackplot();
    void removeItems();
    void applyHighlight();
    void onPathPicked(const render::PickHit& hit);
    void setMessage(const QString& text);
    void setModified(bool on);
    void fillEditor();
    void computeLineStarts();
    bool writeTo(const QString& path);
    render::IRenderViewport* viewport() const;
    QString commandReason(const QString& id) const;
    bool runCommand(const QString& id);

    QPointer<SceneController> scene_;
    QPointer<SelectionModel> selection_;
    QPointer<AppContext> context_;
    QPointer<CommandCatalog> commands_;
    QPointer<ViewportItem> view_;
    bool open_ = false;
    QString path_;
    QString text_;      // as edited, line endings \n
    QString savedText_; // as last opened or saved
    Encoding encoding_ = Encoding::Utf8;
    Ending ending_ = Ending::Lf;
    bool mixedEndings_ = false;
    bool modified_ = false;
    QString message_;
    std::shared_ptr<const api::nc_program::Reading> reading_;
    std::vector<int> lineStarts_; // of text_ (as opened, and after each read)
    JobHandle<std::shared_ptr<const api::nc_program::Reading>> job_;
    std::uint64_t serial_ = 0;
    QTimer readTimer_;
    QTimer playTimer_;
    bool frameOnRead_ = false;
    int currentLine_ = -1;
    int currentMove_ = -1;
    int dialect_ = 0;
    bool defaultInch_ = true;
    bool blockDelete_ = false;
    bool leastIncrement_ = false;
    render::IRenderViewport* itemsViewport_ = nullptr;
    render::ItemId item_ = 0;
    render::ItemId marker_ = 0;
    bool editable_ = true;
    class Lines;
    Lines* lines_ = nullptr; // a child QObject
};

} // namespace ray::ui
