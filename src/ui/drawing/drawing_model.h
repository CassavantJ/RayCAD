// The `Drawings` QML singleton (feature-gaps.md 2.4): the 2D drawing open in the drawing view
// (qml/drawing/DrawingView.qml), its sheet as vector graphics, its views, edits, exports and print.
//
//   New        "New Drawing from Part" (drawings.new, File menu and the palette): api::drawing::newDrawing on the
//   active
//              document's part (front, top and right views and an isometric view, at the largest standard scale
//              that fits), dated today, in the document's units; added through the drawing.add action (one undo
//              step, journalled like every edit) and opened.
//   Open       "Open Drawing..." (drawings.open): one of the document's drawings (`drawings`, chosen in the view).
//   Sheet      on every change of the document (state or build) the views' inputs are looked up in the view cache
//              (api::drawing::ViewCache) on a worker; the sheet is shown at once, a view whose model changed keeps
//              its old lines marked stale ("Updating views..."), and one job per missing view makes its new lines
//              (exact hidden-line projection, drawing::makeViewGeometry) on the job system, never on the UI thread.
//              A job no longer wanted is cancelled; a finished one goes into the cache and the sheet is made again.
//   Edits      move, scale, the hidden, tangent and centre-line switches, sheet size, sheet scale, projection angle,
//              projected and isometric views and deletion, each one undo step through the document's drawing.*
//              actions, named after what changed ("Move View Front", "Sheet Scale 1:2": the actions' "label").
//   Annotate   dimensions and annotations (drawing_annotate.cpp): the sheet's annotations are resolved against the
//              build on the worker that lays the sheet out (api::drawing::resolveAnnotations), so their values follow
//              the model and a broken one shows as such (brokenCount, its reason). The tools (startTool: smart,
//              horizontal, vertical, aligned, diameter, radius, angular, ordinate, baseline, chain, holeCallout, note,
//              surfaceFinish, datum, featureControl, centreMark, centreLine) take clicks on the sheet (toolClick):
//              each is picked on a worker (api::drawing::pickGeometry within the snap tolerance, nearest point first;
//              the hover shows the candidate: snap()), then the text is placed with a live preview composed on a
//              worker (preview()). Enter finishes a set or the note's leaders, Esc drops the picks, then the tool.
//              Text clicked on the part (inside its view's box) is placed clear of the views, other annotations and
//              the title block instead (api::drawing::placeText, on the worker that previews or commits it).
//              Selected annotations are edited (editAnnotation), moved (moveAnnotation), re-attached (reattach: their
//              references picked again) and deleted, one undo step each, named "Add Dimension 40", "Edit Note", ...
//              The drawing's dimension style (dimStyle) is edited through drawing.set.
//   Views      (drawing_views.cpp) the section, detail and auxiliary view tools (startTool "section", "detail",
//              "auxiliary"; drawings.tool.*): the view to work on, a section's cutting line (snapped, horizontal or
//              vertical unless freed), a detail's circle or an auxiliary view's edge (a straight edge of the part, or
//              two points), then where it goes; grips on the parent edit them; the views' names, letters, labels and
//              scale notes. Broken views: the break tool (startTool "break": the view, then its two break lines,
//              upright or level as toolOptions' breakAxis says), the break lines' grips, the panel's breaks, their
//              style and gap. Sheets: tabs, added, renamed, deleted, reordered, sized (standard or custom, landscape
//              or portrait); the sheet shown follows its id through undo and redo.
//   Title      (drawing_titleblock.cpp) the title block's fields (titleFields: the template's, each with its own text
//   or
//              the automatic one), the revision rows, the template from the libraries' titleblocks folders or
//              RayCAD's own (for the drawing or one sheet), the sheet's template saved to a library folder; one undo
//              step each ("Edit Title Block Material", "Add Revision B", "Title Block <name>"). A double-click on the
//              title block asks the view for the field (titleEditRequested).
//   Close      the view closes with the drawing (an undo of its creation, a deleted drawing) and with the document.
//   Exports    PDF (every sheet, one page each, sheet_painter.h) and DXF (the sheet shown, or every sheet to its own
//              file "<name>-Sheet1.dxf", ..., drawing::exportSheetDxf, in the drawing's units, its dimensions as
//              exploded (the default) or DIMENSION entities: dxfDimensionEntities), written on a worker by
//              api::drawing::makeSheet, which makes any view that is out
//              of date first: an export never holds older lines than the model. While the model is still rebuilding
//              an export is refused and says so. The result shows in the shell's message banner.
//   Print      the sheets written to a PDF in the temporary folder and opened in the system's PDF viewer, which
//              prints it (RayCAD links no print module); the print button's tooltip says so.
#pragma once

#include <ray/api.h>
#include <ray_api/drawing.h>

#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QSizeF>
#include <QtCore/QString>
#include <QtCore/QStringList>
#include <QtCore/QTimer>
#include <QtCore/QUrl>
#include <QtCore/QVariantList>
#include <QtCore/QVariantMap>
#include <QtQml/QQmlEngine>

#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ray::ui {

class AppContext;
class CommandCatalog;
class Session;

class DrawingModel : public QObject {
    Q_OBJECT
    QML_NAMED_ELEMENT(Drawings)
    QML_SINGLETON

    Q_PROPERTY(bool open READ isOpen NOTIFY openChanged)
    Q_PROPERTY(QString drawingId READ drawingId NOTIFY openChanged)
    Q_PROPERTY(QString name READ name NOTIFY drawingChanged)
    // The active document's drawings: [{id, name}], in the order they were made.
    Q_PROPERTY(QVariantList drawings READ drawings NOTIFY drawingsChanged)
    Q_PROPERTY(int sheetIndex READ sheetIndex WRITE setSheetIndex NOTIFY drawingChanged)
    Q_PROPERTY(int sheetCount READ sheetCount NOTIFY drawingChanged)
    // The drawing's sheets, in order (the sheet tabs): [{id, name}].
    Q_PROPERTY(QVariantList sheets READ sheets NOTIFY drawingChanged)
    Q_PROPERTY(QString sheetName READ sheetName NOTIFY drawingChanged)
    Q_PROPERTY(QSizeF sheetSize READ sheetSize NOTIFY drawingChanged) // mm
    Q_PROPERTY(QString sheetSizeName READ sheetSizeName NOTIFY drawingChanged)
    Q_PROPERTY(QStringList sheetSizeNames READ sheetSizeNames CONSTANT) // the standard sizes, then "Custom"
    Q_PROPERTY(QString sheetOrientation READ sheetOrientation NOTIFY drawingChanged) // "landscape" | "portrait"
    // The sheet's width and height in the drawing's units (`unit`: "mm" | "in").
    Q_PROPERTY(double sheetWidth READ sheetWidth NOTIFY drawingChanged)
    Q_PROPERTY(double sheetHeight READ sheetHeight NOTIFY drawingChanged)
    Q_PROPERTY(QString unit READ unit NOTIFY drawingChanged)
    Q_PROPERTY(QString sheetScale READ sheetScale NOTIFY drawingChanged) // "1:2"
    Q_PROPERTY(QStringList scaleChoices READ scaleChoices CONSTANT)
    Q_PROPERTY(QString projection READ projection NOTIFY drawingChanged) // "third" | "first"
    // [{id, name, kind ("base", "projected", "section", "detail", "auxiliary"), scale ("1:2"), ownScale, defaultScale
    // (the scale it takes without its own: the sheet's, its parent's, or twice its parent's for a detail), x, y,
    // width, height (the box in sheet mm, width 0 before it has lines), posX, posY, stale, missing, error, brokenRef
    // (an auxiliary view whose edge cannot be found in the model: why; "" none), showHidden, showTangent,
    // showCentreLines, parent ("" none), axis ("free", "x": moves along x only, "y": along y only, "along": along its
    // edge's normal), letter (a section's, detail's or auxiliary view's), showLabel, caption (its own text, "" the
    // default), defaultCaption, showScale, scaleDiffers, flip (a section, an auxiliary view), radius (a detail's
    // circle, drawing units), canMove (a base view: it can go to another sheet with the views made from it), canBreak
    // (it can be broken), breaks ([{axis ("x" | "y"), from, to}], view coordinates in drawing units), breakStyle
    // ("zigzag" | "straight"), breakGap (sheet mm)}]
    Q_PROPERTY(QVariantList views READ views NOTIFY sheetChanged)
    Q_PROPERTY(QString selectedView READ selectedView WRITE setSelectedView NOTIFY selectionChanged)
    Q_PROPERTY(QVariantMap selected READ selected NOTIFY selectionChanged) // the selected view's entry of `views`, {}
    Q_PROPERTY(bool busy READ busy NOTIFY progressChanged)
    Q_PROPERTY(int staleCount READ staleCount NOTIFY progressChanged) // views shown from older lines or none yet
    Q_PROPERTY(QString statusText READ statusText NOTIFY progressChanged)
    Q_PROPERTY(bool exporting READ exporting NOTIFY exportingChanged)
    // DXF exports write dimensions exploded into lines, arrowheads and text (false, the default: what a shop sends out)
    // or as DXF DIMENSION entities (true; not yet checked in other CAD programs): drawing::DxfOptions. Kept for the
    // session; the DXF button's menu sets it.
    Q_PROPERTY(
        bool dxfDimensionEntities READ dxfDimensionEntities WRITE setDxfDimensionEntities NOTIFY dxfOptionsChanged)
    // The view lists the drawings to open (drawings.open with more than one); cancelChoose() or openDrawing() ends it.
    Q_PROPERTY(bool choosing READ choosing NOTIFY choosingChanged)
    Q_PROPERTY(int revision READ revision NOTIFY sheetChanged)
    // ---- dimensions and annotations ----
    // The sheet's: [{id, kind ("linear", "diameter", "radius", "angular", "ordinate", "holeCallout", "note",
    // "surfaceFinish", "datum", "featureControl", "centreMark", "centreLine"), title ("Dimension 40", "Note"), view,
    // status ("ok" | "broken" | "pending"), reason, text (one line), x, y, width, height (its box, sheet mm)}]
    Q_PROPERTY(QVariantList annotations READ annotations NOTIFY sheetChanged)
    Q_PROPERTY(int brokenCount READ brokenCount NOTIFY sheetChanged)
    Q_PROPERTY(QString brokenText READ brokenText NOTIFY sheetChanged) // "2 dimensions need attention", "" none
    Q_PROPERTY(
        QStringList selectedAnnotations READ selectedAnnotations WRITE setSelectedAnnotations NOTIFY selectionChanged)
    // The one annotation selected, every field ({} for none or several): the entry of `annotations` (its text as
    // written there is "shown") and text (its own: a note's, or the value written instead of the measured one),
    // prefix, suffix, tolerance ("none" | "symmetric" | "deviation" | "limits" | "fit"), upper, lower (in the
    // drawing's units, or degrees for an angle), fit, roughness, process ("any" | "required" | "prohibited"), label,
    // characteristic (gdtNames' index), tolValue, diameterZone, modifier ("none" | "mmc" | "lmc"), datums [3], isValue
    // (a measured dimension), angle, unit ("mm" | "in" | "°"), decimals (its own, -1: the style's), tolDecimals (the
    // tolerance's own, -1: the value's), styleDecimals (the style's for its kind), lastGood (the value it last
    // measured, kept while broken, one line; "" none).
    Q_PROPERTY(QVariantMap annotation READ annotation NOTIFY selectionChanged)
    // The annotation tool in use ("" none), its title, what it asks for now, whether Enter finishes it now, whether it
    // waits for the note's text (toolTyping), and its options (the note's text, the finish, the datum letter and the
    // feature control frame: setToolOption).
    Q_PROPERTY(QString tool READ tool NOTIFY toolChanged)
    Q_PROPERTY(QString toolTitle READ toolTitle NOTIFY toolChanged)
    Q_PROPERTY(QString toolPrompt READ toolPrompt NOTIFY toolChanged)
    Q_PROPERTY(bool toolCanFinish READ toolCanFinish NOTIFY toolChanged)
    Q_PROPERTY(bool toolTyping READ toolTyping NOTIFY toolChanged)
    // The section, detail, auxiliary view and break tools: 0 picking the view, 1 the first point (an auxiliary view:
    // its edge, or the first of two points; a break: its first line), 2 the second (the radius; a break's second line),
    // 3 where the view goes; canFlip: Shift+F (flip()) turns the section or auxiliary view being placed, or the
    // selected one, round.
    Q_PROPERTY(int toolStage READ toolStage NOTIFY toolChanged)
    Q_PROPERTY(bool canFlip READ canFlip NOTIFY toolChanged)
    Q_PROPERTY(QVariantMap toolOptions READ toolOptions NOTIFY toolOptionsChanged)
    // [{id, title, icon, command}] the tools, in the toolbar's order.
    Q_PROPERTY(QVariantList tools READ tools CONSTANT)
    Q_PROPERTY(QStringList gdtNames READ gdtNames CONSTANT) // the characteristics, by Gdt order, in words
    // The drawing's dimension style: {standard ("iso" | "asme"), decimals, angleDecimals, textHeight, arrowLength, unit
    // (the drawing's: "mm" | "in")}.
    Q_PROPERTY(QVariantMap dimStyle READ dimStyle NOTIFY drawingChanged)
    // ---- the title block (drawing_titleblock.cpp) ----
    // The fields the sheet's title block template shows, in its order: [{key, label, value (the drawing's own text,
    // "" none), automatic (the text it shows without one, "" none), shown (the text on the sheet)}].
    Q_PROPERTY(QVariantList titleFields READ titleFields NOTIFY drawingChanged)
    // The revision rows, oldest first: [{index, rev, description, date, approved}].
    Q_PROPERTY(QVariantList revisions READ revisions NOTIFY drawingChanged)
    // The sheet's template: {id, name, sheetOwn (the sheet has one of its own), hasRevisions (the template has a
    // revision table), modified (edited: not the same as the listed template of its id)}.
    Q_PROPERTY(QVariantMap titleTemplate READ titleTemplate NOTIFY drawingChanged)
    // The templates to choose from: RayCAD's own and every library's titleblocks/*.titleblock.json (a later library
    // replaces an earlier one's of the same id): [{key, id, name, library, path, error ("" when it can be used)}].
    // Read on a worker by refreshTitleTemplates().
    Q_PROPERTY(QVariantList titleTemplates READ titleTemplates NOTIFY titleTemplatesChanged)
    // The library folders a template can be saved into (the writable ones): [{index, name, dir}].
    Q_PROPERTY(QVariantList templateFolders READ templateFolders NOTIFY titleTemplatesChanged)
    // Why the last template chosen could not be used ("" when it could).
    Q_PROPERTY(QString titleTemplateError READ titleTemplateError NOTIFY titleTemplatesChanged)
    Q_PROPERTY(bool titleTemplatesLoading READ titleTemplatesLoading NOTIFY titleTemplatesChanged)
    // ---- the template editor (drawing_template_edit.cpp) ----
    // The sheet's template as the editor shows it: {id, name, sheetOwn, width, height (the block, mm), origin {x, y}
    // (the block's lower-left corner on the sheet), region {x, y, width, height} (the sheet mm the canvas shows: the
    // block with the notes block and a revision table above it), sheetWidth, sheetHeight, margins {left, bottom,
    // right, top}, zones {on, size, textHeight, from ("topLeft" | "bottomRight")}, revisions {on, anchor ("aboveTitle"
    // | "topRight"), title, rowHeight, textHeight, maxRows, showEmpty}, notes {on, x, y, width, textHeight,
    // lineSpacing, frame}, cells [{index, title (its label, field or text: how the panel names it), x, y, width,
    // height, label, labelHeight, content ("field" | "text" | "symbol" | "image" | "none"), field, text, textHeight,
    // align ("left" | "centre" | "right"), thick, wrap, minTextHeight (0: none), image (its size: "40 x 20 px, 2 KB",
    // "" none)}]}; {} without a drawing.
    Q_PROPERTY(QVariantMap templateEdit READ templateEdit NOTIFY drawingChanged)
    // The fields a cell can show: [{key, label}] (the drawing's known fields, in the panel's order).
    Q_PROPERTY(QVariantList templateFieldChoices READ templateFieldChoices CONSTANT)
    // Why the last template edit was refused ("" when it was not): the strict reader's words.
    Q_PROPERTY(QString templateError READ templateError NOTIFY templateErrorChanged)

public:
    DrawingModel(AppContext* context, Session* session, QObject* parent = nullptr);
    ~DrawingModel() override;
    static DrawingModel* create(QQmlEngine* qml, QJSEngine* js);
    void setCommands(CommandCatalog* commands);

    bool isOpen() const { return drawing_.has_value(); }
    QString drawingId() const;
    QString name() const;
    QVariantList drawings() const { return drawingsList_; }
    int sheetIndex() const { return static_cast<int>(sheet_); }
    void setSheetIndex(int index);
    int sheetCount() const;
    QVariantList sheets() const;
    QString sheetName() const;
    QSizeF sheetSize() const;
    QString sheetSizeName() const;
    QStringList sheetSizeNames() const;
    QString sheetOrientation() const;
    double sheetWidth() const;
    double sheetHeight() const;
    QString unit() const;
    QString sheetScale() const;
    QStringList scaleChoices() const;
    QString projection() const;
    QVariantList views() const;
    QString selectedView() const { return selected_; }
    void setSelectedView(const QString& id);
    QVariantMap selected() const;
    bool busy() const;
    int staleCount() const { return staleCount_; }
    QString statusText() const;
    bool exporting() const { return exporting_; }
    bool choosing() const { return choosing_; }
    int revision() const { return revision_; }

    // ---- QML ----
    Q_INVOKABLE bool newFromPart();
    Q_INVOKABLE bool openDrawing(const QString& id);
    Q_INVOKABLE void chooseOpen(); // the view lists the drawings (choosing)
    Q_INVOKABLE void cancelChoose();
    Q_INVOKABLE void close();
    // The view whose box holds the sheet point (x, y) mm, "" none (the smallest box wins).
    Q_INVOKABLE QString viewAt(double x, double y) const;
    // Edits (each one undo step).
    Q_INVOKABLE bool moveView(const QString& id, double x, double y); // the anchor's new sheet point
    // hidden | tangent | centreLines | label (its label shown) | scaleNote (its scale written when not the sheet's)
    Q_INVOKABLE bool setViewOption(const QString& id, const QString& option, bool on);
    Q_INVOKABLE bool setViewScale(const QString& id, const QString& scale); // "1:2", "" the sheet's
    Q_INVOKABLE bool setSheetScale(const QString& scale);
    Q_INVOKABLE bool setSheetSize(const QString& name);                              // "A3", "ANSI B", ..., "Custom"
    Q_INVOKABLE bool setProjection(const QString& angle);                            // "third" | "first"
    Q_INVOKABLE bool addProjectedView(const QString& parentId, const QString& side); // right|left|top|bottom
    Q_INVOKABLE bool addIsoView();
    Q_INVOKABLE bool removeView(const QString& id);
    // ---- views and sheets (drawing_views.cpp) ----
    // The view's name, its letter (a section or detail: its name follows when it was the default), its label's
    // own text ("" the default), a section's direction, a detail's radius (drawing units).
    Q_INVOKABLE bool setViewName(const QString& id, const QString& name);
    Q_INVOKABLE bool setViewLetter(const QString& id, const QString& letter);
    Q_INVOKABLE bool setViewCaption(const QString& id, const QString& text);
    Q_INVOKABLE bool flipSection(const QString& id);
    Q_INVOKABLE bool setDetailRadius(const QString& id, double radius);
    // The grips of the selected section or detail view, on its parent (sheet mm): a cut line's end (0 or 1) to a
    // sheet point (kept horizontal or vertical unless `free`), a detail circle's centre to one, its radius through
    // one.
    Q_INVOKABLE bool moveCutEnd(const QString& id, int end, double x, double y, bool free);
    // A broken view's breaks (drawing_views.cpp): one added ("x": the view shortened along x, between upright lines;
    // "y": along y) from `from` to `to` (view coordinates in the drawing's units), one changed, one deleted; the break
    // lines' style ("zigzag" | "straight") and the gap between them (sheet mm). One undo step each, named after the
    // view ("Add Break to Front").
    Q_INVOKABLE bool addBreak(const QString& id, const QString& axis, double from, double to);
    Q_INVOKABLE bool setBreak(const QString& id, int index, double from, double to);
    Q_INVOKABLE bool removeBreak(const QString& id, int index);
    Q_INVOKABLE bool setBreakStyle(const QString& id, const QString& style);
    Q_INVOKABLE bool setBreakGap(const QString& id, double mm);
    Q_INVOKABLE bool moveDetailCircle(const QString& id, double x, double y);
    Q_INVOKABLE bool resizeDetailCircle(const QString& id, double x, double y);
    // Sheets: added after the last (the current sheet's size, scale and projection) and shown; renamed; deleted with
    // their views and annotations (never the last); moved to another place in the order. A base view goes to another
    // sheet with the views made from it and their annotations.
    Q_INVOKABLE bool addSheet();
    Q_INVOKABLE bool renameSheet(int index, const QString& name);
    Q_INVOKABLE bool removeSheet(int index);
    Q_INVOKABLE bool moveSheet(int index, int to);
    Q_INVOKABLE bool setSheetOrientation(const QString& orientation); // "landscape" | "portrait" (standard sizes)
    Q_INVOKABLE bool setSheetCustomSize(double width, double height); // drawing units; the size becomes Custom
    Q_INVOKABLE bool moveViewToSheet(const QString& id, int sheetIndex);
    // Exports (on a worker; the result in the banner and exportFinished).
    Q_INVOKABLE bool exportPdf(const QVariant& pathOrUrl);
    // The sheet shown; `allSheets`: every sheet, one file each, named after the path given with "-Sheet1",
    // "-Sheet2", ... before ".dxf". Dimensions as dxfDimensionEntities says.
    Q_INVOKABLE bool exportDxf(const QVariant& pathOrUrl, bool allSheets = false);
    bool dxfDimensionEntities() const { return dxfDimensionEntities_; }
    void setDxfDimensionEntities(bool entities);
    Q_INVOKABLE void chooseExportPdf(); // exportDialogRequested
    Q_INVOKABLE void chooseExportDxf(bool allSheets = false);
    Q_INVOKABLE bool print();
    // The files exportDxf(path, true) writes for this drawing.
    QStringList dxfSheetPaths(const QString& path) const;
    // What print() hands the PDF it wrote to: the system's PDF viewer (QDesktopServices::openUrl) unless replaced (a
    // test puts its own here, so no viewer opens). True when it was opened.
    using PdfOpener = std::function<bool(const QUrl& file)>;
    void setPdfOpener(PdfOpener opener) { pdfOpener_ = std::move(opener); }

    // ---- dimensions and annotations (drawing_annotate.cpp) ----
    QVariantList annotations() const;
    int brokenCount() const { return brokenCount_; }
    QString brokenText() const;
    QStringList selectedAnnotations() const { return selectedAnnotations_; }
    void setSelectedAnnotations(const QStringList& ids);
    QVariantMap annotation() const;
    QString tool() const { return tool_.name; }
    QString toolTitle() const;
    QString toolPrompt() const;
    bool toolCanFinish() const;
    bool toolTyping() const { return tool_.typing; }
    int toolStage() const;
    QVariantMap toolOptions() const { return toolOptions_; }
    QVariantList tools() const;
    QStringList gdtNames() const;
    QVariantMap dimStyle() const;

    // The annotation whose box holds the sheet point (x, y) within `toleranceMm`, "" none (the smallest box wins).
    Q_INVOKABLE QString annotationAt(double x, double y, double toleranceMm = 0) const;
    // A click selects one (`add`: Ctrl or Shift held, toggles it in the selection); "" clears.
    Q_INVOKABLE void selectAnnotation(const QString& id, bool add = false);
    Q_INVOKABLE void clearSelection();   // views and annotations
    Q_INVOKABLE bool selectNextBroken(); // the next annotation that needs attention, after the one selected
    Q_INVOKABLE bool moveAnnotation(const QString& id, double dx, double dy); // its text by (dx, dy) sheet mm
    Q_INVOKABLE bool removeAnnotations(const QStringList& ids);               // one undo step
    Q_INVOKABLE bool removeSelected(); // the selected annotations, else the selected view
    // One field of the selected annotation (the keys of `annotation`); one undo step.
    Q_INVOKABLE bool editAnnotation(const QString& id, const QString& field, const QVariant& value);
    Q_INVOKABLE bool setDimStyle(const QString& field, const QVariant& value);
    // The tools: start one (an id of `tools`; the same one again ends it), end it, and the sheet's input.
    Q_INVOKABLE bool startTool(const QString& name);
    Q_INVOKABLE void cancelTool();                // Esc: drops the picks; with none, ends the tool
    Q_INVOKABLE bool finishTool();                // Enter
    Q_INVOKABLE bool reattach(const QString& id); // picks the references of a (broken) annotation again
    Q_INVOKABLE void setToolOption(const QString& key, const QVariant& value);
    // Sheet points (mm) under the pointer: toolHover shows the snap and the preview; toolClick picks or places.
    Q_INVOKABLE void toolHover(double x, double y, double toleranceMm);
    Q_INVOKABLE void toolClick(double x, double y, double toleranceMm);
    // A drag of an annotation's text: its preview moved by (dx, dy) sheet mm; endDragPreview drops it.
    Q_INVOKABLE void dragPreview(const QString& id, double dx, double dy);
    Q_INVOKABLE void endDragPreview();

    // ---- the title block (drawing_titleblock.cpp) ----
    QVariantList titleFields() const;
    QVariantList revisions() const;
    QVariantMap titleTemplate() const;
    QVariantList titleTemplates() const;
    QVariantList templateFolders() const;
    QString titleTemplateError() const { return titleTemplateError_; }
    bool titleTemplatesLoading() const { return templatesLoading_; }
    // A field's text ("" makes it automatic again where it can be); one undo step "Edit Title Block <its label>".
    Q_INVOKABLE bool setTitleField(const QString& key, const QString& text);
    // Revision rows: one added after the last (the next letter, today's date), one field of one changed (rev,
    // description, date, approved), one deleted; one undo step each ("Add Revision B", "Edit Revision B", ...).
    Q_INVOKABLE bool addRevision();
    Q_INVOKABLE bool editRevision(int index, const QString& field, const QString& text);
    Q_INVOKABLE bool removeRevision(int index);
    // Reads the templates of the libraries again (a worker; titleTemplatesChanged when done).
    Q_INVOKABLE void refreshTitleTemplates();
    // Uses a template of `titleTemplates` (its key): its file is read again and checked; a bad file is refused with
    // what is wrong (titleTemplateError) and the drawing keeps its own copy. `sheetOnly`: only the sheet shown gets
    // it; else the whole drawing (the sheets' own templates are dropped). One undo step.
    Q_INVOKABLE bool useTitleTemplate(const QString& key, bool sheetOnly);
    // Writes the sheet's template, named `name`, to <folder>/titleblocks/<id>.titleblock.json (folder: an index of
    // templateFolders; the id made from the name). An existing file is replaced only with `replace`.
    Q_INVOKABLE bool saveTitleTemplate(const QString& name, int folder, bool replace);
    Q_INVOKABLE QString titleTemplatePath(const QString& name, int folder) const;
    Q_INVOKABLE bool titleTemplateFileExists(const QString& name, int folder) const;
    // What of the title block is at sheet point (x, y) mm: {field} for a cell or a notes line, {revision: index} for
    // a row of the revision table, {} for nothing.
    Q_INVOKABLE QVariantMap titleCellAt(double x, double y) const;

    // ---- the template editor (drawing_template_edit.cpp) ----
    // Each edit changes the sheet's template (its own, else the drawing's, the sheets' own kept) through
    // drawing.titleblock.template: one undo step named after what changed ("Move Template Cell Title", "Edit Template
    // Cell Title: Wrap", "Edit Template: Block Width"). The template is checked as strictly as a file first: a
    // refused edit changes nothing and says why (templateError). Edits made quickly one after another each build on
    // the one before, also while it is still on its way. Cell coordinates are mm from the block's lower-left corner.
    // A cell added where there is room (30 x 10 mm, else at the corner); its index, -1 when it could not be.
    Q_INVOKABLE int addTemplateCell();
    Q_INVOKABLE bool removeTemplateCell(int index);
    // A cell moved or resized (kept in the block, at least 2 mm and room for its label).
    Q_INVOKABLE bool setTemplateCellRect(int index, double x, double y, double width, double height);
    // Where a cell being dragged goes: `edges` "move" (the whole cell) or the edges being dragged ("l", "r", "b", "t",
    // any of them: "lb", "rt", ...). Each moving edge snaps to another cell's edge or the block's within `tolerance`
    // mm, else to the 1 mm grid; the cell stays in the block. {x, y, width, height}.
    Q_INVOKABLE QVariantMap snapTemplateRect(int index, double x, double y, double width, double height,
                                             const QString& edges, double tolerance) const;
    // The cell at block point (x, y), the smallest; -1 none.
    Q_INVOKABLE int templateCellAt(double x, double y) const;
    // One property of a cell: label, labelHeight, content ("field" | "text" | "symbol" | "none"; a picture comes
    // with setTemplateCellImage), field, text, textHeight, align, thick, wrap, minTextHeight, clearImage.
    Q_INVOKABLE bool setTemplateCell(int index, const QString& key, const QVariant& value);
    // The block and the rest: width, height, margins.left|bottom|right|top, zones.on|size|textHeight|from,
    // revisions.on|anchor|title|rowHeight|textHeight|maxRows|showEmpty,
    // notes.on|x|y|width|textHeight|lineSpacing|frame.
    Q_INVOKABLE bool setTemplateValue(const QString& key, const QVariant& value);
    // A cell's picture from a PNG or JPEG file (at most 512 KB; it must decode): the cell shows it instead of text.
    Q_INVOKABLE bool setTemplateCellImage(int index, const QVariant& pathOrUrl);
    // Asks the view for a picture file for the cell (templateImageRequested: the view's file dialog).
    Q_INVOKABLE void chooseTemplateCellImage(int index);
    Q_INVOKABLE void clearTemplateError();
    QVariantMap templateEdit() const;
    QVariantList templateFieldChoices() const;
    QString templateError() const { return templateError_; }
    // The sheet's title block alone (no views, no annotations) composed with the template as it is now: what the
    // editor's canvas draws.
    std::shared_ptr<const drawing::SheetGraphics> templateGraphics() const;

    // ---- C++ (the sheet item, tests) ----
    std::shared_ptr<const drawing::SheetGraphics> graphics() const { return graphics_; }
    const drawing::Drawing* drawing() const; // in the document's current state
    const drawing::Sheet* sheet() const;
    QString commandReason(const QString& id) const;
    bool runCommand(const QString& id);
    // The snap the pointer is on while a tool is active (nullopt none), and the annotation being placed or dragged
    // as it would be drawn (null none; `previewOf` the annotation it stands for, which is then not drawn itself).
    const std::optional<api::drawing::PickCandidate>& snap() const { return snap_; }
    std::shared_ptr<const drawing::SheetGraphics> preview() const { return preview_; }
    std::optional<drawing::AnnotationId> previewOf() const { return previewOf_; }
    // Whether a pick or a commit of the tool is still on its way (tests wait for none).
    bool toolBusy() const;
    // The view tools (section, detail; drawing_views.cpp): Ctrl held frees a cut line from horizontal and vertical;
    // whether a press dragged and released clicks where it is released (a detail's radius).
    void setToolFree(bool free);
    bool toolTakesDrag() const;
    // Shift+F: the section being placed, or the selected section view, looks the other way.
    bool canFlip() const;
    Q_INVOKABLE void flip();
    // The grips of the selected section or detail view, on its parent, and of the one selected linear dimension (its
    // dimension line: DimLine, on the line a quarter of its length from the end farther from the text), in sheet mm;
    // what dragging one to a sheet point makes (the sheet item draws it while dragging), and the edit on release (one
    // undo step: a dimension line's new Annotation::lineOffset, its text riding on it).
    struct Grip {
        enum class Kind : std::uint8_t {
            CutA,
            CutB,
            DetailCentre,
            DetailRim,
            DimLine,
            BreakFrom, // a broken view's break line (View::breaks[index].from or .to)
            BreakTo
        } kind = Kind::CutA;
        drawing::ViewId view;
        Vec2 at{};
        std::optional<drawing::AnnotationId> annotation; // DimLine
        int index = -1;                                  // BreakFrom, BreakTo: which break
    };
    struct GripShape {
        bool circle = false;
        Vec2 a{}, b{}; // the cut line
        Vec2 centre{}; // the circle
        double radius = 0;
    };
    std::vector<Grip> grips() const;
    std::optional<GripShape> gripPreview(const Grip& grip, Vec2 sheetPoint, bool free) const;
    bool dropGrip(const Grip& grip, Vec2 sheetPoint, bool free);

signals:
    void openChanged();
    void drawingChanged();
    void drawingsChanged();
    void sheetChanged();
    void selectionChanged();
    void progressChanged();
    void exportingChanged();
    void dxfOptionsChanged();
    void choosingChanged();
    // kind "pdf" | "dxf": the view opens a save dialog in `folder` with `name`.
    void exportDialogRequested(const QString& kind, const QUrl& folder, const QString& name);
    void exportFinished(bool ok, const QString& path, const QString& message);
    void toolChanged();
    void toolOptionsChanged();
    void snapChanged();
    void previewChanged();
    // A double-click on an annotation: the view focuses its first field.
    void editRequested(const QString& id);
    // A double-click on the title block: the view opens the title block panel at that field (or revision row, -1
    // none).
    void titleEditRequested(const QString& field, int revision);
    void titleTemplatesChanged();
    void templateErrorChanged();
    // chooseTemplateCellImage: the view opens a file dialog for a PNG or JPEG and gives it to setTemplateCellImage.
    void templateImageRequested(int index, const QUrl& folder);

private:
    // What a refresh made on a worker: the sheet, what it was made from (the snapshot picks and previews use), and
    // the views whose lines are still to make.
    struct Refreshed {
        drawing::SheetGraphics graphics;
        drawing::SheetState sheetState; // composeSheet's input: the views' geometry, the annotations resolved
        doc::DocStatePtr state;
        doc::BuildResultPtr build;
        drawing::DrawingId drawingId;
        std::size_t sheetIndex = 0;
        struct Missing {
            drawing::ViewId view;
            drawing::ViewInput input;
            Hash256 key;
        };
        std::vector<Missing> missing;
    };
    // A pick made on a worker: the candidates there, the one the tool takes and its references.
    struct Picked {
        std::vector<api::drawing::PickCandidate> candidates;
        std::optional<api::drawing::PickCandidate> chosen;
        std::optional<drawing::GeomRef> ref, centre;
        std::string error; // the chosen one could not be referenced: why
    };
    // One pick of the tool in use: a model element (its candidate and reference) or a free point.
    struct ToolPick {
        std::optional<api::drawing::PickCandidate> candidate;
        drawing::GeomRef ref;    // as picked
        drawing::GeomRef centre; // a circle or arc: its centre (dimensions measure to it); else `ref`
        Vec2 at{};               // sheet mm
        drawing::ViewId view;
    };
    struct ToolState {
        QString name;                                  // "" none
        std::optional<drawing::AnnotationId> reattach; // picking this annotation's references again
        std::vector<ToolPick> picks;
        bool leadersDone = false;   // a note: Enter ended its leaders
        bool typing = false;        // a note: placed, its text being typed
        Vec2 textAt{};              // a note being typed: where its text goes
        std::optional<Vec2> cursor; // the pointer's last sheet point
        // The view tools: the view picked (stage 1 on), the cut line's ends or the circle's centre (a) and radius
        // (parent view coordinates, model mm), and whether the section looks the other way than placed.
        int stage = 0; // 0 the parent, 1 the first point, 2 the second point (the radius), 3 where it goes
        std::optional<drawing::ViewId> parent;
        Vec2 a{}, b{};
        double radius = 0;
        bool flipped = false;
        std::optional<naming::TopoRef> edgeRef; // an auxiliary view: the model edge picked (a and b its ends)
    };
    struct PendingClick {
        Vec2 at{};
        bool finish = false; // Enter, queued after the clicks before it
        bool free = false;   // Ctrl was held at the click (a cut line at any angle), whatever it is when it is applied
        std::shared_ptr<const Picked> picked;
    };
    api::IApp* app() const;
    doc::Document* liveDoc() const;
    void attach();
    void detach();
    void onDocument();
    void updateDrawingsList();
    void scheduleRefresh();
    void refresh();
    void applyRefresh(std::shared_ptr<const Refreshed> r);
    void cancelJobs();
    // `done`, when given, hears whether the action ran (on the UI thread).
    bool runEdit(const std::string& action, const std::string& argsJson, const QString& label = QString(),
                 std::function<void(bool)> done = {});
    bool setDrawing(const drawing::Drawing& d, const QString& label);
    QString viewName(const QString& id) const;
    // drawing_annotate.cpp
    void endTool();
    void toolUpdated();
    void startPick(PendingClick* click, Vec2 at, double toleranceMm);
    void processClicks();
    void applyClick(const PendingClick& click);
    bool applyFinish();
    void requestPreview();
    // `clear`: its text placed clear of the views, other annotations and the title block first
    // (api::drawing::placeText), on a worker.
    void runPreview(const drawing::Annotation& a, std::optional<drawing::AnnotationId> standsFor, bool clear = false);
    std::optional<drawing::Annotation> buildAnnotation(Vec2 textAt, QString* why) const;
    void commitAnnotation(const drawing::Annotation& a, bool edit, const QString& verb, bool clear = false);
    // Whether a new annotation whose text a click put at `at` has it placed clear instead: the click is on its view's
    // box (on the part); not a note, centre mark or line, nor a re-attach.
    bool placesClear(const drawing::Annotation& a, Vec2 at) const;
    std::optional<drawing::ViewId> viewFor(Vec2 sheetPoint) const;
    const drawing::Annotation* findAnnotationById(const QString& id) const;
    QString annotationTitle(const drawing::Annotation& a, const std::string& text) const;
    void updateAnnotationState();
    // The selected linear dimension's line grip (drawing_annotate.cpp), what dragging it shows, and the edit.
    std::optional<Grip> dimLineGrip() const;
    std::optional<GripShape> dimLinePreview(const Grip& grip, Vec2 at) const;
    bool dropDimLine(const Grip& grip, Vec2 at);
    // The annotation with its text moved by (dx, dy) sheet mm; one with a line offset takes its line along across.
    drawing::Annotation textMoved(const drawing::Annotation& a, double dx, double dy) const;
    drawing::View* findViewIn(drawing::Drawing& d, const QString& id) const;
    QVariantMap viewEntry(const drawing::PlacedView& placed) const;
    // drawing_views.cpp
    bool isViewTool() const;
    bool startViewTool(const QString& name);
    void defaultBreakAxis();                  // the break tool's axis: across the view's longer side
    drawing::BreakAxis toolBreakAxis() const; // toolOptions' "breakAxis"
    QString viewToolPrompt() const;
    void viewToolHover(Vec2 at, double toleranceMm);
    void applyViewClick(const PendingClick& click);
    void viewToolPreview();
    std::optional<drawing::View> buildToolView(Vec2 at) const;
    const drawing::PlacedView* placedView(const drawing::ViewId& id) const;
    std::optional<Vec2> toParent(const drawing::ViewId& parent, Vec2 sheetPoint) const; // sheet -> view coords
    std::optional<Vec2> toSheet(const drawing::ViewId& parent, Vec2 viewPoint) const;   // view coords -> sheet
    bool editView(const QString& id, const std::function<bool(drawing::View&)>& change, const QString& label);
    void syncSheet(); // the sheet shown follows its id through edits, undo and redo
    bool startExport(const QString& kind, const QString& path, bool openAfter);
    void showMessage(const QString& text, bool error);
    QString exportFolder() const;
    QString baseFileName() const;

    QPointer<AppContext> context_;
    QPointer<Session> session_;
    QPointer<CommandCatalog> commands_;
    std::string docId_;
    doc::Document* doc_ = nullptr;
    int listener_ = 0;
    std::uint64_t docGeneration_ = 0;
    QVariantList drawingsList_;

    std::optional<drawing::DrawingId> drawing_;
    std::size_t sheet_ = 0;
    std::optional<drawing::SheetId> sheetId_;   // the sheet shown, by id
    std::optional<drawing::SheetId> showSheet_; // a sheet just added: shown once it is in the document
    QString pendingSelect_;                     // a view just added: selected once it is on the sheet
    bool toolFree_ = false;                     // Ctrl held: a cut line at any angle
    QString selected_;
    std::shared_ptr<api::drawing::ViewCache> cache_;
    std::shared_ptr<const drawing::SheetGraphics> graphics_;
    int revision_ = 0;
    int staleCount_ = 0;
    std::map<Hash256, std::string> failed_; // view input keys whose geometry could not be made: why

    JobHandle<std::shared_ptr<const Refreshed>> refreshJob_;
    std::uint64_t refreshSerial_ = 0;
    bool refreshAgain_ = false;
    QTimer refreshTimer_;
    struct ViewJob {
        JobHandle<drawing::ViewGeometryPtr> job;
        drawing::ViewId view;
        std::uint64_t serial = 0;
    };
    std::map<Hash256, ViewJob> viewJobs_;
    std::uint64_t viewSerial_ = 0;

    bool exporting_ = false;
    bool dxfDimensionEntities_ = false;
    bool choosing_ = false;
    JobHandle<QString> exportJob_;
    QString lastExportFolder_;
    PdfOpener pdfOpener_; // empty: QDesktopServices::openUrl

    // Dimensions and annotations.
    std::shared_ptr<const Refreshed> shown_; // what graphics_ was made from (the snapshot picks are made on)
    QStringList selectedAnnotations_;
    int brokenCount_ = 0;
    ToolState tool_;
    QVariantMap toolOptions_;
    std::deque<std::unique_ptr<PendingClick>> clicks_; // in order; each picked on a worker
    std::uint64_t toolSerial_ = 0;                     // a new tool (or Esc) drops the picks on their way
    JobHandle<std::shared_ptr<const Picked>> hoverJob_;
    std::uint64_t hoverSerial_ = 0;
    std::optional<api::drawing::PickCandidate> snap_;
    std::shared_ptr<const drawing::SheetGraphics> preview_;
    std::optional<drawing::AnnotationId> previewOf_;
    JobHandle<std::shared_ptr<const drawing::SheetGraphics>> previewJob_;
    std::uint64_t previewSerial_ = 0;
    bool previewBusy_ = false;
    // A dragged annotation's preview stays until the sheet shows it moved there (or a moment passes).
    std::optional<std::pair<drawing::AnnotationId, Vec2>> pendingMove_;
    int commitsPending_ = 0;

    // The title block's templates (drawing_titleblock.cpp).
    struct TemplateEntry {
        QString key, id, name, library, path, error;
        std::optional<drawing::TitleTemplate> value;
    };
    QString fieldLabel(const std::string& key) const;
    std::optional<drawing::TitleTemplate> loadTemplate(const TemplateEntry& e, QString* error) const;
    std::vector<TemplateEntry> templates_;
    QString titleTemplateError_;
    bool templatesLoading_ = false;
    JobHandle<std::vector<TemplateEntry>> templatesJob_;
    std::uint64_t templatesSerial_ = 0;

    // The template editor (drawing_template_edit.cpp): an edit of the sheet's template (`change` returns false for
    // no change), checked and run as one undo step named `label`. Edits on their way: the template the last one sent
    // (the next builds on it) and how many there are.
    bool editTemplate(const std::function<bool(drawing::TitleTemplate&)>& change, const QString& label);
    const drawing::TitleTemplate* editedTemplate() const; // the one the next edit builds on (null: no drawing)
    QString templateCellTitle(const drawing::TitleTemplate& t, std::size_t index) const;
    void setTemplateError(const QString& text);
    QString templateError_;
    std::optional<drawing::TitleTemplate> templateSent_;
    int templateEditsPending_ = 0;
};

} // namespace ray::ui
