#include "nc_program.h"

#include "../app_context.h"
#include "../palette_commands.h"
#include "../scene_controller.h"
#include "../selection_model.h"
#include "../ui_commands.h"
#include "../viewport_item.h"

#include <ray_render/viewport.h>

#include <QtCore/QAbstractListModel>
#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QSaveFile>
#include <QtCore/QStringDecoder>
#include <QtGui/QTextDocument>

#include <algorithm>
#include <cmath>
#include <map>

namespace ray::ui {

namespace {

// clang-format off
constexpr UiCommand kNcCommands[] = {
    {"nc.open", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Open NC Program..."),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "File"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Opens a G-code program from any file to read, backplot and edit it, without a document or CAM setup"), "", CommandContext::Global, ""},
};
// clang-format on

constexpr qint64 kMaxFileBytes = 64ll * 1024 * 1024;

QString trn(const char* text)
{
    return QCoreApplication::translate("ray::ui::NcProgram", text);
}

QString localPath(const QVariant& pathOrUrl)
{
    if (pathOrUrl.canConvert<QUrl>() && pathOrUrl.typeId() == QMetaType::QUrl)
        return pathOrUrl.toUrl().toLocalFile();
    QString s = pathOrUrl.toString();
    if (s.startsWith(QStringLiteral("file:")))
        s = QUrl(s).toLocalFile();
    return s;
}

QString number(double v, int decimals)
{
    return QString::number(v, 'f', decimals);
}

QString duration(double seconds)
{
    const auto total = static_cast<long long>(std::llround(std::max(0.0, seconds)));
    const long long h = total / 3600, m = (total / 60) % 60, s = total % 60;
    if (h > 0)
        return trn("%1 h %2 min").arg(h).arg(m, 2, 10, QLatin1Char('0'));
    if (m > 0)
        return trn("%1 min %2 s").arg(m).arg(s, 2, 10, QLatin1Char('0'));
    return trn("%1 s").arg(s);
}

} // namespace

// The read-only line list of a large file (nc_program.h, editable): one row per line, made as it scrolls into view.
class NcProgramModel::Lines final : public QAbstractListModel {
public:
    explicit Lines(NcProgramModel* owner) : QAbstractListModel(owner), owner_(owner) {}
    void reset()
    {
        beginResetModel();
        endResetModel();
    }
    int rowCount(const QModelIndex& parent = QModelIndex()) const override
    {
        return parent.isValid() || owner_->editable() ? 0 : owner_->lineCount();
    }
    QVariant data(const QModelIndex& index, int role) const override
    {
        if (!index.isValid())
            return {};
        if (role == Qt::UserRole + 1)
            return index.row() + 1;
        if (role == Qt::UserRole + 2)
            return owner_->lineText(index.row());
        return {};
    }
    QHash<int, QByteArray> roleNames() const override
    {
        return {{Qt::UserRole + 1, "lineNumber"}, {Qt::UserRole + 2, "lineText"}};
    }

private:
    NcProgramModel* owner_;
};

std::span<const UiCommand> ncUiCommands()
{
    return kNcCommands;
}

NcProgramModel::NcProgramModel(SceneController* scene, SelectionModel* selection, AppContext* context, QObject* parent)
    : QObject(parent), scene_(scene), selection_(selection), context_(context)
{
    readTimer_.setSingleShot(true);
    connect(&readTimer_, &QTimer::timeout, this, [this] { startRead(); });
    playTimer_.setInterval(33);
    connect(&playTimer_, &QTimer::timeout, this, [this] {
        const int n = moveCount();
        if (n <= 0) {
            playTimer_.stop();
            emit timelineChanged();
            return;
        }
        const int step = std::max(1, n / 600); // the whole program in about 20 s
        const int next = (currentMove_ < 0 ? 0 : currentMove_) + step;
        if (next >= n - 1) {
            setCurrentMove(n - 1);
            playTimer_.stop();
            emit timelineChanged();
            return;
        }
        setCurrentMove(next);
    });
    if (selection_)
        connect(selection_, &SelectionModel::pathPicked, this,
                [this](const render::PickHit& hit) { onPathPicked(hit); });
    if (context_) {
        // The CAM workspace's G-code viewer sets path picking per workspace: take it back after it while open.
        connect(context_, &AppContext::workspaceChanged, this, [this] {
            QTimer::singleShot(0, this, [this] {
                if (open_ && selection_)
                    selection_->setPathPicking(true);
            });
        });
    }
}

NcProgramModel::~NcProgramModel()
{
    job_.cancel();
    if (commands_)
        commands_->setUiHandler(QStringLiteral("nc."), {});
    removeItems();
}

NcProgramModel* NcProgramModel::create(QQmlEngine* qml, QJSEngine*)
{
    SceneController* scene = nullptr;
    SelectionModel* selection = nullptr;
    AppContext* context = nullptr;
    CommandCatalog* commands = nullptr;
    if (qml != nullptr) {
        const QString uri = QStringLiteral("RayCad.Ui");
        scene = qml->singletonInstance<SceneController*>(uri, QStringLiteral("Scene"));
        selection = qml->singletonInstance<SelectionModel*>(uri, QStringLiteral("Selection"));
        context = qml->singletonInstance<AppContext*>(uri, QStringLiteral("AppContext"));
        commands = qml->singletonInstance<CommandCatalog*>(uri, QStringLiteral("Commands"));
    }
    auto* model = new NcProgramModel(scene, selection, context);
    model->setCommands(commands);
    return model; // owned by the engine
}

void NcProgramModel::setCommands(CommandCatalog* commands)
{
    commands_ = commands;
    if (!commands_)
        return;
    QPointer<NcProgramModel> self(this);
    commands_->setUiHandler(
        QStringLiteral("nc."),
        CommandCatalog::UiHandler{
            [self](const QString& id) { return self ? self->commandReason(id) : trn("Not available"); },
            [self](const QString& id) { return self && self->runCommand(id); }});
}

QString NcProgramModel::commandReason(const QString&) const
{
    return {};
}

bool NcProgramModel::runCommand(const QString& id)
{
    if (id != QLatin1String("nc.open"))
        return false;
    chooseFile();
    return true;
}

// ---------- file ----------
QString NcProgramModel::fileName() const
{
    return path_.isEmpty() ? QString() : QFileInfo(path_).fileName();
}

QString NcProgramModel::formatText() const
{
    if (path_.isEmpty())
        return {};
    const QString enc = encoding_ == Encoding::Utf8Bom  ? QStringLiteral("UTF-8 BOM")
                        : encoding_ == Encoding::Latin1 ? QStringLiteral("Latin-1")
                                                        : QStringLiteral("UTF-8");
    const QString end = ending_ == Ending::CrLf ? QStringLiteral("CRLF")
                        : ending_ == Ending::Cr ? QStringLiteral("CR")
                                                : QStringLiteral("LF");
    if (mixedEndings_)
        return trn("%1, mixed line endings (saved as %2)").arg(enc, end);
    return QStringLiteral("%1, %2").arg(enc, end);
}

void NcProgramModel::chooseFile()
{
    QUrl folder;
    if (!path_.isEmpty())
        folder = QUrl::fromLocalFile(QFileInfo(path_).path());
    if (!open_) {
        open_ = true; // the panel holds the dialog: show it (empty) while the user picks
        emit openChanged();
    }
    emit fileDialogRequested(folder);
}

bool NcProgramModel::openFile(const QVariant& pathOrUrl)
{
    const QString path = localPath(pathOrUrl);
    QFile file(path);
    if (path.isEmpty() || !file.open(QIODevice::ReadOnly)) {
        setMessage(trn("Could not open %1").arg(QDir::toNativeSeparators(path)));
        return false;
    }
    if (file.size() > kMaxFileBytes) {
        setMessage(trn("%1 is larger than 64 MB: not opened").arg(QFileInfo(path).fileName()));
        return false;
    }
    const QByteArray bytes = file.readAll();
    if (bytes.contains('\0')) {
        setMessage(trn("%1 is not a text file").arg(QFileInfo(path).fileName()));
        return false;
    }
    // Encoding: a UTF-8 byte order mark, else UTF-8 when the bytes are valid UTF-8, else Latin-1.
    QString text;
    if (bytes.startsWith("\xEF\xBB\xBF")) {
        encoding_ = Encoding::Utf8Bom;
        text = QString::fromUtf8(bytes.mid(3));
    } else {
        QStringDecoder decoder(QStringDecoder::Utf8);
        text = decoder.decode(bytes);
        if (decoder.hasError()) {
            encoding_ = Encoding::Latin1;
            text = QString::fromLatin1(bytes);
        } else {
            encoding_ = Encoding::Utf8;
        }
    }
    // Line endings: the most common is written back.
    qsizetype crlf = 0, lf = 0, cr = 0;
    for (qsizetype i = 0; i < text.size(); ++i) {
        if (text[i] == QLatin1Char('\r')) {
            if (i + 1 < text.size() && text[i + 1] == QLatin1Char('\n')) {
                ++crlf;
                ++i;
            } else {
                ++cr;
            }
        } else if (text[i] == QLatin1Char('\n')) {
            ++lf;
        }
    }
    ending_ = (crlf >= lf && crlf >= cr && crlf > 0) ? Ending::CrLf : (cr > lf) ? Ending::Cr : Ending::Lf;
    if (crlf == 0 && lf == 0 && cr == 0)
        ending_ = Ending::CrLf; // one line: Windows' ending if a line is added
    mixedEndings_ = (crlf > 0 ? 1 : 0) + (lf > 0 ? 1 : 0) + (cr > 0 ? 1 : 0) > 1;
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    text.replace(QLatin1Char('\r'), QLatin1Char('\n'));

    path_ = path;
    text_ = text;
    savedText_ = text;
    setModified(false);
    setMessage(QString());
    currentLine_ = -1;
    currentMove_ = -1;
    playTimer_.stop();
    if (!open_) {
        open_ = true;
        emit openChanged();
    }
    if (selection_)
        selection_->setPathPicking(true);
    computeLineStarts();
    if (lines_ != nullptr)
        lines_->reset();
    emit fileChanged();
    // A large file opens read-only in the line list (nc_program.h, editable); others go into the editor.
    const bool editable = text_.size() <= kEditLimitBytes;
    if (editable != editable_) {
        editable_ = editable;
        emit editableChanged();
    }
    fillEditor();
    emit currentChanged();
    emit timelineChanged();
    frameOnRead_ = true;
    scheduleRead(0);
    return true;
}

void NcProgramModel::textEdited(const QString& text)
{
    if (!editable_ || text == text_)
        return;
    text_ = text;
    setModified(text_ != savedText_);
    scheduleRead(400);
}

void NcProgramModel::documentEdited(QQuickTextDocument* document)
{
    if (document == nullptr || document->textDocument() == nullptr)
        return;
    QString text = document->textDocument()->toRawText();
    text.replace(QChar::ParagraphSeparator, QLatin1Char('\n'));
    textEdited(text);
}

bool NcProgramModel::writeTo(const QString& path)
{
    QString out = text_;
    if (ending_ == Ending::CrLf)
        out.replace(QLatin1Char('\n'), QStringLiteral("\r\n"));
    else if (ending_ == Ending::Cr)
        out.replace(QLatin1Char('\n'), QLatin1Char('\r'));
    QByteArray bytes;
    if (encoding_ == Encoding::Latin1) {
        bool fits = true;
        for (const QChar c : out)
            fits = fits && c.unicode() <= 0xFF;
        if (fits) {
            bytes = out.toLatin1();
        } else {
            encoding_ = Encoding::Utf8;
            bytes = out.toUtf8();
            setMessage(trn("The text has characters Latin-1 cannot hold: saved as UTF-8"));
        }
    } else {
        bytes = out.toUtf8();
        if (encoding_ == Encoding::Utf8Bom)
            bytes.prepend("\xEF\xBB\xBF");
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        setMessage(trn("Could not save %1").arg(QDir::toNativeSeparators(path)));
        return false;
    }
    return true;
}

bool NcProgramModel::save()
{
    if (path_.isEmpty())
        return false;
    if (!writeTo(path_))
        return false;
    savedText_ = text_;
    setModified(false);
    if (message_.isEmpty() || !message_.contains(QStringLiteral("UTF-8")))
        setMessage(QString());
    if (mixedEndings_) {
        mixedEndings_ = false;
        emit fileChanged();
    }
    return true;
}

void NcProgramModel::chooseSaveAs()
{
    emit saveDialogRequested(path_.isEmpty() ? QUrl() : QUrl::fromLocalFile(QFileInfo(path_).path()), fileName());
}

bool NcProgramModel::saveAs(const QVariant& pathOrUrl)
{
    const QString path = localPath(pathOrUrl);
    if (path.isEmpty() || !writeTo(path))
        return false;
    path_ = path;
    savedText_ = text_;
    mixedEndings_ = false;
    setModified(false);
    emit fileChanged();
    return true;
}

void NcProgramModel::close()
{
    job_.cancel();
    readTimer_.stop();
    playTimer_.stop();
    removeItems();
    reading_.reset();
    lineStarts_.clear();
    path_.clear();
    text_.clear();
    savedText_.clear();
    setModified(false);
    setMessage(QString());
    currentLine_ = -1;
    currentMove_ = -1;
    if (selection_) {
        selection_->setPathHighlight(std::nullopt);
        selection_->setPathPicking(false);
    }
    if (open_) {
        open_ = false;
        emit openChanged();
    }
    emit fileChanged();
    emit readingChanged();
    emit currentChanged();
    emit timelineChanged();
}

void NcProgramModel::setMessage(const QString& text)
{
    if (text == message_)
        return;
    message_ = text;
    emit messageChanged();
}

void NcProgramModel::setModified(bool on)
{
    if (on == modified_)
        return;
    modified_ = on;
    emit modifiedChanged();
}

// ---------- options ----------
gcode::ReadOptions NcProgramModel::options() const
{
    gcode::ReadOptions o;
    o.defaultUnits = defaultInch_ ? gcode::Units::Inch : gcode::Units::Mm;
    o.dialect = dialect_ == 1 ? gcode::Dialect::Haas : gcode::Dialect::FanucLike;
    o.blockDelete = blockDelete_;
    o.integerAsLeastIncrement = leastIncrement_;
    return o;
}

void NcProgramModel::setDialect(int d)
{
    d = d == 1 ? 1 : 0;
    if (d == dialect_)
        return;
    dialect_ = d;
    emit optionsChanged();
    scheduleRead(0);
}

void NcProgramModel::setDefaultInch(bool on)
{
    if (on == defaultInch_)
        return;
    defaultInch_ = on;
    emit optionsChanged();
    scheduleRead(0);
}

void NcProgramModel::setBlockDelete(bool on)
{
    if (on == blockDelete_)
        return;
    blockDelete_ = on;
    emit optionsChanged();
    scheduleRead(0);
}

void NcProgramModel::setLeastIncrement(bool on)
{
    if (on == leastIncrement_)
        return;
    leastIncrement_ = on;
    emit optionsChanged();
    scheduleRead(0);
}

QObject* NcProgramModel::view() const
{
    return view_;
}

void NcProgramModel::setView(QObject* view)
{
    auto* item = qobject_cast<ViewportItem*>(view);
    if (item == view_)
        return;
    view_ = item;
    emit viewChanged();
}

// ---------- reading ----------
void NcProgramModel::scheduleRead(int delayMs)
{
    if (!open_ || path_.isEmpty())
        return;
    readTimer_.start(delayMs);
}

void NcProgramModel::startRead()
{
    IJobSystem* jobs = scene_ ? scene_->jobs() : nullptr;
    if (jobs == nullptr || !open_)
        return;
    if (busy())
        job_.cancel();
    const std::string text = text_.toStdString();
    const gcode::ReadOptions opts = options();
    const std::uint64_t serial = ++serial_;
    job_ = jobs->submit<std::shared_ptr<const api::nc_program::Reading>>(
        JobInfo{"Reading the NC program", JobPriority::Interactive, false},
        [text, opts](JobContext& ctx) { return api::nc_program::read(text, opts, ctx); });
    emit readingChanged();
    QPointer<NcProgramModel> self(this);
    job_.then([self, serial](Result<std::shared_ptr<const api::nc_program::Reading>> r) {
        if (!self || serial != self->serial_)
            return;
        if (r)
            self->setReading(*r);
        else
            emit self->readingChanged();
    });
}

void NcProgramModel::setReading(std::shared_ptr<const api::nc_program::Reading> reading)
{
    reading_ = std::move(reading);
    // The editor's line starts (UTF-16 positions) of the text as read, to scroll to a line.
    computeLineStarts();
    if (currentMove_ >= moveCount())
        currentMove_ = -1;
    showBackplot();
    if (frameOnRead_) {
        frameOnRead_ = false;
        frame();
    }
    emit readingChanged();
    emit currentChanged();
    emit timelineChanged();
}

render::IRenderViewport* NcProgramModel::viewport() const
{
    return scene_ ? scene_->viewport() : nullptr;
}

void NcProgramModel::removeItems()
{
    render::IRenderViewport* v = viewport();
    if (v != nullptr && v == itemsViewport_) {
        if (item_ != 0)
            v->remove(item_);
        if (marker_ != 0)
            v->remove(marker_);
    }
    item_ = 0;
    marker_ = 0;
    itemsViewport_ = nullptr;
}

void NcProgramModel::showBackplot()
{
    removeItems();
    render::IRenderViewport* v = viewport();
    if (v == nullptr || !reading_ || !reading_->backplot || reading_->backplot->lineVertices.empty())
        return;
    itemsViewport_ = v;
    item_ = v->addBackplot(reading_->backplot);
    v->setStyle(item_,
                render::MeshStyle{render::Token::ModelFace, render::Token::PathCut, 1.0f, true, false, std::nullopt});
    // A marker for the timeline (a 6 mm pin, not the tool's size: the program does not say it).
    const std::vector<Vec2> pin{{0, 0}, {3, 0}, {3, 30}, {0, 30}};
    marker_ = v->addToolGlyph(pin, render::Token::Accent);
    v->setVisible(marker_, false);
    setCurrentMove(currentMove_);
    applyHighlight();
}

std::optional<render::ItemId> NcProgramModel::backplotItem() const
{
    return item_ != 0 ? std::optional<render::ItemId>(item_) : std::nullopt;
}

void NcProgramModel::fillEditor()
{
    emit textLoaded(); // the view puts editorText() into its editor (setting it there clears the undo history)
}

void NcProgramModel::editLarge()
{
    if (editable_ || !open_)
        return;
    editable_ = true;
    emit editableChanged();
    if (lines_ != nullptr)
        lines_->reset();
    fillEditor();
}

void NcProgramModel::computeLineStarts()
{
    lineStarts_.assign(1, 0);
    const QString& t = text_;
    for (qsizetype i = 0; i < t.size(); ++i)
        if (t[i] == QLatin1Char('\n') && i + 1 < t.size())
            lineStarts_.push_back(static_cast<int>(i + 1));
}

QString NcProgramModel::lineText(int line) const
{
    if (line < 0 || static_cast<std::size_t>(line) >= lineStarts_.size())
        return {};
    const qsizetype start = lineStarts_[static_cast<std::size_t>(line)];
    const qsizetype end = static_cast<std::size_t>(line) + 1 < lineStarts_.size()
                              ? lineStarts_[static_cast<std::size_t>(line) + 1] - 1
                              : text_.size() - (text_.endsWith(QLatin1Char('\n')) ? 1 : 0);
    return text_.mid(start, std::max<qsizetype>(0, end - start));
}

QObject* NcProgramModel::lines() const
{
    if (lines_ == nullptr)
        const_cast<NcProgramModel*>(this)->lines_ = new Lines(const_cast<NcProgramModel*>(this));
    return lines_;
}
void NcProgramModel::frame()
{
    if (!view_ || !reading_ || !reading_->backplot || reading_->backplot->lineVertices.empty())
        return;
    view_->frameBox(reading_->backplot->bounds);
}

// ---------- summary ----------
int NcProgramModel::moveCount() const
{
    return reading_ ? static_cast<int>(reading_->program.motions.size()) : 0;
}

int NcProgramModel::errorCount() const
{
    return reading_ ? reading_->program.summary.errors : 0;
}

int NcProgramModel::warningCount() const
{
    return reading_ ? reading_->program.summary.warnings : 0;
}

int NcProgramModel::unrecognisedCount() const
{
    return reading_ ? static_cast<int>(reading_->program.summary.unrecognisedLines.size()) : 0;
}

QVariantList NcProgramModel::summary() const
{
    QVariantList out;
    if (!reading_)
        return out;
    const gcode::Summary& s = reading_->program.summary;
    const bool inch = s.units == gcode::Units::Inch;
    const double k = inch ? 1.0 / 25.4 : 1.0;
    const int dec = inch ? 4 : 3;
    const QString unit = inch ? QStringLiteral("in") : QStringLiteral("mm");
    auto row = [&](const QString& label, const QString& value) {
        QVariantMap m;
        m.insert(QStringLiteral("label"), label);
        m.insert(QStringLiteral("value"), value);
        out.push_back(m);
    };
    row(trn("Units"), (inch ? trn("Inch (G20)") : trn("Millimetre (G21)")) +
                          (s.unitsGiven ? QString() : trn(", assumed: the program does not say")));
    if (s.hasMotion) {
        const Vec3 lo = s.limits.min, hi = s.limits.max;
        row(trn("X travel"), trn("%1 to %2 %3").arg(number(lo.x * k, dec), number(hi.x * k, dec), unit));
        row(trn("Y travel"), trn("%1 to %2 %3").arg(number(lo.y * k, dec), number(hi.y * k, dec), unit));
        row(trn("Z travel"), trn("%1 to %2 %3").arg(number(lo.z * k, dec), number(hi.z * k, dec), unit));
    } else {
        row(trn("Travel"), trn("No moves"));
    }
    QStringList tools;
    for (const int t : s.tools)
        tools << QStringLiteral("T%1").arg(t);
    row(trn("Tools"), tools.isEmpty()
                          ? trn("None changed (no M6)")
                          : trn("%1 (%2 tool changes)").arg(tools.join(QStringLiteral(", "))).arg(s.toolChanges));
    QStringList offsets;
    for (const std::string& o : s.workOffsets)
        offsets << QString::fromStdString(o);
    row(trn("Work offsets"), offsets.isEmpty() ? trn("None given") : offsets.join(QStringLiteral(", ")));
    row(trn("Estimated time"), trn("%1 (feeds %2, rapids %3 at an assumed 15 m/min, dwells %4)")
                                   .arg(duration(s.totalSeconds()), duration(s.feedSeconds), duration(s.rapidSeconds),
                                        duration(s.dwellSeconds)));
    row(trn("Moves"),
        trn("%1 (cutting %2 %3, rapid %4 %3)")
            .arg(moveCount())
            .arg(number(s.cutLengthMm * k, inch ? 1 : 0), unit, number(s.rapidLengthMm * k, inch ? 1 : 0)));
    row(trn("Not understood"), s.unrecognisedLines.empty()
                                   ? trn("Nothing")
                                   : QCoreApplication::translate("ray::ui::NcProgram", "%n line(s)", nullptr,
                                                                 static_cast<int>(s.unrecognisedLines.size())));
    return out;
}

QVariantList NcProgramModel::issues() const
{
    QVariantList out;
    if (!reading_)
        return out;
    int n = 0;
    for (const gcode::Issue& i : reading_->program.issues) {
        if (++n > 2000)
            break; // the rest are counted in the summary
        QVariantMap m;
        m.insert(QStringLiteral("line"), static_cast<int>(i.line) + 1);
        m.insert(QStringLiteral("severity"), i.severity == gcode::Severity::Error     ? QStringLiteral("error")
                                             : i.severity == gcode::Severity::Warning ? QStringLiteral("warning")
                                                                                      : QStringLiteral("note"));
        m.insert(QStringLiteral("text"), QString::fromStdString(i.message));
        m.insert(QStringLiteral("unrecognised"), i.unrecognised);
        out.push_back(m);
    }
    return out;
}

QString NcProgramModel::lineInfo() const
{
    if (!reading_ || currentLine_ < 0)
        return {};
    const gcode::Program& p = reading_->program;
    QStringList parts;
    const auto line = static_cast<std::uint32_t>(currentLine_);
    if (line < p.lineFirstMotion.size() && p.lineFirstMotion[line] != gcode::kNoMotion) {
        const std::uint32_t m = p.lineFirstMotion[line];
        const gcode::Motion& mo = p.motions[m];
        const bool inch = p.summary.units == gcode::Units::Inch;
        const double k = inch ? 1.0 / 25.4 : 1.0;
        const int dec = inch ? 4 : 3;
        parts << trn("Line %1: move %2 of %3, to X%4 Y%5 Z%6")
                     .arg(currentLine_ + 1)
                     .arg(m + 1)
                     .arg(p.motions.size())
                     .arg(number(mo.to.x * k, dec), number(mo.to.y * k, dec), number(mo.to.z * k, dec));
        if (mo.tool >= 0)
            parts << trn("tool T%1").arg(mo.tool);
    } else {
        parts << trn("Line %1: no move").arg(currentLine_ + 1);
    }
    for (const gcode::Issue& i : p.issues)
        if (i.line == line)
            parts << QString::fromStdString(i.message);
    return parts.join(QStringLiteral(". "));
}

// ---------- linking ----------
int NcProgramModel::positionOfLine(int line) const
{
    if (line < 0)
        return -1;
    if (static_cast<std::size_t>(line) < lineStarts_.size())
        return lineStarts_[static_cast<std::size_t>(line)];
    // Not read yet (an edit since): count in the text as it is now.
    int at = 0;
    for (int l = 0; l < line; ++l) {
        const qsizetype nl = text_.indexOf(QLatin1Char('\n'), at);
        if (nl < 0)
            return -1;
        at = static_cast<int>(nl + 1);
    }
    return at;
}

void NcProgramModel::selectLine(int line)
{
    if (line == currentLine_)
        return;
    currentLine_ = line;
    applyHighlight();
    emit currentChanged();
}

void NcProgramModel::applyHighlight()
{
    if (!selection_)
        return;
    if (!reading_ || item_ == 0 || currentLine_ < 0) {
        selection_->setPathHighlight(std::nullopt);
        return;
    }
    const gcode::Program& p = reading_->program;
    const auto line = static_cast<std::uint32_t>(currentLine_);
    if (line >= p.lineFirstMotion.size() || p.lineFirstMotion[line] == gcode::kNoMotion) {
        selection_->setPathHighlight(std::nullopt);
        return;
    }
    const std::uint32_t m = p.lineFirstMotion[line];
    selection_->setPathHighlight(render::PickHit{item_, kernel::SubKind::Edge, m, p.motions[m].to, m});
}

void NcProgramModel::onPathPicked(const render::PickHit& hit)
{
    if (!open_ || !reading_ || item_ == 0 || hit.item != item_)
        return;
    if (hit.moveIndex >= reading_->program.motions.size())
        return;
    const int line = static_cast<int>(reading_->program.motions[hit.moveIndex].line);
    currentLine_ = line;
    emit currentChanged();
    emit lineRequested(line);
}

// ---------- timeline ----------
void NcProgramModel::setCurrentMove(int move)
{
    const int n = moveCount();
    if (move >= n)
        move = n - 1;
    if (move < -1)
        move = -1;
    currentMove_ = move;
    render::IRenderViewport* v = viewport();
    if (v != nullptr && v == itemsViewport_ && item_ != 0) {
        if (move < 0) {
            v->setBackplotRange(item_, 0, 0xFFFFFFFFu);
            if (marker_ != 0)
                v->setVisible(marker_, false);
        } else {
            v->setBackplotRange(item_, 0, static_cast<std::uint32_t>(move));
            if (marker_ != 0) {
                const Vec3 p = reading_->program.motions[static_cast<std::size_t>(move)].to;
                Xform x = Xform::identity();
                x.m[3] = p.x;
                x.m[7] = p.y;
                x.m[11] = p.z;
                v->setTransform(marker_, x);
                v->setVisible(marker_, true);
            }
        }
        v->requestFrame();
    }
    if (move >= 0 && reading_) {
        const int line = static_cast<int>(reading_->program.motions[static_cast<std::size_t>(move)].line);
        if (line != currentLine_) {
            currentLine_ = line;
            applyHighlight();
            emit currentChanged();
            emit lineRequested(line);
        }
    }
    emit timelineChanged();
}

void NcProgramModel::stepMove(int delta)
{
    const int n = moveCount();
    if (n == 0)
        return;
    const int from = currentMove_ < 0 ? (delta > 0 ? -1 : n) : currentMove_;
    setCurrentMove(std::clamp(from + delta, 0, n - 1));
}

void NcProgramModel::togglePlay()
{
    if (playTimer_.isActive()) {
        playTimer_.stop();
    } else if (moveCount() > 0) {
        if (currentMove_ < 0 || currentMove_ >= moveCount() - 1)
            setCurrentMove(0);
        playTimer_.start();
    }
    emit timelineChanged();
}

} // namespace ray::ui
