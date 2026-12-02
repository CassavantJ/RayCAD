// The JSON form of the drawings (2D drawings, feature-gaps.md 2.4), private to src/doc: the stored drawing objects
// (state.cpp writes and reads them with the snapshot) and the arguments of the drawing.* commands
// (drawing_commands.cpp). The model is src/drawing's ray_drawing/model.h.
//
// Stored objects (canonical JSON; the manifest lists them by hash, in order, as "drawings":["<hash>"...], only when
// the document has drawings):
//   Drawing {"fields":{"<key>":"<text>"...},"id","name","schema":1,"sheets":[Sheet...],"units":"metric"|"inch"}
//   Sheet   {"id","name","orientation":"landscape"|"portrait","projection":"third"|"first","scale":[num,den],
//            "size":"A4"|"A3"|"A2"|"A1"|"A0"|"ANSI A"|...|"ANSI E"|"custom","views":[View...],
//            "width"?,"height"? (custom only, mm)}
//   View {"bodies":["<uuid>"...],"centreLines":true,"hidden":false,"id","kind":"base"|"projected"|"section"|"detail"|
//            "auxiliary","label":"","name","position":[x,y],"tangent":true,
//            "orient"?:"front"|"back"|"top"|"bottom"|"left"|"right"|"iso"|"custom" (base),
//            "dir"?:[x,y,z],"up"?:[x,y,z] (custom), "parent"?:"<uuid>" (all but base),
//            "side"?:"right"|"left"|"top"|"bottom" (projected), "scale"?:[num,den],
//            "cut"?:[[x,y],[x,y]],"flip"?:false (section), "detailCentre"?:[x,y],"detailRadius"? (detail),
//            "edge"?:[[x,y],[x,y]],"edgeRef"?:TopoRef (an edge),"flip"?:false (auxiliary: its edge on the parent as
//            last seen, the model edge it follows when it was picked from one),
//            "breaks"?:[{"axis":"x"|"y","from","to"}...] (a broken view, all but a detail; only when it has some),
//            "breakStyle"?:"straight" (when not "zigzag"), "breakGap"? (sheet mm, when not 5),
//            and only when not the default: "showLabel":true|false, "caption":"<text>", "showScale":false}
//   Drawing also "dimStyle"?: {"angleDecimals":1,"arrow":"filled"|"open"|"oblique"|"dot","arrowLength":3,
//            "baselineSpacing":7,"decimals":2,"extensionGap":1,"extensionOvershoot":2,"placement":"above"|"inline",
//            "standard":"iso"|"asme","textHeight":3.5,"unidirectional":false} (written only when not the default
//            DimStyle; members missing take the default), and Sheet "annotations"?: [Annotation...] (only when any):
//   Annotation {"id","kind":"linear"|"diameter"|"radius"|"angular"|"ordinate"|"holeCallout"|"note"|"surfaceFinish"|
//            "datum"|"featureControl"|"centreMark"|"centreLine","refs":[Ref...],"textPos":[x,y] (sheet mm from the
//            view's position),"view":"<uuid>", and only when not the default: "text","prefix","suffix",
//            "tolerance":{"kind":"symmetric"|"deviation"|"limits"|"fit","upper":0,"lower":0,"fit"?:"H7",
//            "decimals"?:3}, "decimals":3 (its own decimal places, 0 to 8), "lineOffset":12.5 (a linear dimension's
//            line apart from its text, sheet mm from its first extension line's origin),
//            "dir":"vertical"|"aligned","arrangement":"baseline"|"chain","roughness" (Ra, um),
//            "process":"removalRequired"|"removalProhibited","label","characteristic" (feature control: "position",
//            "flatness", ... model.h Gdt in lower camel case),"tolValue","diameterZone":true,"modifier":"mmc"|"lmc",
//            "datums":["A",...], "lastGood":["<text as written>",...] (its last value while Broken, model.h)}
//   Ref  {"point":"edge"|"start"|"end"|"mid"|"centre","ref":TopoRef (naming.h's JSON form, an edge or a vertex)},
//        {"point":...,"section":{"faces":[TopoRef of a face, ...],"kind":"edge"|"vertex","name":"<64 hex>",
//        "ordinal":n,"siblings":n}} (a section's cut element, model.h SectionRef: an edge from one face, a vertex
//        from two or more, of one body; ordinal 0 when siblings is 1, else 1 to siblings) or
//        {"free":[x,y]} (sheet mm from the view's position; notes, surface finish, datum and feature control only)
//   Title block (only when set): Drawing "titleBlock"?: Template (the drawing's template, a copy), Sheet
//        "titleBlock"?: Template (a sheet's own), Drawing "revisions"?: [{"approved","date","description","rev"}...]
//        (the revision rows, oldest first; only when there are some). Template is ray_drawing/titleblock.h's JSON form,
//        read as strictly as a template file (an unknown key in it is an error, not kept).
// Unknown keys of a drawing, sheet, view, annotation or dimension style are kept (their extraJson) and written back;
// command arguments use the same form. Reading checks what makes a drawing usable: unique ids, a parent on the same
// sheet for every view that needs one, no view its own ancestor, scales of whole numbers from 1 to 1000, finite
// numbers, each annotation on a view of its sheet with the references its kind needs.
#pragma once

#include "../json.h"

#include <ray/document.h>
#include <ray_drawing/model.h>

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace ray::doc::drawingjson {

json::Value toJson(const drawing::Drawing&);
json::Value toJson(const drawing::View&);
json::Value toJson(const drawing::Annotation&);
// `where` names the source in messages: "drawing <hash>" (FormatError) or a command name (InvalidArgument, `args`).
Result<drawing::Drawing> readDrawing(const json::Value&, const std::string& where, bool args);
Result<drawing::View> readView(const json::Value&, const std::string& where, bool args);
// An annotation on its own (its references counted for its kind; its view is checked by checkDrawing).
Result<drawing::Annotation> readAnnotation(const json::Value&, const std::string& where, bool args);
// An annotation's "lastGood": at most 64 strings of at most 2000 bytes.
Result<std::vector<std::string>> readLastGood(const json::Value&, const std::string& where, bool args);
// The whole drawing's consistency (ids, parents, cycles); the error names the view.
Status checkDrawing(const drawing::Drawing&, const std::string& where, bool args);
// A title block template (ray_drawing/titleblock.h's form; FormatTooNew for a newer one) and a revision row.
json::Value toJson(const drawing::TitleTemplate&);
json::Value toJson(const drawing::Revision&);
Result<drawing::TitleTemplate> readTitleBlock(const json::Value&, const std::string& where, bool args);
Result<drawing::Revision> readRevision(const json::Value&, const std::string& where, bool args);

// The drawing objects of `set` appended to `objects` and the manifest member that lists them; nothing for none.
std::vector<json::Member> writeDrawings(const std::shared_ptr<const drawing::DrawingSet>& set,
                                        std::vector<std::pair<Hash256, std::string>>& objects);
// Reads them back: null when the manifest has no "drawings".
Result<std::shared_ptr<const drawing::DrawingSet>>
readDrawings(const json::Value& manifest, const std::function<Result<std::string>(const Hash256&)>& object);

} // namespace ray::doc::drawingjson
