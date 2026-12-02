// The last good values of broken dimensions (ray_api/drawing.h, "The last good value of a broken dimension"), kept
// without an undo step of their own.
//
// After a step (AppImpl::execute, commit, or a redo to the top of the undo stack) the document waits for the rebuild
// of its new state. When the build of that state is published (the document's listener, lastGoodBuilt), a job works
// out on a worker what the step did to the last good values of every annotation of every drawing
// (api::drawing::lastGoodAmendment, comparing with the state the step started from, rebuilt when its build was never
// published). Back on the UI thread, if the document is still at that step with nothing to redo, the result is folded
// into the step (Document::amendTop) and journalled as an Amend record, so a recovery replays to the same state; one
// undo then goes back to the state before the step, with its own last values.
// A newer step, an undo, or closing the document cancels the wait and its job. Opening or recovering a document adds
// nothing (no step), a document without drawings is never looked at, and nothing is folded in when nothing changes.
#include "app_impl.h"

#include <ray_api/drawing.h>

namespace ray::api::detail {

void AppImpl::lastGoodStep(DocEntry& entry, doc::DocStatePtr before, doc::BuildResultPtr beforeBuild, bool fresh)
{
    DocEntry::LastGoodWait& wait = entry.lastGood;
    wait.job.cancel(); // a newer step supersedes the wait of the one before
    wait = DocEntry::LastGoodWait{};
    doc::Document& d = *entry.od.document;
    const doc::DocStatePtr after = d.state();
    const bool drawings = after && after->drawings && !after->drawings->drawings.empty();
    if (!fresh || !before || !drawings || d.undoCount() == 0 || d.redoCount() != 0) {
        return;
    }
    wait.before = std::move(before);
    wait.beforeBuild = std::move(beforeBuild);
    wait.after = after;
    wait.serial = ++lastGoodSerial_;
    lastGoodBuilt(entry); // in case the build is there already
}

void AppImpl::lastGoodBuilt(DocEntry& entry)
{
    DocEntry::LastGoodWait& wait = entry.lastGood;
    if (!wait.after || wait.running || !entry.od.document) {
        return;
    }
    doc::Document& d = *entry.od.document;
    if (d.state() != wait.after || d.builtState() != wait.after) {
        return;
    }
    const doc::BuildResultPtr afterBuild = d.build();
    if (!afterBuild) {
        return;
    }
    wait.running = true;
    const doc::DocStatePtr before = wait.before;
    const doc::BuildResultPtr beforeBuild = wait.beforeBuild;
    const doc::DocStatePtr after = wait.after;
    const std::shared_ptr<doc::IRebuilder> rebuilder = entry.rebuilder;
    wait.job = runJob<std::optional<doc::Command>>(
        JobInfo{"Keep last dimension values", JobPriority::Normal, false},
        [before, beforeBuild, after, afterBuild, rebuilder](JobContext& ctx) -> Result<std::optional<doc::Command>> {
            doc::BuildResultPtr old = beforeBuild;
            if (!old) {
                // The state the step started from was never built (a quick second change): built now, mostly from the
                // rebuilder's cache.
                if (!rebuilder) {
                    return std::optional<doc::Command>();
                }
                auto rebuilt = rebuilder->rebuild(before, ctx);
                if (!rebuilt) {
                    return tl::unexpected<Error>(rebuilt.error());
                }
                old = *rebuilt;
            }
            if (!old) {
                return std::optional<doc::Command>();
            }
            return drawing::lastGoodAmendment(*before, *old, *after, *afterBuild, &ctx.cancel);
        });
    std::shared_ptr<Alive> alive = alive_;
    wait.job.then([this, alive, id = entry.od.id, serial = wait.serial](Result<std::optional<doc::Command>> result) {
        if (alive->ok.load()) {
            lastGoodDone(id, serial, std::move(result));
        }
    });
}

void AppImpl::lastGoodDone(const std::string& documentId, std::uint64_t serial,
                           Result<std::optional<doc::Command>> amendment)
{
    DocEntry* entry = nullptr;
    {
        std::lock_guard<std::mutex> lock(docsMutex_);
        for (const auto& e : documents_) {
            if (e->od.id == documentId) {
                entry = e.get();
            }
        }
    }
    if (entry == nullptr || entry->lastGood.serial != serial || !entry->od.document) {
        return; // closed, or a newer step replaced the wait
    }
    const doc::DocStatePtr after = entry->lastGood.after;
    entry->lastGood = DocEntry::LastGoodWait{};
    if (!amendment) {
        if (amendment.error().code != ErrorCode::Cancelled) {
            log(LogLevel::Warn, "api",
                "The last values of broken dimensions could not be worked out: " + amendment.error().message);
        }
        return;
    }
    doc::Document& d = *entry->od.document;
    if (!*amendment || d.state() != after || d.undoCount() == 0 || d.redoCount() != 0) {
        return; // nothing to keep or clear, or the document moved on
    }
    auto amended = d.amendTop(**amendment);
    if (!amended) {
        log(LogLevel::Warn, "api",
            "The last values of broken dimensions could not be kept: " + amended.error().message);
        return;
    }
    std::lock_guard<std::mutex> lock(entry->journalMutex);
    if (entry->od.journal && !entry->journalOff) {
        if (auto st = entry->od.journal->appendAmend(**amendment, *amended); !st) {
            journalFailedLocked(*entry, st.error());
        }
    }
}

} // namespace ray::api::detail
