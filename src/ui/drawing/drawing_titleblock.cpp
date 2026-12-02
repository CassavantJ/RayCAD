// The title block of the drawing open in the view (drawing_model.h): its fields and revision rows edited one undo
// step each through the drawing.titleblock.* and drawing.revision.* actions, the templates of the libraries
// (titleblocks/*.titleblock.json in each library folder, read on a worker) and RayCAD's own, a template chosen for the
// drawing or the sheet (its file read again and checked strictly: a bad one is refused and the drawing keeps its
// copy), and the sheet's template saved into a library folder as a file a shop can edit.
#include "drawing_model.h"

#include "../app_context.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDate>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QSaveFile>

#include <algorithm>

namespace ray::ui {

using namespace ray::drawing;

namespace {

QString tr(const char* text)
{
    return QCoreApplication::translate("ray::ui::Drawings", text);
}

QString qs(const std::string& s)
{
    return QString::fromStdString(s);
}

// The next revision letter or number after `last`: "" -> "A", "A" -> "B", "Z" -> "AA", "3" -> "4", "B2" -> "B3".
QString nextRevision(const QString& last)
{
    const QString s = last.trimmed();
    if (s.isEmpty())
        return QStringLiteral("A");
    bool number = false;
    const int n = s.toInt(&number);
    if (number)
        return QString::number(n + 1).rightJustified(s.size(), QLatin1Char('0'));
    QString out = s;
    for (int i = static_cast<int>(out.size()) - 1; i >= 0; --i) {
        const QChar c = out[i];
        if (c >= QLatin1Char('A') && c < QLatin1Char('Z')) {
            QChar next(c.unicode() + 1);
            if (next == QLatin1Char('I') || next == QLatin1Char('O') || next == QLatin1Char('Q'))
                next = QChar(next.unicode() + 1);
            out[i] = next;
            return out;
        }
        if (c >= QLatin1Char('0') && c < QLatin1Char('9')) {
            out[i] = QChar(c.unicode() + 1);
            return out;
        }
        if (c == QLatin1Char('Z')) {
            out[i] = QLatin1Char('A');
            if (i == 0)
                return QStringLiteral("A") + out;
            continue;
        }
        if (c == QLatin1Char('9')) {
            out[i] = QLatin1Char('0');
            if (i == 0)
                return QStringLiteral("1") + out;
            continue;
        }
        break;
    }
    return s + QStringLiteral("1");
}

} // namespace

// ---------- fields ----------
QString DrawingModel::fieldLabel(const std::string& key) const
{
    static const std::pair<const char*, const char*> kLabels[] = {
        {"company", QT_TRANSLATE_NOOP("ray::ui::Drawings", "Company")},
        {"title", QT_TRANSLATE_NOOP("ray::ui::Drawings", "Title")},
        {"partNumber", QT_TRANSLATE_NOOP("ray::ui::Drawings", "Part number")},
        {"material", QT_TRANSLATE_NOOP("ray::ui::Drawings", "Material")},
        {"drawnBy", QT_TRANSLATE_NOOP("ray::ui::Drawings", "Drawn by")},
        {"checkedBy", QT_TRANSLATE_NOOP("ray::ui::Drawings", "Checked by")},
        {"approvedBy", QT_TRANSLATE_NOOP("ray::ui::Drawings", "Approved by")},
        {"date", QT_TRANSLATE_NOOP("ray::ui::Drawings", "Date")},
        {"revision", QT_TRANSLATE_NOOP("ray::ui::Drawings", "Revision")},
        {"tolerance", QT_TRANSLATE_NOOP("ray::ui::Drawings", "Tolerances")},
        {"scale", QT_TRANSLATE_NOOP("ray::ui::Drawings", "Scale")},
        {"sheet", QT_TRANSLATE_NOOP("ray::ui::Drawings", "Sheet")},
        {"size", QT_TRANSLATE_NOOP("ray::ui::Drawings", "Size")},
        {"units", QT_TRANSLATE_NOOP("ray::ui::Drawings", "Units")},
        {"projection", QT_TRANSLATE_NOOP("ray::ui::Drawings", "Projection")},
        {"unitsNote", QT_TRANSLATE_NOOP("ray::ui::Drawings", "Units note")},
        {"toleranceNote", QT_TRANSLATE_NOOP("ray::ui::Drawings", "Tolerances note")},
        {"edgeNote", QT_TRANSLATE_NOOP("ray::ui::Drawings", "Edges note")},
        {"finishNote", QT_TRANSLATE_NOOP("ray::ui::Drawings", "Finish note")},
        {"standardNote", QT_TRANSLATE_NOOP("ray::ui::Drawings", "Standard note")},
    };
    for (const auto& [k, label] : kLabels) {
        if (key == k)
            return tr(label);
    }
    // A shop's own field: the label of the first cell that shows it, else its name.
    if (const Drawing* d = drawing()) {
        for (const TitleCell& c : titleTemplateOf(*d, sheet_).cells) {
            if (c.field == key && !c.label.empty())
                return qs(c.label);
        }
    }
    return qs(key);
}

QVariantList DrawingModel::titleFields() const
{
    QVariantList out;
    const Drawing* d = drawing();
    doc::Document* live = liveDoc();
    if (d == nullptr || live == nullptr)
        return out;
    const doc::DocStatePtr state = live->state();
    const Fields fromDocument = state ? api::drawing::documentFields(*state) : Fields{};
    for (const std::string& key : titleTemplateFields(titleTemplateOf(*d, sheet_))) {
        Drawing plain = *d;
        plain.fields.erase(key);
        const auto own = d->fields.find(key);
        out << QVariantMap{{QStringLiteral("key"), qs(key)},
                           {QStringLiteral("label"), fieldLabel(key)},
                           {QStringLiteral("value"), own != d->fields.end() ? qs(own->second) : QString()},
                           {QStringLiteral("automatic"), qs(fieldText(plain, sheet_, key, fromDocument))},
                           {QStringLiteral("shown"), qs(fieldText(*d, sheet_, key, fromDocument))}};
    }
    return out;
}

bool DrawingModel::setTitleField(const QString& key, const QString& text)
{
    const Drawing* d = drawing();
    if (d == nullptr)
        return false;
    const std::string k = key.toStdString();
    const std::string value = text.trimmed().toStdString();
    const auto own = d->fields.find(k);
    if ((own == d->fields.end() && value.empty()) || (own != d->fields.end() && own->second == value))
        return true;
    const doc::Command cmd = api::drawing::titleFieldCommand(d->id, k, value, "");
    return runEdit(cmd.name, cmd.argsJson, tr("Edit Title Block %1").arg(fieldLabel(k)));
}

// ---------- revisions ----------
QVariantList DrawingModel::revisions() const
{
    QVariantList out;
    const Drawing* d = drawing();
    if (d == nullptr)
        return out;
    for (std::size_t i = 0; i < d->revisions.size(); ++i) {
        const Revision& r = d->revisions[i];
        out << QVariantMap{{QStringLiteral("index"), static_cast<int>(i)},
                           {QStringLiteral("rev"), qs(r.rev)},
                           {QStringLiteral("description"), qs(r.description)},
                           {QStringLiteral("date"), qs(r.date)},
                           {QStringLiteral("approved"), qs(r.approved)}};
    }
    return out;
}

bool DrawingModel::addRevision()
{
    const Drawing* d = drawing();
    if (d == nullptr)
        return false;
    Revision r;
    r.rev = nextRevision(d->revisions.empty() ? QString() : qs(d->revisions.back().rev)).toStdString();
    r.date = QDate::currentDate().toString(Qt::ISODate).toStdString();
    const doc::Command cmd = api::drawing::revisionAddCommand(d->id, r, "");
    return runEdit(cmd.name, cmd.argsJson, tr("Add Revision %1").arg(qs(r.rev)));
}

bool DrawingModel::editRevision(int index, const QString& field, const QString& text)
{
    const Drawing* d = drawing();
    if (d == nullptr || index < 0 || static_cast<std::size_t>(index) >= d->revisions.size())
        return false;
    Revision r = d->revisions[static_cast<std::size_t>(index)];
    const std::string value = text.trimmed().toStdString();
    std::string* target = field == QLatin1String("rev")           ? &r.rev
                          : field == QLatin1String("description") ? &r.description
                          : field == QLatin1String("date")        ? &r.date
                          : field == QLatin1String("approved")    ? &r.approved
                                                                  : nullptr;
    if (target == nullptr)
        return false;
    if (*target == value)
        return true;
    *target = value;
    // Only this member: another edit of the same row on its way is not undone by this one.
    const doc::Command cmd =
        api::drawing::revisionFieldCommand(d->id, static_cast<std::size_t>(index), field.toStdString(), value, "");
    return runEdit(cmd.name, cmd.argsJson,
                   tr("Edit Revision %1").arg(r.rev.empty() ? QString::number(index + 1) : qs(r.rev)));
}

bool DrawingModel::removeRevision(int index)
{
    const Drawing* d = drawing();
    if (d == nullptr || index < 0 || static_cast<std::size_t>(index) >= d->revisions.size())
        return false;
    const Revision& r = d->revisions[static_cast<std::size_t>(index)];
    const doc::Command cmd = api::drawing::revisionRemoveCommand(d->id, static_cast<std::size_t>(index), "");
    return runEdit(cmd.name, cmd.argsJson,
                   tr("Delete Revision %1").arg(r.rev.empty() ? QString::number(index + 1) : qs(r.rev)));
}

// ---------- templates ----------
QVariantMap DrawingModel::titleTemplate() const
{
    const Drawing* d = drawing();
    if (d == nullptr || sheet_ >= d->sheets.size())
        return {};
    const TitleTemplate& t = titleTemplateOf(*d, sheet_);
    // Edited since it was chosen (the template editor): no longer the library's template of that id.
    bool modified = false;
    for (const TemplateEntry& e : templates_) {
        if (e.error.isEmpty() && e.value && e.id == qs(t.id))
            modified = !(*e.value == t);
    }
    return QVariantMap{{QStringLiteral("id"), qs(t.id)},
                       {QStringLiteral("name"), qs(t.name)},
                       {QStringLiteral("sheetOwn"), d->sheets[sheet_].titleBlock.has_value()},
                       {QStringLiteral("hasRevisions"), t.revisions.has_value()},
                       {QStringLiteral("modified"), modified}};
}

QVariantList DrawingModel::titleTemplates() const
{
    QVariantList out;
    for (const TemplateEntry& e : templates_) {
        out << QVariantMap{{QStringLiteral("key"), e.key},   {QStringLiteral("id"), e.id},
                           {QStringLiteral("name"), e.name}, {QStringLiteral("library"), e.library},
                           {QStringLiteral("path"), e.path}, {QStringLiteral("error"), e.error}};
    }
    return out;
}

QVariantList DrawingModel::templateFolders() const
{
    QVariantList out;
    api::IApp* a = app();
    lib::LibraryStack* stack = a != nullptr ? a->libraries() : nullptr;
    if (stack == nullptr)
        return out;
    const auto roots = stack->roots();
    for (std::size_t i = 0; i < roots.size(); ++i) {
        if (roots[i].writable)
            out << QVariantMap{{QStringLiteral("index"), static_cast<int>(i)},
                               {QStringLiteral("name"), qs(roots[i].name)},
                               {QStringLiteral("dir"), QDir::toNativeSeparators(qs(roots[i].dir))}};
    }
    return out;
}

void DrawingModel::refreshTitleTemplates()
{
    api::IApp* a = app();
    if (a == nullptr)
        return;
    // RayCAD's own first; then each library folder's, lowest first (a later one replaces an earlier one's of the same
    // id, as the libraries' items do).
    std::vector<std::pair<std::string, std::string>> roots; // dir, name
    if (lib::LibraryStack* stack = a->libraries()) {
        for (const lib::LibraryStack::RootInfo& r : stack->roots()) {
            if (r.open)
                roots.emplace_back(r.dir, r.name);
        }
    }
    templatesJob_.cancel();
    const std::uint64_t serial = ++templatesSerial_;
    templatesLoading_ = true;
    emit titleTemplatesChanged();
    templatesJob_ = a->jobs().submit<std::vector<TemplateEntry>>(
        JobInfo{"Reading the title block templates", JobPriority::Interactive, false},
        [roots](JobContext& ctx) -> Result<std::vector<TemplateEntry>> {
            std::vector<TemplateEntry> out;
            for (const TitleTemplate& t : builtinTitleTemplates()) {
                TemplateEntry e;
                e.key = QStringLiteral("builtin:") + qs(t.id);
                e.id = qs(t.id);
                e.name = qs(t.name);
                e.library = QStringLiteral("RayCAD");
                e.value = t;
                out.push_back(std::move(e));
            }
            for (const auto& [dir, name] : roots) {
                if (auto st = ctx.cancel.check(); !st)
                    return tl::unexpected(st.error());
                const QDir folder(QDir(qs(dir)).filePath(qs(std::string(kTitleTemplateFolder))));
                const QStringList files = folder.entryList(
                    {QStringLiteral("*") + qs(std::string(kTitleTemplateExtension))}, QDir::Files, QDir::Name);
                for (const QString& file : files) {
                    if (file.startsWith(QLatin1Char('.')))
                        continue;
                    TemplateEntry e;
                    e.path = folder.filePath(file);
                    e.key = e.path;
                    e.library = qs(name);
                    e.id = file.left(file.size() - static_cast<int>(kTitleTemplateExtension.size()));
                    e.name = e.id;
                    QFile f(e.path);
                    if (f.size() > 1024 * 1024 || !f.open(QIODevice::ReadOnly)) {
                        e.error = f.size() > 1024 * 1024 ? tr("the file is larger than 1 MB")
                                                         : tr("the file cannot be read: %1").arg(f.errorString());
                    } else {
                        const QByteArray bytes = f.readAll();
                        auto t = titleTemplateFromJson(std::string_view(bytes.constData(), bytes.size()));
                        if (t) {
                            e.id = qs(t->id);
                            e.name = qs(t->name);
                            e.value = std::move(*t);
                        } else {
                            e.error = qs(t.error().message);
                        }
                    }
                    if (!e.error.isEmpty()) {
                        out.push_back(std::move(e));
                        continue;
                    }
                    auto same = std::find_if(out.begin(), out.end(),
                                             [&](const TemplateEntry& x) { return x.error.isEmpty() && x.id == e.id; });
                    if (same != out.end())
                        *same = std::move(e);
                    else
                        out.push_back(std::move(e));
                }
            }
            return out;
        });
    QPointer<DrawingModel> self(this);
    templatesJob_.then([self, serial](Result<std::vector<TemplateEntry>> r) {
        if (!self || serial != self->templatesSerial_)
            return;
        self->templatesLoading_ = false;
        if (r)
            self->templates_ = std::move(*r);
        emit self->titleTemplatesChanged();
    });
}

std::optional<TitleTemplate> DrawingModel::loadTemplate(const TemplateEntry& e, QString* error) const
{
    if (e.path.isEmpty()) {
        if (!e.value)
            *error = e.error;
        return e.value; // RayCAD's own
    }
    // The file again: it may have been edited since the list was read.
    QFile f(e.path);
    if (!f.open(QIODevice::ReadOnly)) {
        *error = tr("the file cannot be read: %1").arg(f.errorString());
        return std::nullopt;
    }
    const QByteArray bytes = f.readAll();
    auto t = titleTemplateFromJson(std::string_view(bytes.constData(), bytes.size()));
    if (!t) {
        *error = qs(t.error().message);
        return std::nullopt;
    }
    return std::move(*t);
}

bool DrawingModel::useTitleTemplate(const QString& key, bool sheetOnly)
{
    const Drawing* d = drawing();
    if (d == nullptr || sheet_ >= d->sheets.size())
        return false;
    const auto it =
        std::find_if(templates_.begin(), templates_.end(), [&](const TemplateEntry& e) { return e.key == key; });
    if (it == templates_.end())
        return false;
    QString why = it->error;
    std::optional<TitleTemplate> t;
    if (why.isEmpty())
        t = loadTemplate(*it, &why);
    if (!t) {
        // A bad file: say what is wrong; the drawing keeps its own copy.
        titleTemplateError_ =
            tr("%1 (%2) cannot be used: %3")
                .arg(QFileInfo(it->path).fileName().isEmpty() ? it->name : QFileInfo(it->path).fileName(), it->library,
                     why);
        emit titleTemplatesChanged();
        showMessage(titleTemplateError_, true);
        return false;
    }
    if (!titleTemplateError_.isEmpty()) {
        titleTemplateError_.clear();
        emit titleTemplatesChanged();
    }
    std::optional<SheetId> sheet;
    if (sheetOnly)
        sheet = d->sheets[sheet_].id;
    std::optional<TitleTemplate> value = t;
    if (!sheetOnly && *t == defaultTitleTemplate())
        value.reset();
    const doc::Command cmd = api::drawing::titleTemplateCommand(d->id, value, sheet, "");
    return runEdit(cmd.name, cmd.argsJson,
                   sheetOnly ? tr("Sheet Title Block %1").arg(qs(t->name)) : tr("Title Block %1").arg(qs(t->name)));
}

QString DrawingModel::titleTemplatePath(const QString& name, int folder) const
{
    api::IApp* a = app();
    lib::LibraryStack* stack = a != nullptr ? a->libraries() : nullptr;
    if (stack == nullptr || folder < 0)
        return {};
    const auto roots = stack->roots();
    if (static_cast<std::size_t>(folder) >= roots.size() || !roots[static_cast<std::size_t>(folder)].writable)
        return {};
    const QDir dir(
        QDir(qs(roots[static_cast<std::size_t>(folder)].dir)).filePath(qs(std::string(kTitleTemplateFolder))));
    return dir.filePath(qs(titleTemplateId(name.trimmed().toStdString())) + qs(std::string(kTitleTemplateExtension)));
}

bool DrawingModel::titleTemplateFileExists(const QString& name, int folder) const
{
    const QString path = titleTemplatePath(name, folder);
    return !path.isEmpty() && QFileInfo::exists(path);
}

bool DrawingModel::saveTitleTemplate(const QString& name, int folder, bool replace)
{
    const Drawing* d = drawing();
    const QString path = titleTemplatePath(name, folder);
    if (d == nullptr || name.trimmed().isEmpty() || path.isEmpty()) {
        showMessage(tr("Choose a name and a library folder you can write to"), true);
        return false;
    }
    if (QFileInfo::exists(path) && !replace) {
        showMessage(tr("%1 is there already: choose Replace to write over it").arg(QDir::toNativeSeparators(path)),
                    true);
        return false;
    }
    TitleTemplate t = titleTemplateOf(*d, sheet_);
    t.name = name.trimmed().toStdString();
    t.id = titleTemplateId(t.name);
    const std::string text = titleTemplateFileJson(t);
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly) ||
        f.write(text.data(), static_cast<qint64>(text.size())) != static_cast<qint64>(text.size()) || !f.commit()) {
        showMessage(
            tr("The template could not be saved to %1: %2").arg(QDir::toNativeSeparators(path), f.errorString()), true);
        return false;
    }
    showMessage(tr("Saved the title block template to %1").arg(QDir::toNativeSeparators(path)), false);
    refreshTitleTemplates();
    return true;
}

QVariantMap DrawingModel::titleCellAt(double x, double y) const
{
    if (!graphics_)
        return {};
    // Revision rows and notes lines first (they may lie over the block's area), then the cells.
    const PlacedTitleCell* best = nullptr;
    for (const PlacedTitleCell& c : graphics_->titleCells) {
        if (x < c.box.min.x || x > c.box.max.x || y < c.box.min.y || y > c.box.max.y)
            continue;
        if (best == nullptr || (best->revision < 0 && c.revision >= 0))
            best = &c;
    }
    if (best == nullptr)
        return {};
    if (best->revision >= 0)
        return QVariantMap{{QStringLiteral("revision"), best->revision}};
    return QVariantMap{{QStringLiteral("field"), qs(best->field)}};
}

} // namespace ray::ui
