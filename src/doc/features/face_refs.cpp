// Lists of face references (face_refs.h).
#include "face_refs.h"

#include <algorithm>
#include <set>
#include <utility>

namespace ray::doc::features {

std::string faceListSchema(std::string_view description)
{
    return R"({"type":"array","minItems":1,"items":)" + topoRefSchema() + R"(,"description":")" +
           std::string(description) + R"("})";
}

Result<std::vector<naming::TopoRef>> readFaceRefs(const PropsReader& r, std::string_view key)
{
    const json::Value* list = r.find(key);
    if (list == nullptr || !list->isArray() || list->asArray().empty()) {
        return r.error(key, "must list at least one face");
    }
    std::vector<naming::TopoRef> out;
    for (std::size_t i = 0; i < list->asArray().size(); ++i) {
        const std::string field = std::string(key) + "[" + std::to_string(i) + "]";
        auto ref = topoRefFromJson(r, list->asArray()[i], field);
        if (!ref) {
            return tl::unexpected(ref.error());
        }
        if (ref->kind != kernel::SubKind::Face) {
            return r.error(field, std::string("must be a face, not a ") + subKindName(ref->kind));
        }
        if (!out.empty() && ref->body != out.front().body) {
            return r.error(field, "is on another body; every face must be on one body");
        }
        out.push_back(std::move(*ref));
    }
    return out;
}

Result<ResolvedFaces> resolveFaceRefs(RebuildContext& ctx, const std::vector<naming::TopoRef>& refs,
                                      const std::string& where, std::string_view noun)
{
    ResolvedFaces out;
    std::set<kernel::SubId> faces;
    std::vector<std::string> broken;
    const std::size_t n = refs.size();
    const auto which = [&](std::size_t i) {
        return n == 1 ? "the " + std::string(noun)
                      : std::string(noun) + " " + std::to_string(i + 1) + " of " + std::to_string(n);
    };
    for (std::size_t i = 0; i < n; ++i) {
        Result<naming::Resolved> answer = ctx.resolver.resolve(refs[i], ctx.job.cancel);
        if (!answer) {
            return tl::unexpected(std::move(answer.error()));
        }
        const naming::Resolved& r = *answer;
        if (!r.usable()) {
            broken.push_back(r.state == naming::ResolveState::Repaired
                                 ? which(i) + " could not be found exactly; a likely match was found (" + r.reason +
                                       "): confirm it in the reference review, or pick the face again"
                                 : which(i) + " no longer exists" +
                                       (r.reason.empty() ? std::string() : " (" + r.reason + ")") +
                                       ": pick it again or remove it");
            continue;
        }
        for (const kernel::SubId& e : r.elements) {
            if (e.kind != kernel::SubKind::Face) {
                return failed(ErrorCode::ReferenceBroken, where + ": " + which(i) +
                                                              " now resolves to something that "
                                                              "is not a face.");
            }
            faces.insert(e);
        }
        if (r.state == naming::ResolveState::Split) {
            out.warnings.push_back(where + ": " + which(i) + " was split by an earlier change; all " +
                                   std::to_string(r.elements.size()) + " pieces are used.");
        } else if (r.state == naming::ResolveState::Merged) {
            out.warnings.push_back(where + ": " + which(i) + " changed shape; the whole face is used.");
        } else if (r.state == naming::ResolveState::Repaired) {
            out.warnings.push_back(where + ": " + which(i) + " uses a repair the user confirmed.");
        }
    }
    if (!broken.empty()) {
        std::string message = where + ": ";
        for (std::size_t i = 0; i < broken.size(); ++i) {
            message += (i ? "; " : "") + broken[i];
        }
        return failed(ErrorCode::ReferenceBroken, message + ".");
    }
    out.faces.assign(faces.begin(), faces.end());
    return out;
}

} // namespace ray::doc::features
