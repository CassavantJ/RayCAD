// The build harness of the naming tests (task T-081a): runs a script (oracle.h) through the kernel operations and
// the naming code, the way the document rebuilder will (one propagate() per kernel operation), and judges
// references with the oracle. This is the only part of tests/naming/oracle that uses the naming module; the oracle
// itself (oracle.h, its own library) does not.
//
// How a feature is built:
//  - Import: the base shape; names from nameImported.
//  - Sweep: each loop is its own region: extrude it (Cut along -n by dist, New and Join along +n), name the tool
//    from its sweep origins (propagate with no input), then boolean it into the body and name the result
//    (propagate with the body's and the tool's maps). The first New loop, or the first loop when there is no body
//    yet, becomes the body.
//  - Revolve (oracle.h Feature): as a sweep, each loop turned by kernel::revolve about the axis through frame.o along
//    frame.yd(), named as the document's revolve feature names it (role "revolve", no placement: buildSweep without
//    one), then joined or cut into the body.
//  - Fillet, chamfer: its edges are references. While authoring (the baseline build), the oracle picks the edges of
//    every picked target and a TopoRef is made of each; while replaying (an edited script), each TopoRef is
//    resolved, judged by the oracle, and the edges of every usable() answer are blended. With none usable the
//    feature fails, as it would in the product.
//  - Edit (task T-081b): a direct edit of the faces of its target owners (oracle.h EditSpec). While authoring, or
//    while replaying an edit that was not in the baseline (no picks recorded for it), the faces of every target are
//    picked by the oracle (each must be described by its target alone) and a TopoRef is made of each; while replaying
//    a recorded edit, each TopoRef is resolved and judged like a blend pick, and the edit runs only if every answer
//    is Exact (a Split or Merged face would make the edit move or remove more than its targets, which the oracle's
//    model of the edit does not describe). The kernel call (deleteFaces, offsetFaces, resizeHole, unifySameDomain)
//    has a time limit (RAYCAD_NAMING_EDIT_LIMIT_S, default 60 s, 600 s without NDEBUG); then measureEdit fills in what
//    it did from the shapes, and a result the oracle cannot describe fails the feature (the body stays as it was). The
//    result is named by propagate() with the kernel's history, the body's map and shape as the one input.
// A failing feature is skipped and recorded in Build::failed; later features continue on the body.
#pragma once
#include "oracle.h"

#include <ray/naming.h>

#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace ray::naming_oracle {

FeatureId featureIdOf(const std::string& id);
BodyId testBody();

struct Pick {
    std::size_t target = 0;
    naming::TopoRef ref;
    PickRecord record; // record.truth.ok false: the oracle cannot vouch for the pick, and it is not judged
};
using FeatRefs = std::map<std::string, std::vector<Pick>>;

// One reference judged on an edited build: the verdict on the resolver's answer, the oracle's own cross-checks,
// and the mutation test of the oracle (mutants of the oracle's expected answer pushed through the same judge).
struct RefResult {
    Answer answer = Answer::Broken;
    Judgement judgement;
    std::vector<std::uint32_t> expected; // E
    bool merged = false;
    std::string noAnchor;
    std::string ownerGone;  // Expectation::ownerGone (RAYCAD_ORACLE_DEBUG_OWNER_GONE prints it)
    bool generator = false; // the reference is described by a generator element (Owners::generators; the trace's
                            // RAYCAD_NAMING_VERDICTS_MUTANTS annotation)
    std::string crossing;   // E was told by the sliding-crossing rule (oracle.h Expectation::crossing), and how
    long congruent = -1;    // the one element congruent in place with the pick, or -1
    int conflict = 0;       // the one element congruent in place is not E, nothing moved, and: 1 the answer was judged
                            // correct, 2 it was not (Broken, or judged wrong); 3: the same after a move
    std::string selfCheck;  // non-empty: the oracle's own expected answer was not judged correct (why)
    std::string signature;  // the resolver's answer, answerSignature (matched against the reviewed lists)
    bool ambiguous =
        false; // an element of the answer has a near twin in the shape (signatureAmbiguous): never reviewed
    struct Mutant {
        std::string cls;
        bool caught = false;
        bool byReviewOnly = false; // accepted by the new-territory rule: caught only because mutants are never on
                                   // the reviewed list
        std::string detail;
    };
    std::vector<Mutant> mutants;
};
// `prefix` names the reference class in the mutant classes ("weak: ", "pick: ").
RefResult judgeReference(const PickRecord& pick, const Owners& now, const Samples& samples,
                         const naming::Resolved& resolved, const std::string& prefix);

struct PickOutcome {
    std::string feature;
    std::size_t target = 0;
    std::uint32_t edge = 0; // the picked edge on the shape it was picked on
    naming::Resolved resolved;
    RefResult result;
};

Answer answerOf(naming::ResolveState state);

enum class Mode { Author, Replay };

class Builder {
public:
    Builder(Mode mode, FeatRefs& refs) : mode_(mode), refs_(refs) {}
    // Builds one feature on the current body. Blend picks are made and judged with the owners of the features
    // built so far.
    void apply(const Feature& f);

    bool have() const { return have_; }
    const kernel::Shape& shape() const { return shape_; }
    const naming::ElementMap& map() const { return map_; }
    const std::vector<std::string>& failed() const { return failed_; }
    const std::vector<PickOutcome>& picks() const { return picks_; }
    int built() const { return built_; }
    // Ids of the features that built (a failed feature leaves the body as it was).
    const std::set<std::string>& builtIds() const { return builtIds_; }
    // Ids of the features (not suppressed) that failed and were left out (T-081b round 10: Owners::dropped).
    const std::set<std::string>& dropped() const { return dropped_; }
    int unverifiablePicks() const { return unverifiablePicks_; }
    // Replay: picks the oracle could not vouch for when they were made (resolved and used, not judged).
    int unjudgedPicks() const { return unjudgedPicks_; }
    std::size_t lineageEvents() const { return lineage_; }
    // The features that built, in order, as built: a direct edit with what measureEdit found it did. The oracle's
    // owners of the built shape are buildOwners(builtScript()) (for a script without direct edits the same as
    // buildOwners(builtOnly(script, builder))).
    const Script& builtScript() const { return builtFeatures_; }
    // Direct edits that failed because the kernel call ran past its time limit (included in failed()).
    int editTimeouts() const { return editTimeouts_; }
    // What became of every direct edit applied, as "<role>: <outcome>" -> count; outcomes: "applied", "kernel
    // refused" (KernelFailure or InvalidArgument), "time limit", "not modelled (<why>)" (measureEdit), "pick not
    // Exact", "no target face", "other" (sampling or naming failed).
    const std::map<std::string, int>& editCounts() const { return editCounts_; }
    // Every map the build produced, serialised, in order (for determinism checks).
    const std::vector<std::vector<std::byte>>& history() const { return history_; }
    void keepHistory(bool on) { keepHistory_ = on; }

private:
    bool sweep(const Feature& f);
    bool revolve(const Feature& f);
    bool blend(const Feature& f);
    bool edit(Feature& f); // fills f.edit's measured fields
    Script builtFeatures_;
    int editTimeouts_ = 0;
    std::map<std::string, int> editCounts_;
    void record(naming::NamingOutput out, const kernel::Shape& shape);

    Mode mode_;
    FeatRefs& refs_;
    bool have_ = false;
    kernel::Shape shape_;
    naming::ElementMap map_;
    std::vector<std::string> failed_;
    std::vector<PickOutcome> picks_;
    int built_ = 0;
    std::set<std::string> builtIds_;
    std::set<std::string> dropped_;
    int unverifiablePicks_ = 0;
    int unjudgedPicks_ = 0;
    std::size_t lineage_ = 0;
    bool keepHistory_ = false;
    std::vector<std::vector<std::byte>> history_;
};

// Builds the whole script.
Builder buildScript(const Script& script, Mode mode, FeatRefs& refs, bool keepHistory = false);

// The features of `script` that built in `b`: the oracle must describe the shape that was built, so the owners of a
// feature that failed (and of blends on its faces) are left out.
Script builtOnly(const Script& script, const Builder& b);

// A script written out exactly (doubles as hexadecimal floating point), as pinned_scripts.txt holds them: the
// direct-edit test's scriptFromText reads it back (T-081b round 4; shared with the T-081a test in round 8).
std::string scriptToText(const Script& s);

// A reference recorded on a baseline build, with what the oracle keeps of it.
struct Ref {
    naming::TopoRef ref;
    PickRecord record;
    std::string names; // the roles of its names, for diagnosis
};

// Every element of the built shape that the oracle can vouch for and that has a name, as a reference. `skipped`
// counts the others by reason.
std::vector<Ref> recordReferences(const Builder& b, std::shared_ptr<const Owners> owners,
                                  std::shared_ptr<const Samples> samples, std::map<std::string, int>* skipped);

// The names of every element of `shape` in `map`, and of the faces around each, as the oracle takes them
// (oracle.h ElementNames; each name as its hex, sorted). recordReferences gives each PickRecord its own.
std::shared_ptr<const ElementNames> elementNames(const naming::ElementMap& map, const kernel::Shape& shape);
// `owners` (of the replay's built script) with what the oracle is told of the replay (T-081b round 10): the features
// it dropped (Owners::dropped) and its elements' names (Owners::names). judgeAll judges with these.
Owners withReplayNames(const Owners& owners, const Builder& replay);

// Totals of judged resolutions.
struct Tally {
    long n = 0;
    std::array<long, 5> state{};             // by Answer
    std::array<long, kVerdicts> verdict{};   // by Verdict
    long existing = 0, existingOk = 0;       // references whose element still exists, of them Exact/Split/Merged
    long weak = 0;                           // references without separators (judged by position, oracle.h)
    long picks = 0;                          // blend picks judged (included in n)
    long picksUnjudged = 0;                  // blend picks the oracle could not vouch for (not in n)
    long repairedUsable = 0;                 // Repaired answers that claimed to be usable (must stay 0)
    long noAnchor = 0;                       // references whose continuation the oracle cannot tell (any answer)
    long crossings = 0, crossingsAtSeam = 0; // references whose E the sliding-crossing rule told (any answer)
    long accepted = 0, acceptedReviewed = 0; // new-territory acceptances, and of them those on the reviewed list
    long acceptedNewGround = 0;         // flagged answers accepted by the new-ground rule (oracle.cpp newGroundRule)
    long acceptedNewGroundReviewed = 0; // of those, on the reviewed list (reviewed_territory.txt)
    long conflicts = 0;                 // the one congruent-in-place element is not E, nothing moved, and the
                                        // answer was judged correct (gated: oracle and resolver may share an error)
    long conflictsReviewed = 0;
    long unjudgedReviewed = 0;     // not-judged answers on the reviewed list (reviewed_unjudged.txt)
    long conflictsOther = 0;       // the same with a Broken or wrong answer (counted: no answer was accepted)
    long congruentGhosts = 0;      // the same after a move (another element took the place: counted only)
    long injectivity = 0;          // elements answered Exact for two or more distinct references
    long twins = 0;                // Exact on one of coincident vertices (oracle.h Expectation::twins)
    long selfCheckFailures = 0;    // the oracle's own expected answer not judged correct
    long exactNotIdentity = 0;     // Exact answers not decided by generator identity (naming::Resolved::identity)
    long wrongFlaggedReviewed = 0; // WRONG Repaired answers on the known flagged-wrong list (knownFlagged): in the
                                   // verdict counts, not in wrong()
    std::map<std::string, std::array<long, 3>> mutants; // class: made, caught, caught only by the review gate
    void add(Answer a, Verdict v);
    void merge(const Tally& o);
    long wrong() const; // the WRONG verdicts less wrongFlaggedReviewed (the gates hold it at 0)
    long unjudged() const { return verdict[static_cast<std::size_t>(Verdict::Unjudged)]; }
    long mutantsMade() const;
    long mutantsCaught() const;
};

struct JudgeLog {
    std::vector<std::string> wrongs; // wrong answers and failed cross-checks (at most maxWrongs)
    std::vector<std::string> notes;  // every new-territory acceptance and every conflict, reviewed or not
    std::vector<std::string> trace;  // one line per judged reference, when RAYCAD_NAMING_VERDICTS is set
    std::size_t maxWrongs = 20;
};

// The reviewed lists (tests/naming/oracle/reviewed_territory.txt, reviewed_conflicts.txt, reviewed_unjudged.txt):
// one line per reviewed ANSWER, "<key> => <answer signature> => <one-line justification>". Keys are
// "<run key>|<kind> <baseline index>" for references and "<run key>|pick <feature>/<target> edge <index>" for blend
// picks. A key may be listed more than once (one entry per reviewed answer: another platform's, or the answer
// without placements). An answer counts as reviewed only when its signature matches an entry's (sameAnswer): a later
// answer to a listed reference that is another element is NOT reviewed (T-081b round 5, item 1: the list used to
// match the key alone, so a regression to a wrong element on a listed reference passed).
struct ReviewedEntry {
    std::string answer; // the reviewed answer's signature (answerSignature); empty: none recorded, never matches
    std::string why;
};
using ReviewedList = std::multimap<std::string, ReviewedEntry>;
const ReviewedList& reviewedTerritory();
const ReviewedList& reviewedConflicts();
// tests/naming/oracle/reviewed_unjudged.txt: answers the oracle could not judge (no anchor), each looked at.
const ReviewedList& reviewedUnjudged();
// tests/naming/oracle/reviewed_flagged.txt, the known flagged-wrong suggestions (the coordinator's ruling 1 after
// review round 9): a Repaired answer is a suggestion that is not usable until confirmed, so a wrong or incomplete one
// is a FLAGGED wrong, not a silent one, and it is not reclassified as a miss. Same line format; keyed by the full
// answer signature (sameAnswer, without reviewCovers' widening); valid for Repaired answers only; at most one entry per
// block (blockOfKey). A WRONG answer matching an entry (knownFlagged) is counted in Tally::wrongFlaggedReviewed, not in
// Tally::wrong(), and printed as "WRONG (flagged suggestion, reviewed)".
const ReviewedList& reviewedFlagged();
// The block a reviewed-list key belongs to: its first word when that names no part ("directedit-review5",
// "holdout3", "directedit"), else "random" (the T-081a block, whose keys start with the part).
std::string blockOfKey(const std::string& key);
// What makes a flagged list unsound: an entry whose answer is not Repaired (or not recorded), a block with two entries.
// Empty when it is sound. The block gates (checkGates) fail on a non-empty answer for reviewedFlagged().
std::vector<std::string> flaggedListProblems(const ReviewedList& list);
// The entry of the flagged list for reference `id` that this answer matches, or null: only for a WRONG verdict, a
// Repaired answer and the entry's exact signature (sameAnswer), and only while the list is sound (flaggedListProblems).
const ReviewedEntry* knownFlagged(const ReviewedList& list, const std::string& id, Answer answer, Verdict verdict,
                                  const std::string& signature);
// The gate on answers the oracle could not judge, for every block: each must be on the reviewed list by its answer
// (T-081b round 6: it used to apply to a holdout block only once the list had an entry with the block's prefix).
inline bool unjudgedGateOk(const Tally& t)
{
    return t.unjudged() == t.unjudgedReviewed;
}
// RAYCAD_NAMING_NO_PLACEMENT (references without placements or samples, as no released build wrote them): the blocks
// are not oracle-judged in this mode (T-081b round 7b, the architect's ruling 4). A reference without evidence may come
// back Exact only by generator identity, so the gate is structural: no Exact answer whose resolution is not identity
// (Tally::exactNotIdentity), no usable Repaired, no element Exact for two references. The oracle's verdicts are still
// counted, for the miss counts only.
bool noPlacementMode();
// The structural gate of the no-placement mode: prints the counts; true when it holds.
bool noPlacementGateOk(const Tally& t, const char* what);
// The entry of `list` for reference `id` whose reviewed answer covers `signature` (reviewCovers), or null.
const ReviewedEntry* reviewedAnswer(const ReviewedList& list, const std::string& id, const std::string& signature);
// " [reviewed: <why>]", or " [NOT REVIEWED; answer <signature>]" with the listed answers when the key is listed for
// other answers only.
std::string reviewNote(const ReviewedList& list, const std::string& id, const std::string& signature);

// An answer's geometric signature, platform-tolerant (element numbers differ between platforms; the geometry of one
// answer does not): its state, then per element its kind, centroid (by the samples' weights; an edge without samples:
// its curve's midpoint) and area or length, and for an edge its end points (sorted), e.g.
// "Exact edge(1.3573 1.1583 0.4967 3.3246 1.3573 1.1583 -1.1656 1.3573 1.1583 2.1590)"; elements in order of kind and
// centroid (T-081b round 6: edges got their end points and the kernel's length; an edge without samples used to read
// edge(0 0 0 0) and match every other).
std::string answerSignature(Answer answer, const std::vector<SubId>& elements, const Samples& samples);
std::string answerSignature(const naming::Resolved& resolved, const Samples& samples);
// Do two signatures describe the same answer: the same state, and element for element the same kind, centroids
// within 0.02 mm, areas or lengths within 1 % (+0.001)? An empty or unreadable signature matches nothing.
bool sameAnswer(const std::string& a, const std::string& b);
// Does a reviewed entry's answer `entry` cover the answer `answer` (reviewedAnswer; T-081b round 10, the architect's
// ruling F)? When they are the same answer (sameAnswer), and when the entry is Exact and the answer Repaired on the
// same elements (by sameAnswer's tolerances): a suggestion of the reviewed elements claims less about them than Exact
// did. Never the other way (a reviewed Repaired does not cover Exact), and not for Split or Merged (either way).
bool reviewCovers(const std::string& entry, const std::string& answer);
// Has an element of the answer a near twin in its shape: another element of its kind whose signature sameAnswer cannot
// tell from its own (ElemSamples::twin)? Such an answer is never counted as reviewed: an entry could not tell it from
// its twin (T-081b round 6, the reviewer's collision scan: vertex pairs 5..19 um apart).
bool signatureAmbiguous(const std::vector<SubId>& elements, const Samples& samples);

// Resolves every reference against the replayed build, judges it with the full judge (oracle.h), adds it and the
// replay's blend picks to `tally`, and runs the cross-checks (congruence, injectivity, mutants). `key` names the run
// in the reviewed lists and in the log.
void judgeAll(const std::vector<Ref>& refs, const Builder& replay, const Owners& owners, const Samples& samples,
              Tally& tally, JudgeLog& log, const std::string& key);

// While set (on the calling thread), judgeAll calls this for every reference it judges: for tests that look at one
// reference of a randomised sequence (random_test.cpp [oracle-gate]). Pass an empty function to clear it.
using Inspector = std::function<void(const std::string& id, const Ref& ref, const naming::Resolved& resolved,
                                     const RefResult& result, const Owners& now, const Samples& samples)>;
void setInspector(Inspector inspector);

// Prints the totals of a tally, every bucket, in one block.
void printTally(const char* title, const Tally& t);

std::string percent(long a, long n);

// For diagnosis: every element of a kind with its names and bounding box, one per line.
std::string dumpElements(const Builder& b, const Samples& samples, SubKind kind);

} // namespace ray::naming_oracle
