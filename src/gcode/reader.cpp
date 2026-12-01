// The product's G-code reader (feature gap 9). What it reads and how: ray_gcode/reader.h.
#include <ray_gcode/reader.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <utility>

namespace ray::gcode {

namespace {

constexpr double kInch = 25.4;
constexpr double kPi = 3.14159265358979323846;
constexpr double kNan = std::numeric_limits<double>::quiet_NaN();
constexpr std::size_t kMaxCallDepth = 8;

bool isLetter(char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}
bool isDigit(char c)
{
    return c >= '0' && c <= '9';
}
char upper(char c)
{
    return (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c;
}

std::string fmt(double v)
{
    char buf[48];
    auto r = std::to_chars(buf, buf + sizeof(buf), v, std::chars_format::fixed, 4);
    std::string s(buf, r.ptr);
    while (!s.empty() && s.back() == '0')
        s.pop_back();
    if (!s.empty() && s.back() == '.')
        s.pop_back();
    return s == "-0" ? "0" : s;
}

// ---------- lexing one line ----------
struct Word {
    char letter = 0;
    double value = 0;
    bool decimal = false;
    std::string_view text;
};

struct Lexed {
    std::vector<Word> words;
    bool blockDelete = false;
    std::string error; // the line cannot be read (macro syntax, a stray character): it is not run
};

Lexed lex(std::string_view line)
{
    Lexed out;
    std::size_t i = 0;
    const std::size_t n = line.size();
    auto skipSpace = [&] {
        while (i < n && (line[i] == ' ' || line[i] == '\t'))
            ++i;
    };
    skipSpace();
    if (i < n && line[i] == '/') {
        out.blockDelete = true;
        ++i;
        if (i < n && isDigit(line[i]))
            ++i; // /1 to /9
    }
    while (i < n) {
        const char c = line[i];
        if (c == ' ' || c == '\t' || c == '%') {
            ++i;
            continue;
        }
        if (c == '(') {
            const std::size_t close = line.find(')', i + 1);
            if (close == std::string_view::npos)
                break; // a comment to the end of the line (read as such; harmless)
            i = close + 1;
            continue;
        }
        if (c == ';')
            break;
        if (c == '#' || c == '[' || c == ']' || c == '=' || c == '*' || c == '<' || c == '>') {
            out.error = "Macro syntax (#, [ ], =) is not read by RayCAD: this line is not run";
            return out;
        }
        if (c == ',') {
            out.error = "Corner rounding or chamfer words (,R ,C) are not read by RayCAD: this line is not run";
            return out;
        }
        if (c == ':' && out.words.empty()) {
            // ISO program number ":1234" reads as O1234.
            const std::size_t start = i;
            ++i;
            while (i < n && isDigit(line[i]))
                ++i;
            Word w;
            w.letter = 'O';
            w.text = line.substr(start, i - start);
            std::from_chars(line.data() + start + 1, line.data() + i, w.value);
            out.words.push_back(w);
            continue;
        }
        if (!isLetter(c)) {
            out.error = std::string("Unexpected character '") + c + "': this line is not run";
            return out;
        }
        const std::size_t start = i;
        const char letter = upper(c);
        ++i;
        skipSpace();
        if (i < n && (line[i] == '#' || line[i] == '[')) {
            out.error = "Macro syntax (#, [ ]) is not read by RayCAD: this line is not run";
            return out;
        }
        if (i < n && isLetter(line[i])) {
            out.error = "A word without a number, or a macro keyword (IF, GOTO, WHILE, END), is not read by RayCAD: "
                        "this line is not run";
            return out;
        }
        bool negative = false;
        if (i < n && (line[i] == '+' || line[i] == '-')) {
            negative = line[i] == '-';
            ++i;
            skipSpace();
        }
        const std::size_t numStart = i;
        bool digits = false, decimal = false;
        while (i < n && (isDigit(line[i]) || line[i] == '.')) {
            if (line[i] == '.') {
                if (decimal)
                    break;
                decimal = true;
            } else {
                digits = true;
            }
            ++i;
        }
        if (!digits) {
            out.error = std::string("The word '") + letter + "' has no number: this line is not run";
            return out;
        }
        double v = 0;
        std::string num(line.substr(numStart, i - numStart));
        if (num.back() == '.')
            num.push_back('0');
        if (num.front() == '.')
            num.insert(num.begin(), '0');
        std::from_chars(num.data(), num.data() + num.size(), v);
        Word w;
        w.letter = letter;
        w.value = negative ? -v : v;
        w.decimal = decimal;
        w.text = line.substr(start, i - start);
        out.words.push_back(w);
    }
    return out;
}

// Whether a line starts (after spaces and '/') with letter + digits; the number when it does.
bool leadingNumber(std::string_view line, char letter, long* number)
{
    std::size_t i = 0;
    while (i < line.size() && (line[i] == ' ' || line[i] == '\t' || line[i] == '/'))
        ++i;
    if (i >= line.size())
        return false;
    const char c = upper(line[i]);
    if (!(c == letter || (letter == 'O' && c == ':')))
        return false;
    ++i;
    const std::size_t start = i;
    while (i < line.size() && isDigit(line[i]))
        ++i;
    if (i == start)
        return false;
    long v = 0;
    std::from_chars(line.data() + start, line.data() + i, v);
    *number = v;
    return true;
}

double normalise2pi(double a)
{
    const double two = 2 * kPi;
    while (a < 0)
        a += two;
    while (a >= two)
        a -= two;
    return a;
}

// Plane axes: a, b in the plane (a x b = the normal, n).
struct Axes {
    int a, b, n;
};
Axes axesOf(Plane p)
{
    switch (p) {
    case Plane::XY:
        return {0, 1, 2};
    case Plane::ZX:
        return {2, 0, 1};
    case Plane::YZ:
        return {1, 2, 0};
    }
    return {0, 1, 2};
}

using V3 = std::array<double, 3>;
Vec3 vec(const V3& v)
{
    return Vec3{v[0], v[1], v[2]};
}

// ---------- the reader ----------
enum class Flow { Next, End, Jump };

class Reader {
public:
    Reader(std::string_view text, const ReadOptions& options, const CancelToken& cancel)
        : options_(options), cancel_(cancel)
    {
        std::size_t start = 0;
        for (std::size_t i = 0; i < text.size(); ++i) {
            if (text[i] == '\n' || text[i] == '\r') {
                lines_.push_back(text.substr(start, i - start));
                if (text[i] == '\r' && i + 1 < text.size() && text[i + 1] == '\n')
                    ++i;
                start = i + 1;
            }
        }
        // A text that ends with a line ending has no further line after it (as lineStarts counts them).
        if (start < text.size() || lines_.empty())
            lines_.push_back(text.substr(start));
        program_.lineFirstMotion.assign(lines_.size(), kNoMotion);
        for (std::uint32_t li = 0; li < lines_.size(); ++li) {
            long number = 0;
            if (leadingNumber(lines_[li], 'O', &number)) {
                headers_.emplace(number, li); // the first of a number wins
                headerLines_.insert(li);
            } else if (leadingNumber(lines_[li], 'N', &number)) {
                labels_.emplace(number, li);
            }
        }
        units_ = options_.defaultUnits;
        program_.summary.units = options_.defaultUnits;
        pos_ = {kNan, kNan, kNan};
    }

    Result<Program> run()
    {
        std::uint32_t pc = 0;
        bool ended = false;
        while (pc < lines_.size()) {
            if ((++blocks_ & 0xFFF) == 0) {
                if (auto st = cancel_.check(); !st)
                    return tl::unexpected(st.error());
            }
            if (blocks_ > options_.maxBlocks) {
                issue(pc, Severity::Error, false,
                      "The program runs more than " + std::to_string(options_.maxBlocks) +
                          " blocks (a subprogram loop?): reading stopped here");
                break;
            }
            if (program_.motions.size() > options_.maxMotions) {
                issue(pc, Severity::Error, false, "More moves than RayCAD reads in one program: reading stopped here");
                break;
            }
            if (headerLines_.count(pc) != 0) {
                if (stack_.empty()) {
                    if (ranBlock_) {
                        issue(pc, Severity::Warning, false,
                              "The main program reaches this program header without M30 or M2: it ends here, and what "
                              "follows is read only as subprograms");
                        ended = true;
                        break;
                    }
                } else {
                    issue(pc, Severity::Error, false,
                          "A subprogram runs into the next program header without M99: it returns here");
                    const Frame f = stack_.back();
                    stack_.pop_back();
                    pc = f.returnLine;
                    continue;
                }
            }
            std::uint32_t next = pc + 1;
            const Flow flow = execLine(pc, &next);
            if (flow == Flow::End) {
                ended = true;
                break;
            }
            pc = next;
        }
        if (!ended && !lines_.empty())
            issue(static_cast<std::uint32_t>(lines_.size() - 1), Severity::Note, false,
                  "The program has no M30 or M2: read to the end of the text");
        finish();
        return std::move(program_);
    }

private:
    struct Frame {
        std::uint32_t returnLine;
        std::uint32_t startLine;
        long repeatsLeft;
    };

    // ---------- issues ----------
    void issue(std::uint32_t line, Severity s, bool unrecognised, std::string message)
    {
        if (!issueSeen_.emplace(line, message).second)
            return;
        program_.issues.push_back(Issue{line, s, unrecognised, std::move(message)});
    }

    // ---------- values ----------
    double scale() const { return units_ == Units::Inch ? kInch : 1.0; }

    // A length word in mm: the units, and the decimal point rule.
    double length(const Word& w, std::uint32_t li)
    {
        double v = w.value;
        if (!w.decimal) {
            if (options_.integerAsLeastIncrement) {
                v *= units_ == Units::Inch ? 0.0001 : 0.001;
            } else if (v != 0) {
                issue(li, Severity::Warning, false,
                      std::string(w.text) + " has no decimal point: read as " + fmt(v) +
                          (units_ == Units::Inch ? " in" : " mm") +
                          ". A control without decimal-point input reads it as " +
                          fmt(v * (units_ == Units::Inch ? 0.0001 : 0.001)) + (units_ == Units::Inch ? " in" : " mm"));
            }
        }
        return v * scale();
    }
    // Dwell time in seconds: P in ms without a decimal point, seconds with one.
    static double dwellOfP(const Word& w) { return w.decimal ? w.value : w.value / 1000.0; }

    // ---------- motions ----------
    void addMotion(std::uint32_t li, MotionKind kind, const V3& from, const V3& to, bool cycle, double feed = 0,
                   double seconds = 0, const V3* centre = nullptr)
    {
        Motion m;
        m.kind = kind;
        m.plane = plane_;
        m.cycle = cycle;
        m.line = li;
        m.from = vec(from);
        m.to = vec(to);
        if (centre != nullptr)
            m.centre = vec(*centre);
        m.feed = feed;
        m.seconds = seconds;
        m.tool = tool_;
        m.comp = comp_;
        m.callLine = stack_.empty() ? kNoMotion : stack_.front().returnLine - 1;
        m.dRegister = dRegister_;
        if (program_.lineFirstMotion[li] == kNoMotion)
            program_.lineFirstMotion[li] = static_cast<std::uint32_t>(program_.motions.size());
        if (program_.motions.empty() && !program_.summary.unitsGiven)
            issue(li, Severity::Warning, false,
                  std::string("No G20 or G21 before the first move: read in ") +
                      (units_ == Units::Inch ? "inches" : "millimetres") +
                      " (the control's own setting decides on the machine)");
        program_.motions.push_back(m);
    }

    // The feed rate now, mm/min (0 when not known); for G93 the time of the move instead.
    double feedNow(std::uint32_t li, bool fOnLine, double* inverseSeconds)
    {
        *inverseSeconds = 0;
        if (feedMode_ == 93) {
            if (!fOnLine)
                issue(li, Severity::Warning, false, "G93 (inverse time) needs F on every feed line");
            if (fRaw_ > 0)
                *inverseSeconds = 60.0 / fRaw_;
            return 0;
        }
        if (feedMode_ == 95) {
            if (spindle_ <= 0) {
                issue(li, Severity::Warning, false, "G95 feed per revolution with no S: the time is not known");
                return 0;
            }
            return fRaw_ * fScale_ * spindle_;
        }
        return fRaw_ * fScale_;
    }

    void checkSpindle(std::uint32_t li)
    {
        if (!spindleOn_ && !spindleWarned_) {
            issue(li, Severity::Warning, false,
                  "Feed move with the spindle stopped (no M3 or M4 since the last M5, M19 or tool change)");
            spindleWarned_ = true;
        }
    }

    void linear(std::uint32_t li, const V3& target, bool rapid, bool fOnLine)
    {
        if (rapid) {
            addMotion(li, MotionKind::Rapid, pos_, target, false);
        } else {
            double inv = 0;
            const double f = feedNow(li, fOnLine, &inv);
            if (f <= 0 && inv <= 0 && feedMode_ == 94)
                issue(li, Severity::Error, false, "Feed move with no feed rate (F): drawn, but it takes no time");
            checkSpindle(li);
            addMotion(li, MotionKind::Linear, pos_, target, false, f, inv);
        }
        pos_ = target;
    }

    bool arc(std::uint32_t li, const V3& target, bool cw, const std::array<const Word*, 26>& w, bool fOnLine)
    {
        const Axes ax = axesOf(plane_);
        if (std::isnan(pos_[ax.a]) || std::isnan(pos_[ax.b]) || std::isnan(target[ax.a]) || std::isnan(target[ax.b])) {
            issue(li, Severity::Error, false,
                  "Arc from a position that is not known (program start, G28 or G53): not drawn");
            pos_ = target;
            return false;
        }
        const Word* r = w['R' - 'A'];
        const char letters[3] = {'I', 'J', 'K'};
        // The centre word of each plane axis: X -> I, Y -> J, Z -> K.
        const Word* ca = w[letters[ax.a] - 'A'];
        const Word* cb = w[letters[ax.b] - 'A'];
        const double sa = pos_[ax.a], sb = pos_[ax.b];
        const double ea = target[ax.a], eb = target[ax.b];
        double ccA = 0, ccB = 0;
        bool full = false;
        if (r != nullptr) {
            used_.insert('R');
            const double rr = length(*r, li);
            const double dx = ea - sa, dy = eb - sb;
            const double d = dmath::hypot(dx, dy);
            if (d < 1e-9) {
                issue(li, Severity::Error, false,
                      "An R arc with its end at its start (a full circle needs I, J, K): not drawn");
                pos_ = target;
                return false;
            }
            const double rad = std::fabs(rr);
            if (rad < d / 2 - 1e-6) {
                issue(li, Severity::Error, false,
                      "R " + fmt(rad) +
                          " mm is less than half the distance to the end point: a control alarms; not drawn");
                pos_ = target;
                return false;
            }
            const double h = dmath::sqrt(std::max(0.0, rad * rad - d * d / 4));
            const double ux = dx / d, uy = dy / d;
            const double lx = -uy, ly = ux; // left of the chord
            double side = cw ? -1.0 : 1.0;
            if (rr < 0)
                side = -side;
            ccA = (sa + ea) / 2 + side * h * lx;
            ccB = (sb + eb) / 2 + side * h * ly;
        } else {
            if (ca == nullptr && cb == nullptr) {
                issue(li, Severity::Error, false, "Arc without a centre (I, J, K) or radius (R): not drawn");
                pos_ = target;
                return false;
            }
            const double oa = ca != nullptr ? length(*ca, li) : 0.0;
            const double ob = cb != nullptr ? length(*cb, li) : 0.0;
            if (ca != nullptr)
                used_.insert(ca->letter);
            if (cb != nullptr)
                used_.insert(cb->letter);
            if (arcAbsolute_) {
                ccA = oa + local_[ax.a];
                ccB = ob + local_[ax.b];
            } else {
                ccA = sa + oa;
                ccB = sb + ob;
            }
            full = std::fabs(ea - sa) < 1e-9 && std::fabs(eb - sb) < 1e-9;
        }
        const double rs = dmath::hypot(sa - ccA, sb - ccB);
        const double re = dmath::hypot(ea - ccA, eb - ccB);
        if (rs < 1e-9) {
            issue(li, Severity::Error, false, "Arc of zero radius: not drawn");
            pos_ = target;
            return false;
        }
        if (std::fabs(rs - re) > 0.005)
            issue(li, Severity::Warning, false,
                  "The arc's radius is " + fmt(rs) + " mm at its start and " + fmt(re) +
                      " mm at its end; a control alarms when they differ by more than its tolerance");
        V3 centre = pos_;
        centre[ax.a] = ccA;
        centre[ax.b] = ccB;
        double inv = 0;
        const double f = feedNow(li, fOnLine, &inv);
        if (f <= 0 && inv <= 0 && feedMode_ == 94)
            issue(li, Severity::Error, false, "Arc with no feed rate (F): drawn, but it takes no time");
        checkSpindle(li);
        (void)full; // the backplot reads start == end as a full circle, as the control does
        addMotion(li, cw ? MotionKind::ArcCW : MotionKind::ArcCCW, pos_, target, false, f, inv, &centre);
        pos_ = target;
        return true;
    }

    // ---------- canned cycles ----------
    struct CycleRun {
        int code; // tenths: 810 for G81, 842 for G84.2, ...
        double r, z, q, dwell, initial;
        bool initialReturn;
        double shiftX, shiftY; // G76 / G87 / G77
    };

    void cycleRapid(std::uint32_t li, const V3& to)
    {
        if (to == pos_)
            return;
        addMotion(li, MotionKind::Rapid, pos_, to, true);
        pos_ = to;
    }
    void cycleFeed(std::uint32_t li, const V3& to, double feed, double inv)
    {
        if (to == pos_)
            return;
        addMotion(li, MotionKind::Linear, pos_, to, true, feed, inv);
        pos_ = to;
    }
    void cycleDwell(std::uint32_t li, double seconds)
    {
        if (seconds <= 0)
            return;
        addMotion(li, MotionKind::Dwell, pos_, pos_, true, 0, seconds);
    }

    void hole(std::uint32_t li, double hx, double hy, const CycleRun& c, bool fOnLine)
    {
        double inv = 0;
        const double feed = feedNow(li, fOnLine, &inv);
        const bool tapping = c.code == 840 || c.code == 740 || c.code == 842 || c.code == 843;
        if (!(tapping && rigidTap_))
            checkSpindle(li);
        if (feed <= 0 && inv <= 0 && feedMode_ == 94)
            issue(li, Severity::Error, false, "Canned cycle with no feed rate (F): drawn, but it takes no time");
        const double ret = c.initialReturn ? c.initial : c.r;
        auto at = [&](double x, double y, double z) {
            return V3{x, y, z};
        };
        const bool backBore = (c.code == 870 && options_.dialect == Dialect::FanucLike) ||
                              (c.code == 770 && options_.dialect == Dialect::Haas);
        // 1. XY at the current Z.
        cycleRapid(li, at(hx, hy, pos_[2]));
        if (backBore) {
            // Fanuc G87 (Haas G77): oriented stop and shift at the initial level, rapid down to R (below the bore),
            // shift back, spindle on, feed up to Z, dwell, oriented stop and shift, rapid up to the initial level,
            // shift back.
            const V3 s = at(hx + c.shiftX, hy + c.shiftY, pos_[2]);
            cycleRapid(li, s);
            cycleRapid(li, at(s[0], s[1], c.r));
            cycleRapid(li, at(hx, hy, c.r));
            cycleFeed(li, at(hx, hy, c.z), feed, inv);
            cycleDwell(li, c.dwell);
            cycleRapid(li, at(hx + c.shiftX, hy + c.shiftY, c.z));
            cycleRapid(li, at(hx + c.shiftX, hy + c.shiftY, c.initial));
            cycleRapid(li, at(hx, hy, c.initial));
            return;
        }
        // 2. Rapid to R.
        cycleRapid(li, at(hx, hy, c.r));
        const double clearance = std::max(0.0, options_.peckClearanceMm);
        switch (c.code) {
        case 830:
        case 730: {
            if (c.q <= 0) {
                issue(li, Severity::Warning, false, "Peck cycle without Q: drawn as one feed to the bottom");
                cycleFeed(li, at(hx, hy, c.z), feed, inv);
            } else {
                double last = c.r;
                bool first = true;
                for (int guard = 0; guard < 100000; ++guard) {
                    const double next = std::max(last - c.q, c.z);
                    if (!first) {
                        if (c.code == 830)
                            cycleRapid(li, at(hx, hy, c.r));
                        cycleRapid(li, at(hx, hy, std::min(last + clearance, c.r)));
                    }
                    cycleFeed(li, at(hx, hy, next), feed, inv);
                    last = next;
                    first = false;
                    if (next <= c.z)
                        break;
                }
            }
            cycleDwell(li, c.dwell);
            cycleRapid(li, at(hx, hy, ret));
            break;
        }
        case 840:
        case 740:
        case 842:
        case 843:
        case 850:
        case 890:
            cycleFeed(li, at(hx, hy, c.z), feed, inv);
            cycleDwell(li, c.dwell);
            cycleFeed(li, at(hx, hy, c.r), feed, inv);
            cycleRapid(li, at(hx, hy, ret));
            break;
        case 760: {
            // Fine boring: feed in, dwell, oriented stop, shift away from the wall, rapid out, shift back.
            cycleFeed(li, at(hx, hy, c.z), feed, inv);
            cycleDwell(li, c.dwell);
            cycleRapid(li, at(hx + c.shiftX, hy + c.shiftY, c.z));
            cycleRapid(li, at(hx + c.shiftX, hy + c.shiftY, ret));
            cycleRapid(li, at(hx, hy, ret));
            break;
        }
        case 860:
            cycleFeed(li, at(hx, hy, c.z), feed, inv);
            cycleRapid(li, at(hx, hy, ret));
            break;
        case 870: // Haas G87: bore in, manual retract
        case 880: // Fanuc G88 / Haas G88: bore in, dwell, manual retract
            cycleFeed(li, at(hx, hy, c.z), feed, inv);
            cycleDwell(li, c.dwell);
            issue(li, Severity::Warning, false,
                  "This cycle stops for the operator to retract the tool by hand: the way out is drawn as a rapid to "
                  "the return level");
            cycleRapid(li, at(hx, hy, ret));
            break;
        default: // 810, 820
            cycleFeed(li, at(hx, hy, c.z), feed, inv);
            cycleDwell(li, c.dwell);
            cycleRapid(li, at(hx, hy, ret));
            break;
        }
    }

    // ---------- one line ----------
    Flow execLine(std::uint32_t li, std::uint32_t* next)
    {
        const Lexed lx = lex(lines_[li]);
        if (!lx.error.empty()) {
            issue(li, Severity::Error, true, lx.error);
            return Flow::Next;
        }
        if (lx.words.empty())
            return Flow::Next;
        if (lx.blockDelete) {
            if (options_.blockDelete) {
                issue(li, Severity::Note, false, "Block delete: skipped (the switch is on)");
                return Flow::Next;
            }
            issue(li, Severity::Note, false, "Block delete: run (the switch is read as off)");
        }

        used_.clear();
        std::array<const Word*, 26> w{};
        std::vector<const Word*> gWords, mWords;
        for (const Word& word : lx.words) {
            if (word.letter == 'G') {
                gWords.push_back(&word);
            } else if (word.letter == 'M') {
                mWords.push_back(&word);
            } else if (word.letter == 'N' || word.letter == 'O') {
                continue;
            } else {
                const int k = word.letter - 'A';
                if (w[k] != nullptr) {
                    issue(li, Severity::Error, true,
                          std::string("The word ") + word.letter + " is given twice: this line is not run");
                    return Flow::Next;
                }
                w[k] = &word;
            }
        }
        for (const char bad : {'A', 'B', 'C', 'V', 'W'}) {
            if (w[bad - 'A'] != nullptr) {
                issue(li, Severity::Error, true,
                      std::string("The ") + bad +
                          " word (a rotary or extra axis) is not read: RayCAD reads 3-axis programs; this line is not "
                          "run");
                return Flow::Next;
            }
        }
        if (gWords.empty() && mWords.empty()) {
            bool onlyLabels = true;
            for (const Word& word : lx.words)
                onlyLabels = onlyLabels && (word.letter == 'N' || word.letter == 'O');
            if (onlyLabels)
                return Flow::Next;
        }

        // ---- G codes by group ----
        int motion = -1, cycle = -1, plane = -1, dist = -1, arcDist = -1, units = -1, feedMode = -1, comp = -1,
            lengthComp = -1, ret = -1, wcs = -1, nonModal = -1;
        auto setGroup = [&](int* group, int code, const Word* gw) -> bool {
            if (*group != -1 && *group != code) {
                issue(li, Severity::Error, true,
                      std::string("Two G codes of one group (") + std::string(gw->text) +
                          " and another): a control alarms; this line is not run");
                return false;
            }
            *group = code;
            return true;
        };
        for (const Word* gw : gWords) {
            const int code = static_cast<int>(std::lround(gw->value * 10));
            bool ok = true;
            switch (code) {
            case 0:
            case 10:
            case 20:
            case 30:
                ok = setGroup(&motion, code, gw);
                break;
            case 730:
            case 740:
            case 760:
            case 800:
            case 810:
            case 820:
            case 830:
            case 840:
            case 842:
            case 843:
            case 850:
            case 860:
            case 870:
            case 880:
            case 890:
                ok = setGroup(&cycle, code, gw);
                break;
            case 770:
                if (options_.dialect != Dialect::Haas) {
                    issue(li, Severity::Error, true,
                          "G77 is not known to RayCAD for this control: this line is not run");
                    return Flow::Next;
                }
                ok = setGroup(&cycle, code, gw);
                break;
            case 170:
            case 180:
            case 190:
                ok = setGroup(&plane, code, gw);
                break;
            case 900:
            case 910:
                ok = setGroup(&dist, code, gw);
                break;
            case 901:
            case 911:
                ok = setGroup(&arcDist, code, gw);
                break;
            case 200:
            case 210:
                ok = setGroup(&units, code, gw);
                break;
            case 930:
            case 940:
            case 950:
                ok = setGroup(&feedMode, code, gw);
                break;
            case 400:
            case 410:
            case 420:
                ok = setGroup(&comp, code, gw);
                break;
            case 430:
            case 440:
            case 490:
                ok = setGroup(&lengthComp, code, gw);
                break;
            case 980:
            case 990:
                ok = setGroup(&ret, code, gw);
                break;
            case 40:
            case 90:
            case 100:
            case 280:
            case 300:
            case 520:
            case 530:
            case 920:
                ok = setGroup(&nonModal, code, gw);
                break;
            // Recognised, no motion and nothing the reading needs: exact stop and cutting modes, look-ahead and
            // smoothing, and the cancel codes of what RayCAD does not read.
            case 50:
            case 51:
            case 80:
            case 610:
            case 611:
            case 620:
            case 630:
            case 640:
            case 1030:
            case 1870:
            case 150:
            case 690:
            case 500:
            case 501:
            case 670:
                used_.insert('P');
                used_.insert('Q');
                used_.insert('E');
                break;
            default:
                if ((code >= 540 && code <= 590 && code % 10 == 0) || code == 541 || code == 1540 ||
                    (code >= 1100 && code <= 1290 && code % 10 == 0)) {
                    ok = setGroup(&wcs, code, gw);
                    break;
                }
                issue(li, Severity::Error, true,
                      std::string(gw->text) +
                          " is not read by RayCAD (it may move the tool, or change how moves are read): this line is "
                          "not run");
                return Flow::Next;
            }
            if (!ok)
                return Flow::Next;
        }
        ranBlock_ = true;

        // ---- modes ----
        if (units != -1) {
            const Units u = units == 200 ? Units::Inch : Units::Mm;
            if (program_.motions.empty()) {
                if (!program_.summary.unitsGiven) {
                    program_.summary.units = u;
                    program_.summary.unitsGiven = true;
                }
            } else if (u != units_) {
                issue(li, Severity::Warning, false, "The units change after the program has moved");
            }
            units_ = u;
        }
        if (feedMode != -1)
            feedMode_ = feedMode / 10;
        const bool fOnLine = w['F' - 'A'] != nullptr;
        if (fOnLine) {
            fRaw_ = w['F' - 'A']->value;
            fScale_ = scale();
        }
        if (const Word* s = w['S' - 'A'])
            spindle_ = s->value;
        if (plane != -1)
            plane_ = plane == 170 ? Plane::XY : plane == 180 ? Plane::ZX : Plane::YZ;
        if (dist != -1)
            absolute_ = dist == 900;
        if (arcDist != -1)
            arcAbsolute_ = arcDist == 901;
        if (comp != -1) {
            comp_ = comp == 410 ? 1 : comp == 420 ? 2 : 0;
        }
        if (const Word* d = w['D' - 'A']) {
            dRegister_ = static_cast<int>(std::lround(d->value));
        }
        if (comp == 410 || comp == 420) {
            used_.insert('D');
            issue(li, Severity::Note, false,
                  std::string("Cutter compensation ") + (comp == 410 ? "left (G41)" : "right (G42)") +
                      ": the control offsets the tool by its D value; the backplot shows the path as programmed");
        }
        if (lengthComp != -1)
            used_.insert('H');
        if (ret != -1)
            initialReturn_ = ret == 980;
        if (wcs != -1) {
            std::string name;
            if (code54(wcs, w, &name, li)) {
                auto& list = program_.summary.workOffsets;
                if (std::find(list.begin(), list.end(), name) == list.end()) {
                    if (!list.empty())
                        issue(li, Severity::Note, false,
                              name + ": every work offset is drawn in one frame, on top of " + list.front());
                    list.push_back(name);
                }
            }
        }

        // ---- tool, spindle, coolant, program flow (M codes) ----
        enum class Call { None, M98, M97, M99, End };
        Call call = Call::None;
        const Word* tWord = w['T' - 'A'];
        bool m6 = false;
        bool tBeforeM6 = false;
        for (const Word* mw : mWords) {
            const int code = static_cast<int>(std::lround(mw->value * 10));
            switch (code) {
            case 0:
            case 10:
                issue(li, Severity::Note, false, std::string(mw->text) + ": the program stops here");
                break;
            case 20:
            case 300:
                call = Call::End;
                break;
            case 30:
            case 40:
                spindleOn_ = true;
                spindleWarned_ = false;
                break;
            case 50:
                spindleOn_ = false;
                rigidTap_ = false;
                break;
            case 60:
                m6 = true;
                tBeforeM6 = tWord != nullptr && tWord < mw;
                break;
            case 190:
                spindleOn_ = false;
                break;
            case 290:
                rigidTap_ = true;
                break;
            case 70:
            case 80:
            case 90:
            case 830:
            case 840:
            case 880:
            case 890:
                break; // coolant
            case 970:
                call = Call::M97;
                break;
            case 980:
                call = Call::M98;
                break;
            case 990:
                call = Call::M99;
                break;
            default:
                issue(li, Severity::Warning, true,
                      std::string(mw->text) + " is not known to RayCAD: read as moving nothing");
                break;
            }
        }
        if (tWord != nullptr) {
            if (m6 && (tBeforeM6 || pendingTool_ < 0)) {
                pendingTool_ = static_cast<int>(tWord->value);
            }
        }
        if (m6) {
            if (pendingTool_ < 0) {
                issue(li, Severity::Warning, false, "Tool change (M6) with no tool number (T) before it");
            } else {
                tool_ = pendingTool_;
                auto& tools = program_.summary.tools;
                if (std::find(tools.begin(), tools.end(), tool_) == tools.end())
                    tools.push_back(tool_);
            }
            ++program_.summary.toolChanges;
            program_.summary.toolChangeSeconds += options_.toolChangeSeconds;
            spindleOn_ = false;
            rigidTap_ = false;
        }
        if (tWord != nullptr && !(m6 && tBeforeM6))
            pendingTool_ = static_cast<int>(tWord->value);
        if (call == Call::M98 || call == Call::M97 || call == Call::M99) {
            used_.insert('P');
            used_.insert('L');
        }

        // ---- non-modal codes that use the axis words ----
        bool axesUsed = false;
        const Word* axisWord[3] = {w['X' - 'A'], w['Y' - 'A'], w['Z' - 'A']};
        const bool anyAxis = axisWord[0] != nullptr || axisWord[1] != nullptr || axisWord[2] != nullptr;
        if (nonModal == 40) {
            double seconds = 0;
            if (const Word* p = w['P' - 'A']) {
                seconds = dwellOfP(*p);
                used_.insert('P');
            } else if (const Word* x = axisWord[0] != nullptr ? axisWord[0] : w['U' - 'A']) {
                seconds = x->value;
                used_.insert(x->letter);
            }
            axesUsed = true;
            if (seconds > 0)
                addMotion(li, MotionKind::Dwell, pos_, pos_, false, 0, seconds);
        } else if (nonModal == 100) {
            issue(li, Severity::Note, false,
                  "G10 sets offsets or parameters on the control: RayCAD does not apply it to the drawing");
            for (char c = 'A'; c <= 'Z'; ++c)
                used_.insert(c);
            axesUsed = true;
        } else if (nonModal == 280 || nonModal == 300) {
            // The intermediate point is a real move; the reference point is not known in work coordinates.
            V3 mid = pos_;
            std::string axes;
            for (int a = 0; a < 3; ++a) {
                if (axisWord[a] == nullptr)
                    continue;
                const double v = length(*axisWord[a], li);
                mid[a] = absolute_ ? v + local_[a] : pos_[a] + v;
                axes += static_cast<char>('X' + a);
            }
            if (!axes.empty()) {
                bool moves = false;
                for (int a = 0; a < 3; ++a)
                    moves =
                        moves || (!std::isnan(mid[a]) && !std::isnan(pos_[a]) && std::fabs(mid[a] - pos_[a]) > 1e-9);
                if (moves) {
                    addMotion(li, MotionKind::Rapid, pos_, mid, false);
                    pos_ = mid;
                }
                for (int a = 0; a < 3; ++a)
                    if (axisWord[a] != nullptr)
                        pos_[a] = kNan;
                issue(li, Severity::Note, false,
                      std::string(nonModal == 280 ? "G28" : "G30") + " returns " + axes +
                          " to the machine's reference point, whose place in work coordinates RayCAD does not know: "
                          "that move is not drawn");
            }
            axesUsed = true;
        } else if (nonModal == 530) {
            std::string axes;
            for (int a = 0; a < 3; ++a) {
                if (axisWord[a] != nullptr) {
                    pos_[a] = kNan;
                    axes += static_cast<char>('X' + a);
                }
            }
            if (!axes.empty())
                issue(li, Severity::Note, false,
                      "G53 moves " + axes +
                          " in machine coordinates, whose place in work coordinates RayCAD does not know: not drawn");
            axesUsed = true;
        } else if (nonModal == 520) {
            for (int a = 0; a < 3; ++a)
                if (axisWord[a] != nullptr)
                    local_[a] = length(*axisWord[a], li);
            issue(li, Severity::Note, false, "G52 local shift: applied to the moves that follow");
            axesUsed = true;
        } else if (nonModal == 920) {
            for (int a = 0; a < 3; ++a) {
                if (axisWord[a] == nullptr)
                    continue;
                const double v = length(*axisWord[a], li);
                if (std::isnan(pos_[a])) {
                    issue(li, Severity::Error, false,
                          "G92 while the position is not known: not applied, so the moves that follow may be drawn in "
                          "the wrong place");
                } else {
                    local_[a] = pos_[a] - v;
                }
            }
            issue(li, Severity::Note, false, "G92 sets the position: applied as a shift of the moves that follow");
            axesUsed = true;
        }

        // ---- motion: canned cycles first, then G0 to G3 ----
        if (motion != -1) {
            motion_ = motion / 10;
            cycle_ = -1; // a group 01 code cancels a canned cycle
        }
        if (cycle == 800) {
            cycle_ = -1;
        } else if (cycle != -1) {
            if (cycle_ == -1)
                initial_ = pos_[2]; // the initial level: Z when the cycle mode starts
            cycle_ = cycle;
        }
        const bool rOnLine = w['R' - 'A'] != nullptr;
        if (!axesUsed && cycle_ != -1) {
            if (anyAxis || rOnLine || cycle != -1) {
                if (!runCycle(li, w, fOnLine, cycle != -1))
                    return Flow::Next;
            }
        } else if (!axesUsed && anyAxis) {
            V3 target = pos_;
            for (int a = 0; a < 3; ++a) {
                if (axisWord[a] == nullptr)
                    continue;
                const double v = length(*axisWord[a], li);
                target[a] = absolute_ ? v + local_[a] : pos_[a] + v;
            }
            if (motion_ < 0) {
                issue(li, Severity::Error, true, "Axis words with no G0, G1, G2 or G3 in effect: this line is not run");
                return Flow::Next;
            }
            if (motion_ <= 1) {
                linear(li, target, motion_ == 0, fOnLine);
            } else {
                arc(li, target, motion_ == 2, w, fOnLine);
            }
        } else if (!axesUsed && (motion_ == 2 || motion_ == 3) && motion != -1 &&
                   (w['I' - 'A'] != nullptr || w['J' - 'A'] != nullptr || w['K' - 'A'] != nullptr)) {
            arc(li, pos_, motion_ == 2, w, fOnLine); // a full circle: centre words and no axis words
        }

        // ---- words this line did not use ----
        for (const char c : {'P', 'Q', 'R', 'I', 'J', 'K', 'L', 'E', 'H', 'D', 'U'}) {
            if (w[c - 'A'] != nullptr && used_.count(c) == 0 && !axesUsed)
                issue(li, Severity::Warning, false,
                      std::string("The ") + c + " word is not used by this line: ignored");
        }

        // ---- program flow ----
        switch (call) {
        case Call::End:
            return Flow::End;
        case Call::M99:
            if (stack_.empty()) {
                issue(li, Severity::Note, false, "M99 in the main program (it would start it again): read as its end");
                return Flow::End;
            } else {
                Frame& f = stack_.back();
                if (f.repeatsLeft > 1) {
                    --f.repeatsLeft;
                    *next = f.startLine;
                } else {
                    *next = f.returnLine;
                    stack_.pop_back();
                }
                return Flow::Jump;
            }
        case Call::M98:
        case Call::M97: {
            const Word* p = w['P' - 'A'];
            if (p == nullptr) {
                issue(li, Severity::Error, true, "Subprogram call without P: not run");
                return Flow::Next;
            }
            long number = static_cast<long>(std::lround(p->value));
            long repeats = 1;
            if (const Word* l = w['L' - 'A'])
                repeats = static_cast<long>(std::lround(l->value));
            std::uint32_t start = 0;
            if (call == Call::M97) {
                const auto it = labels_.find(number);
                if (it == labels_.end()) {
                    issue(li, Severity::Error, true,
                          "M97: no line N" + std::to_string(number) + " in this file: the subroutine is not run");
                    return Flow::Next;
                }
                start = it->second;
            } else {
                auto it = headers_.find(number);
                if (it == headers_.end() && number > 9999 && w['L' - 'A'] == nullptr) {
                    // Fanuc: M98 Pxxxxyyyy calls O yyyy xxxx times.
                    const auto split = headers_.find(number % 10000);
                    if (split != headers_.end()) {
                        repeats = number / 10000;
                        issue(li, Severity::Note, false,
                              "Read as " + std::to_string(repeats) + " calls of O" + std::to_string(number % 10000));
                        it = split;
                    }
                }
                if (it == headers_.end()) {
                    issue(li, Severity::Error, true,
                          "M98 calls O" + std::to_string(number) +
                              ", which is not in this file (a program stored on the control): its moves are missing "
                              "from the drawing");
                    return Flow::Next;
                }
                start = it->second + 1;
            }
            if (repeats <= 0)
                return Flow::Next;
            if (stack_.size() >= kMaxCallDepth) {
                issue(li, Severity::Error, false, "Subprograms nested too deep: this call is not run");
                return Flow::Next;
            }
            stack_.push_back(Frame{li + 1, start, repeats});
            *next = start;
            return Flow::Jump;
        }
        case Call::None:
            break;
        }
        return Flow::Next;
    }

    bool code54(int wcs, const std::array<const Word*, 26>& w, std::string* name, std::uint32_t li)
    {
        if (wcs == 541 || wcs == 1540) {
            const Word* p = w['P' - 'A'];
            used_.insert('P');
            if (p == nullptr) {
                issue(li, Severity::Warning, false, std::string(wcs == 541 ? "G54.1" : "G154") + " without P");
                return false;
            }
            *name = std::string(wcs == 541 ? "G54.1 P" : "G154 P") + std::to_string(std::lround(p->value));
            return true;
        }
        *name = "G" + std::to_string(wcs / 10);
        return true;
    }

    bool runCycle(std::uint32_t li, const std::array<const Word*, 26>& w, bool fOnLine, bool cycleOnLine)
    {
        (void)cycleOnLine;
        const Word* x = w['X' - 'A'];
        const Word* y = w['Y' - 'A'];
        const Word* z = w['Z' - 'A'];
        const Word* r = w['R' - 'A'];
        used_.insert('R');
        if (std::isnan(initial_)) {
            issue(li, Severity::Error, false,
                  "Canned cycle while Z is not known (after G28 or G53, or at the start): not run");
            return false;
        }
        if (r != nullptr) {
            const double v = length(*r, li);
            cycleR_ = absolute_ ? v + local_[2] : initial_ + v;
        }
        if (z != nullptr) {
            const double v = length(*z, li);
            if (absolute_) {
                cycleZ_ = v + local_[2];
            } else if (!std::isnan(cycleR_)) {
                cycleZ_ = cycleR_ + v;
            }
        }
        if (const Word* q = w['Q' - 'A']) {
            used_.insert('Q');
            cycleQ_ = std::fabs(length(*q, li));
        }
        if (const Word* p = w['P' - 'A']) {
            used_.insert('P');
            cycleDwell_ = dwellOfP(*p);
        }
        double shiftX = 0, shiftY = 0;
        const bool shifted =
            cycle_ == 760 || cycle_ == 770 || (cycle_ == 870 && options_.dialect == Dialect::FanucLike);
        if (shifted) {
            const Word* i = w['I' - 'A'];
            const Word* j = w['J' - 'A'];
            if (options_.dialect == Dialect::Haas && (i != nullptr || j != nullptr)) {
                used_.insert('I');
                used_.insert('J');
                shiftX = i != nullptr ? length(*i, li) : 0.0;
                shiftY = j != nullptr ? length(*j, li) : 0.0;
            } else {
                shiftX = std::isnan(cycleQ_) ? 0.0 : cycleQ_;
                issue(li, Severity::Note, false,
                      "The tool's shift away from the wall (Q) goes in a direction set by a control parameter: drawn "
                      "along +X");
            }
            if (shiftX == 0 && shiftY == 0)
                issue(li, Severity::Warning, false, "Boring cycle without a shift (Q): drawn with none");
        }
        long repeats = 1;
        const Word* rep = w['L' - 'A'];
        if (rep == nullptr && options_.dialect == Dialect::FanucLike)
            rep = w['K' - 'A'];
        if (rep != nullptr) {
            used_.insert(rep->letter);
            repeats = static_cast<long>(std::lround(rep->value));
        }
        if (std::isnan(cycleZ_) || std::isnan(cycleR_)) {
            issue(li, Severity::Error, false, "Canned cycle without Z or R: not run");
            return false;
        }
        if (!(cycleZ_ < cycleR_) && !(cycle_ == 870 && options_.dialect == Dialect::FanucLike) &&
            !(cycle_ == 770 && options_.dialect == Dialect::Haas))
            issue(li, Severity::Warning, false, "The cycle's Z is not below its R plane");
        const bool backBore = (cycle_ == 870 && options_.dialect == Dialect::FanucLike) ||
                              (cycle_ == 770 && options_.dialect == Dialect::Haas);
        if (backBore && !(cycleR_ < cycleZ_))
            issue(li, Severity::Warning, false,
                  "Back boring starts at R below the bore and cuts upward to Z: here R is not below Z");
        if (backBore && !initialReturn_)
            issue(li, Severity::Note, false, "Back boring returns to the initial level whatever G99 says");
        if (repeats <= 0)
            return true; // K0 / L0: the cycle's data is stored, no hole
        if (repeats > 10000) {
            issue(li, Severity::Error, false, "More than 10000 repeats: not run");
            return false;
        }
        CycleRun c{cycle_,
                   cycleR_,
                   cycleZ_,
                   std::isnan(cycleQ_) ? 0.0 : cycleQ_,
                   cycleDwell_,
                   initial_,
                   initialReturn_ || backBore,
                   shiftX,
                   shiftY};
        for (long k = 0; k < repeats; ++k) {
            double hx = pos_[0], hy = pos_[1];
            if (x != nullptr) {
                const double v = length(*x, li);
                hx = absolute_ ? v + local_[0] : pos_[0] + v;
            }
            if (y != nullptr) {
                const double v = length(*y, li);
                hy = absolute_ ? v + local_[1] : pos_[1] + v;
            }
            if (std::isnan(hx) || std::isnan(hy)) {
                issue(li, Severity::Error, false, "Canned cycle at a position that is not known: not run");
                return false;
            }
            hole(li, hx, hy, c, fOnLine);
        }
        return true;
    }

    // ---------- after the run: positions not known, lengths, times, limits ----------
    void finish()
    {
        auto& motions = program_.motions;
        // Fill each axis's unknown values with its next known value, else its last.
        for (int a = 0; a < 3; ++a) {
            auto get = [&](std::size_t k) -> double& {
                Motion& m = motions[k / 2];
                Vec3& v = (k % 2 == 0) ? m.from : m.to;
                return a == 0 ? v.x : a == 1 ? v.y : v.z;
            };
            const std::size_t count = motions.size() * 2;
            double nextKnown = kNan;
            std::vector<double> after(count, kNan);
            for (std::size_t k = count; k-- > 0;) {
                if (!std::isnan(get(k)))
                    nextKnown = get(k);
                after[k] = nextKnown;
            }
            double lastKnown = kNan;
            bool noted = false;
            for (std::size_t k = 0; k < count; ++k) {
                double& v = get(k);
                if (!std::isnan(v)) {
                    lastKnown = v;
                    noted = false;
                    continue;
                }
                v = !std::isnan(after[k]) ? after[k] : !std::isnan(lastKnown) ? lastKnown : 0.0;
                if (!noted) {
                    issue(motions[k / 2].line, Severity::Note, false,
                          std::string("Where ") + static_cast<char>('X' + a) +
                              " is before this move is not known (program start, G28 or G53): drawn at its next "
                              "known value");
                    noted = true;
                }
            }
        }
        Summary& s = program_.summary;
        const double inf = std::numeric_limits<double>::infinity();
        Box3 box{{inf, inf, inf}, {-inf, -inf, -inf}};
        auto grow = [&](const Vec3& p) {
            box.min = {std::min(box.min.x, p.x), std::min(box.min.y, p.y), std::min(box.min.z, p.z)};
            box.max = {std::max(box.max.x, p.x), std::max(box.max.y, p.y), std::max(box.max.z, p.z)};
        };
        for (Motion& m : motions) {
            if (m.kind == MotionKind::ArcCW || m.kind == MotionKind::ArcCCW) {
                const Axes ax = axesOf(m.plane);
                const V3 from{m.from.x, m.from.y, m.from.z}, to{m.to.x, m.to.y, m.to.z};
                V3 c{m.centre.x, m.centre.y, m.centre.z};
                c[ax.n] = from[ax.n];
                m.centre = vec(c);
                const double r = dmath::hypot(from[ax.a] - c[ax.a], from[ax.b] - c[ax.b]);
                const double a0 = dmath::atan2(from[ax.b] - c[ax.b], from[ax.a] - c[ax.a]);
                const double a1 = dmath::atan2(to[ax.b] - c[ax.b], to[ax.a] - c[ax.a]);
                const bool cw = m.kind == MotionKind::ArcCW;
                double sweep = cw ? normalise2pi(a0 - a1) : normalise2pi(a1 - a0);
                const bool same = std::fabs(from[ax.a] - to[ax.a]) < 1e-9 && std::fabs(from[ax.b] - to[ax.b]) < 1e-9;
                if (same || sweep < 1e-12)
                    sweep = 2 * kPi;
                const double dn = to[ax.n] - from[ax.n];
                const double len = dmath::hypot(r * sweep, dn);
                grow(m.from);
                grow(m.to);
                const double ca[4] = {1, 0, -1, 0}, sa[4] = {0, 1, 0, -1};
                for (int k = 0; k < 4; ++k) {
                    const double th = k * kPi / 2;
                    const double d = cw ? normalise2pi(a0 - th) : normalise2pi(th - a0);
                    if (d <= sweep) {
                        V3 p = from;
                        p[ax.a] = c[ax.a] + r * ca[k];
                        p[ax.b] = c[ax.b] + r * sa[k];
                        grow(vec(p));
                    }
                }
                s.cutLengthMm += len;
                if (m.seconds <= 0 && m.feed > 0)
                    m.seconds = len / m.feed * 60.0;
                s.feedSeconds += m.seconds;
                continue;
            }
            grow(m.from);
            grow(m.to);
            const double dx = m.to.x - m.from.x, dy = m.to.y - m.from.y, dz = m.to.z - m.from.z;
            const double len = dmath::sqrt(dx * dx + dy * dy + dz * dz);
            switch (m.kind) {
            case MotionKind::Rapid:
                s.rapidLengthMm += len;
                m.seconds = options_.rapidMmPerMin > 0 ? len / options_.rapidMmPerMin * 60.0 : 0.0;
                s.rapidSeconds += m.seconds;
                break;
            case MotionKind::Linear:
                s.cutLengthMm += len;
                if (m.seconds <= 0 && m.feed > 0)
                    m.seconds = len / m.feed * 60.0;
                s.feedSeconds += m.seconds;
                break;
            case MotionKind::Dwell:
                s.dwellSeconds += m.seconds;
                break;
            default:
                break;
            }
        }
        s.hasMotion = !motions.empty();
        s.limits = s.hasMotion ? box : Box3{};
        std::stable_sort(program_.issues.begin(), program_.issues.end(),
                         [](const Issue& a, const Issue& b) { return a.line < b.line; });
        std::set<std::uint32_t> unknown;
        for (const Issue& i : program_.issues) {
            if (i.unrecognised)
                unknown.insert(i.line);
            switch (i.severity) {
            case Severity::Error:
                ++s.errors;
                break;
            case Severity::Warning:
                ++s.warnings;
                break;
            case Severity::Note:
                ++s.notes;
                break;
            }
        }
        s.unrecognisedLines.assign(unknown.begin(), unknown.end());
    }

    const ReadOptions& options_;
    CancelToken cancel_;
    std::vector<std::string_view> lines_;
    std::map<long, std::uint32_t> headers_; // O number -> its line
    std::set<std::uint32_t> headerLines_;
    std::map<long, std::uint32_t> labels_; // N number -> its first line
    Program program_;
    std::set<std::pair<std::uint32_t, std::string>> issueSeen_;
    std::vector<Frame> stack_;
    std::set<char> used_;
    std::size_t blocks_ = 0;
    bool ranBlock_ = false;

    Units units_ = Units::Mm;
    V3 pos_{};
    V3 local_{0, 0, 0}; // G52 / G92 shift
    Plane plane_ = Plane::XY;
    bool absolute_ = true;
    bool arcAbsolute_ = false;
    int motion_ = -1; // 0..3, -1 none yet
    int cycle_ = -1;  // tenths (810, 842, ...), -1 none
    int feedMode_ = 94;
    double fRaw_ = 0, fScale_ = 1;
    double spindle_ = 0;
    bool spindleOn_ = false, spindleWarned_ = false, rigidTap_ = false;
    int tool_ = -1, pendingTool_ = -1;
    std::uint8_t comp_ = 0; // G40 / G41 / G42 in force
    int dRegister_ = -1;
    bool initialReturn_ = true; // G98
    double initial_ = kNan, cycleR_ = kNan, cycleZ_ = kNan, cycleQ_ = kNan, cycleDwell_ = 0;
};

} // namespace

Result<Program> read(std::string_view text, const ReadOptions& options, const CancelToken& cancel)
{
    Reader reader(text, options, cancel);
    return reader.run();
}

std::vector<std::size_t> lineStarts(std::string_view text)
{
    std::vector<std::size_t> out{0};
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\n' || text[i] == '\r') {
            if (text[i] == '\r' && i + 1 < text.size() && text[i + 1] == '\n')
                ++i;
            if (i + 1 < text.size())
                out.push_back(i + 1);
        }
    }
    return out;
}

} // namespace ray::gcode
