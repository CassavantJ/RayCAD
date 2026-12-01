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
//   View {"bodies":["<uuid>"...],"centreLines":true,"hidden":false,"id","kind":"base"|"projected"|"section"|"detail",
//            "label":"","name","position":[x,y],"tangent":true,
//            "orient"?:"front"|"back"|"top"|"bottom"|"left"|"right"|"iso"|"custom" (base),
//            "dir"?:[x,y,z],"up"?:[x,y,z] (custom), "parent"?:"<uuid>" (all but base),
//            "side"?:"right"|"left"|"top"|"bottom" (projected), "scale"?:[num,den],
//            "cut"?:[[x,y],[x,y]],"flip"?:false (section), "detailCentre"?:[x,y],"detailRadius"? (detail)}
// Unknown keys of a drawing, sheet or view are kept (their extraJson) and written back; command arguments use the
// same form. Reading checks what makes a drawing usable: unique ids, a parent on the same sheet for every view that
// needs one, no view its own ancestor, scales of whole numbers from 1 to 1000, finite numbers.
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
// `where` names the source in messages: "drawing <hash>" (FormatError) or a command name (InvalidArgument, `args`).
Result<drawing::Drawing> readDrawing(const json::Value&, const std::string& where, bool args);
Result<drawing::View> readView(const json::Value&, const std::string& where, bool args);
// The whole drawing's consistency (ids, parents, cycles); the error names the view.
Status checkDrawing(const drawing::Drawing&, const std::string& where, bool args);

// The drawing objects of `set` appended to `objects` and the manifest member that lists them; nothing for none.
std::vector<json::Member> writeDrawings(const std::shared_ptr<const drawing::DrawingSet>& set,
                                        std::vector<std::pair<Hash256, std::string>>& objects);
// Reads them back: null when the manifest has no "drawings".
Result<std::shared_ptr<const drawing::DrawingSet>>
readDrawings(const json::Value& manifest, const std::function<Result<std::string>(const Hash256&)>& object);

} // namespace ray::doc::drawingjson
