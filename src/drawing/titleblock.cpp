// Title block templates (titleblock.h): RayCAD's own, and the JSON form.
#include <ray_drawing/titleblock.h>

#include "tjson.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <set>
#include <type_traits>

namespace ray::drawing {
namespace {

using tjson::Value;

constexpr int kSchema = 2;      // the newest this version reads
constexpr int kSchemaPlain = 1; // a template without pictures or wrapping cells is written as schema 1

// ---------- Base64 (RFC 4648, with padding) ----------
constexpr char kBase64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string base64Encode(std::string_view in)
{
    std::string out;
    out.reserve((in.size() + 2) / 3 * 4);
    std::size_t i = 0;
    for (; i + 2 < in.size(); i += 3) {
        const auto n = (static_cast<std::uint32_t>(static_cast<unsigned char>(in[i])) << 16) |
                       (static_cast<std::uint32_t>(static_cast<unsigned char>(in[i + 1])) << 8) |
                       static_cast<unsigned char>(in[i + 2]);
        out += kBase64[(n >> 18) & 63];
        out += kBase64[(n >> 12) & 63];
        out += kBase64[(n >> 6) & 63];
        out += kBase64[n & 63];
    }
    if (i < in.size()) {
        auto n = static_cast<std::uint32_t>(static_cast<unsigned char>(in[i])) << 16;
        if (i + 1 < in.size()) {
            n |= static_cast<std::uint32_t>(static_cast<unsigned char>(in[i + 1])) << 8;
        }
        out += kBase64[(n >> 18) & 63];
        out += kBase64[(n >> 12) & 63];
        out += i + 1 < in.size() ? kBase64[(n >> 6) & 63] : '=';
        out += '=';
    }
    return out;
}

// nullopt when it is not base64 (whitespace is not allowed; the padding must be right).
std::optional<std::string> base64Decode(std::string_view in)
{
    if (in.size() % 4 != 0) {
        return std::nullopt;
    }
    const auto value = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') {
            return c - 'A';
        }
        if (c >= 'a' && c <= 'z') {
            return c - 'a' + 26;
        }
        if (c >= '0' && c <= '9') {
            return c - '0' + 52;
        }
        return c == '+' ? 62 : c == '/' ? 63 : -1;
    };
    std::string out;
    out.reserve(in.size() / 4 * 3);
    for (std::size_t i = 0; i < in.size(); i += 4) {
        const bool last = i + 4 == in.size();
        const int pad = last ? (in[i + 3] == '=' ? (in[i + 2] == '=' ? 2 : 1) : 0) : 0;
        std::uint32_t n = 0;
        for (int k = 0; k < 4; ++k) {
            const char c = in[i + static_cast<std::size_t>(k)];
            int v = 0;
            if (k >= 4 - pad) {
                if (c != '=') {
                    return std::nullopt;
                }
            } else if ((v = value(c)) < 0) {
                return std::nullopt;
            }
            n = (n << 6) | static_cast<std::uint32_t>(v);
        }
        out += static_cast<char>((n >> 16) & 0xFF);
        if (pad < 2) {
            out += static_cast<char>((n >> 8) & 0xFF);
        }
        if (pad < 1) {
            out += static_cast<char>(n & 0xFF);
        }
    }
    return out;
}

std::uint32_t bigEndian(std::string_view s, std::size_t at, int bytes)
{
    std::uint32_t v = 0;
    for (int k = 0; k < bytes; ++k) {
        v = (v << 8) | static_cast<unsigned char>(s[at + static_cast<std::size_t>(k)]);
    }
    return v;
}

// A JPEG's size: the first start-of-frame marker's (SOF0 to SOF15 but DHT, JPG and DAC).
std::optional<std::pair<int, int>> jpegSize(std::string_view s)
{
    std::size_t i = 2;
    while (i + 4 <= s.size()) {
        if (static_cast<unsigned char>(s[i]) != 0xFF) {
            return std::nullopt;
        }
        const auto marker = static_cast<unsigned char>(s[i + 1]);
        if (marker == 0xFF) {
            ++i; // fill byte
            continue;
        }
        if (marker == 0xD8 || (marker >= 0xD0 && marker <= 0xD7) || marker == 0x01) {
            i += 2; // no length
            continue;
        }
        if (marker == 0xD9 || marker == 0xDA) {
            return std::nullopt; // the image data before any frame header
        }
        const std::uint32_t length = bigEndian(s, i + 2, 2);
        if (length < 2) {
            return std::nullopt;
        }
        if (marker >= 0xC0 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC) {
            if (i + 9 > s.size()) {
                return std::nullopt;
            }
            return std::pair<int, int>{static_cast<int>(bigEndian(s, i + 7, 2)),
                                       static_cast<int>(bigEndian(s, i + 5, 2))};
        }
        i += 2 + length;
    }
    return std::nullopt;
}

Error imageError(const std::string& what)
{
    return Error{ErrorCode::FormatError, what, {}};
}

TitleCell cell(double x, double y, double w, double h, std::string label, std::string field, double textHeight,
               TextAlign align = TextAlign::Left)
{
    TitleCell c;
    c.x = x;
    c.y = y;
    c.w = w;
    c.h = h;
    c.label = std::move(label);
    c.field = std::move(field);
    c.textHeight = textHeight;
    c.align = align;
    return c;
}

RevisionTableColumn column(RevisionColumn key, std::string title, double width)
{
    RevisionTableColumn c;
    c.key = key;
    c.title = std::move(title);
    c.width = width;
    return c;
}

NoteLine noteText(std::string text)
{
    NoteLine l;
    l.text = std::move(text);
    return l;
}
NoteLine noteField(std::string field)
{
    NoteLine l;
    l.field = std::move(field);
    return l;
}

constexpr std::pair<const char*, TextAlign> kAligns[] = {
    {"left", TextAlign::Left}, {"centre", TextAlign::Centre}, {"right", TextAlign::Right}};
constexpr std::pair<const char*, LineWeight> kWeights[] = {{"thin", LineWeight::Thin}, {"thick", LineWeight::Thick}};
constexpr std::pair<const char*, ZoneMarkers::From> kFroms[] = {{"topLeft", ZoneMarkers::From::TopLeft},
                                                                {"bottomRight", ZoneMarkers::From::BottomRight}};
constexpr std::pair<const char*, RevisionColumn> kColumns[] = {{"rev", RevisionColumn::Rev},
                                                               {"description", RevisionColumn::Description},
                                                               {"date", RevisionColumn::Date},
                                                               {"approved", RevisionColumn::Approved}};
constexpr std::pair<const char*, RevisionTable::Anchor> kAnchors[] = {{"aboveTitle", RevisionTable::Anchor::AboveTitle},
                                                                      {"topRight", RevisionTable::Anchor::TopRight}};

template <class E, std::size_t N>
const char* nameOf(E value, const std::pair<const char*, E> (&names)[N])
{
    for (const auto& [n, v] : names) {
        if (v == value) {
            return n;
        }
    }
    return names[0].first;
}

// ---------- Reading ----------
// Errors: "<where>: '<key>' <what>", where is "cell 3", "revisions column 2", ... ("" the template itself).
class Reader {
public:
    Reader(const Value& v, std::string where) : v_(v), where_(std::move(where)) {}

    tl::unexpected<Error> error(std::string_view key, const std::string& what) const
    {
        std::string m = where_.empty() ? std::string() : where_ + ": ";
        m += key.empty() ? what : "'" + std::string(key) + "' " + what;
        return tl::unexpected(Error{ErrorCode::FormatError, m, {}});
    }
    Status object(std::initializer_list<std::string_view> known) const
    {
        if (!v_.isObject()) {
            return error("", "must be an object");
        }
        for (const auto& [k, value] : v_.asObject()) {
            if (std::find(known.begin(), known.end(), k) == known.end()) {
                std::string list;
                for (std::string_view n : known) {
                    list += (list.empty() ? "" : ", ") + std::string(n);
                }
                return error(k, "is not a key of a title block template here (the keys are " + list + ")");
            }
        }
        return {};
    }
    const Value* find(std::string_view key) const { return v_.find(key); }
    Result<std::string> text(std::string_view key, std::optional<std::string> fallback = std::nullopt,
                             std::size_t maxLength = 200) const
    {
        const Value* x = v_.find(key);
        if (x == nullptr) {
            if (fallback) {
                return *fallback;
            }
            return error(key, "is missing");
        }
        if (!x->isString()) {
            return error(key, "must be text in double quotes");
        }
        if (x->asString().size() > maxLength) {
            return error(key, "is too long (at most " + std::to_string(maxLength) + " bytes)");
        }
        return x->asString();
    }
    Result<double> number(std::string_view key, std::optional<double> fallback, double lo, double hi,
                          bool loOpen = false) const
    {
        const Value* x = v_.find(key);
        if (x == nullptr) {
            if (fallback) {
                return *fallback;
            }
            return error(key, "is missing");
        }
        const auto range = [&] {
            return std::string(loOpen ? "a number above " : "a number from ") + tjson::writeCompact(Value::number(lo)) +
                   (loOpen ? " up to " : " to ") + tjson::writeCompact(Value::number(hi));
        };
        if (!x->isNumber()) {
            return error(key, "must be " + range());
        }
        const double d = x->asNumber();
        if ((loOpen ? !(d > lo) : !(d >= lo)) || !(d <= hi)) {
            return error(key, "must be " + range() + " (it is " + tjson::writeCompact(*x) + ")");
        }
        return d;
    }
    Result<bool> flag(std::string_view key, bool fallback) const
    {
        const Value* x = v_.find(key);
        if (x == nullptr) {
            return fallback;
        }
        if (!x->isBool()) {
            return error(key, "must be true or false");
        }
        return x->asBool();
    }
    template <class E, std::size_t N>
    Result<E> choice(std::string_view key, const std::pair<const char*, E> (&names)[N],
                     std::type_identity_t<std::optional<E>> fallback) const
    {
        const Value* x = v_.find(key);
        if (x == nullptr && fallback) {
            return *fallback;
        }
        std::string allowed;
        for (const auto& [n, value] : names) {
            if (x != nullptr && x->isString() && x->asString() == n) {
                return value;
            }
            allowed += (allowed.empty() ? "\"" : ", \"") + std::string(n) + "\"";
        }
        return error(key, x == nullptr ? "is missing (one of " + allowed + ")" : "must be one of " + allowed);
    }

private:
    const Value& v_;
    std::string where_;
};

#define RAY_TB_TRY(var, expr)                                                                                          \
    auto var = (expr);                                                                                                 \
    if (!var) {                                                                                                        \
        return tl::unexpected(var.error());                                                                            \
    }

constexpr double kMaxLength = 2000; // mm: no sheet is larger
constexpr double kMinText = 0.5, kMaxText = 50;

bool fieldNameOk(const std::string& s)
{
    if (s.empty() || s.size() > 64 || !((s[0] >= 'a' && s[0] <= 'z') || (s[0] >= 'A' && s[0] <= 'Z'))) {
        return false;
    }
    return std::all_of(s.begin(), s.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.' ||
               c == '-';
    });
}
bool idOk(const std::string& s)
{
    return !s.empty() && s.size() <= 64 && s[0] != '.' && std::all_of(s.begin(), s.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.' ||
               c == '-';
    });
}

Result<std::string> fieldOf(const Reader& r)
{
    RAY_TB_TRY(f, r.text("field", std::string(), 64));
    if (!f->empty() && !fieldNameOk(*f)) {
        return r.error("field",
                       "must be a field name: a letter, then letters, digits, '_', '.' or '-' (it is \"" + *f + "\")");
    }
    return *f;
}

Result<TitleCell> readCell(const Value& v, const std::string& where, double blockW, double blockH)
{
    Reader r(v, where);
    if (auto ok = r.object({"align", "comment", "field", "height", "image", "label", "labelHeight", "lineWeight",
                            "minTextHeight", "projectionSymbol", "text", "textHeight", "width", "wrap", "x", "y"});
        !ok) {
        return tl::unexpected(ok.error());
    }
    TitleCell c;
    RAY_TB_TRY(x, r.number("x", std::nullopt, 0, kMaxLength));
    RAY_TB_TRY(y, r.number("y", std::nullopt, 0, kMaxLength));
    RAY_TB_TRY(w, r.number("width", std::nullopt, 0, kMaxLength, true));
    RAY_TB_TRY(h, r.number("height", std::nullopt, 0, kMaxLength, true));
    RAY_TB_TRY(label, r.text("label", std::string()));
    RAY_TB_TRY(labelHeight, r.number("labelHeight", 1.8, kMinText, 20));
    RAY_TB_TRY(field, fieldOf(r));
    RAY_TB_TRY(text, r.text("text", std::string()));
    RAY_TB_TRY(textHeight, r.number("textHeight", 3.5, kMinText, kMaxText));
    RAY_TB_TRY(align, r.choice("align", kAligns, TextAlign::Left));
    RAY_TB_TRY(weight, r.choice("lineWeight", kWeights, LineWeight::Thin));
    RAY_TB_TRY(symbol, r.flag("projectionSymbol", false));
    RAY_TB_TRY(wrap, r.flag("wrap", false));
    RAY_TB_TRY(minTextHeight, r.number("minTextHeight", 0.0, kMinText, kMaxText));
    RAY_TB_TRY(comment, r.text("comment", std::string(), 2000));
    // The picture: base64 of at most kMaxRasterImageBytes (4 characters per 3 bytes).
    RAY_TB_TRY(image, r.text("image", std::string(), (kMaxRasterImageBytes + 2) / 3 * 4));
    if (r.find("image") != nullptr) {
        const auto bytes = base64Decode(*image);
        if (!bytes) {
            return r.error("image", "must be a PNG or JPEG file in base64 (letters, digits, '+', '/', '=' padding)");
        }
        auto picture = rasterImageFromBytes(std::move(*bytes));
        if (!picture) {
            return r.error("image", "cannot be used: " + picture.error().message);
        }
        c.image = std::move(*picture);
    }
    c.x = *x;
    c.y = *y;
    c.w = *w;
    c.h = *h;
    c.label = std::move(*label);
    c.labelHeight = *labelHeight;
    c.field = std::move(*field);
    c.text = std::move(*text);
    c.textHeight = *textHeight;
    c.align = *align;
    c.lineWeight = *weight;
    c.projectionSymbol = *symbol;
    c.wrap = *wrap;
    c.minTextHeight = r.find("minTextHeight") != nullptr ? *minTextHeight : 0.0;
    c.comment = std::move(*comment);
    if (!c.field.empty() && !c.text.empty()) {
        return r.error("text", "and 'field' cannot both be given (a cell shows a field or fixed text)");
    }
    if (c.projectionSymbol && (!c.field.empty() || !c.text.empty())) {
        return r.error("projectionSymbol", "is true, so the cell cannot also have a 'field' or 'text'");
    }
    if (!c.image.empty() && (c.projectionSymbol || !c.field.empty() || !c.text.empty())) {
        return r.error("image", "is given, so the cell cannot also have a 'field', 'text' or the projection symbol");
    }
    if (c.wrap && (c.projectionSymbol || !c.image.empty())) {
        return r.error("wrap", "is only for a cell with text (this one has a picture or the projection symbol)");
    }
    if (r.find("minTextHeight") != nullptr) {
        if (!c.wrap) {
            return r.error("minTextHeight", "is only for a cell whose text wraps (\"wrap\": true)");
        }
        if (c.minTextHeight > c.textHeight) {
            return r.error("minTextHeight",
                           "must not be above 'textHeight' (" + tjson::writeCompact(Value::number(c.textHeight)) + ")");
        }
    }
    constexpr double eps = 1e-6;
    if (c.x + c.w > blockW + eps || c.y + c.h > blockH + eps) {
        return r.error("", "lies outside the title block (it reaches x " +
                               tjson::writeCompact(Value::number(c.x + c.w)) + ", y " +
                               tjson::writeCompact(Value::number(c.y + c.h)) + "; the block is " +
                               tjson::writeCompact(Value::number(blockW)) + " x " +
                               tjson::writeCompact(Value::number(blockH)) + ")");
    }
    if (!c.label.empty() && c.labelHeight + 1 > c.h) {
        return r.error("labelHeight",
                       "leaves no room in the cell (the cell is " + tjson::writeCompact(Value::number(c.h)) + " high)");
    }
    return c;
}

Result<RevisionTable> readRevisions(const Value& v)
{
    Reader r(v, "revisions");
    if (auto ok = r.object({"anchor", "columns", "maxRows", "rowHeight", "showEmpty", "textHeight", "title"}); !ok) {
        return tl::unexpected(ok.error());
    }
    RevisionTable t;
    RAY_TB_TRY(anchor, r.choice("anchor", kAnchors, std::nullopt));
    RAY_TB_TRY(title, r.text("title", std::string()));
    RAY_TB_TRY(rowHeight, r.number("rowHeight", std::nullopt, 2, 50));
    RAY_TB_TRY(textHeight, r.number("textHeight", 2.5, kMinText, kMaxText));
    RAY_TB_TRY(maxRows, r.number("maxRows", 8, 1, 100));
    RAY_TB_TRY(showEmpty, r.flag("showEmpty", false));
    if (*maxRows != std::floor(*maxRows)) {
        return r.error("maxRows", "must be a whole number");
    }
    if (*textHeight >= *rowHeight) {
        return r.error("textHeight", "must be less than 'rowHeight'");
    }
    t.anchor = *anchor;
    t.title = std::move(*title);
    t.rowHeight = *rowHeight;
    t.textHeight = *textHeight;
    t.maxRows = static_cast<int>(*maxRows);
    t.showEmpty = *showEmpty;
    const Value* cols = r.find("columns");
    if (cols == nullptr || !cols->isArray() || cols->asArray().empty() || cols->asArray().size() > 4) {
        return r.error("columns", "must be a list of one to four columns ({\"key\", \"title\", \"width\"})");
    }
    std::set<RevisionColumn> seen;
    for (std::size_t i = 0; i < cols->asArray().size(); ++i) {
        Reader c(cols->asArray()[i], "revisions column " + std::to_string(i + 1));
        if (auto ok = c.object({"key", "title", "width"}); !ok) {
            return tl::unexpected(ok.error());
        }
        RAY_TB_TRY(key, c.choice("key", kColumns, std::nullopt));
        RAY_TB_TRY(ctitle, c.text("title", std::string()));
        RAY_TB_TRY(width, c.number("width", std::nullopt, 0, kMaxLength, true));
        if (!seen.insert(*key).second) {
            return c.error("key", std::string("\"") + nameOf(*key, kColumns) + "\" is given twice");
        }
        t.columns.push_back(column(*key, std::move(*ctitle), *width));
    }
    return t;
}

Result<NotesBlock> readNotes(const Value& v)
{
    Reader r(v, "notes");
    if (auto ok = r.object({"frame", "lineSpacing", "lines", "textHeight", "width", "x", "y"}); !ok) {
        return tl::unexpected(ok.error());
    }
    NotesBlock n;
    RAY_TB_TRY(x, r.number("x", std::nullopt, -kMaxLength, kMaxLength));
    RAY_TB_TRY(y, r.number("y", std::nullopt, -kMaxLength, kMaxLength));
    RAY_TB_TRY(width, r.number("width", std::nullopt, 0, kMaxLength, true));
    RAY_TB_TRY(textHeight, r.number("textHeight", 2.5, kMinText, kMaxText));
    RAY_TB_TRY(spacing, r.number("lineSpacing", 1.6, 1, 5));
    RAY_TB_TRY(frame, r.flag("frame", true));
    n.x = *x;
    n.y = *y;
    n.width = *width;
    n.textHeight = *textHeight;
    n.lineSpacing = *spacing;
    n.frame = *frame;
    const Value* lines = r.find("lines");
    if (lines == nullptr || !lines->isArray() || lines->asArray().empty() || lines->asArray().size() > 40) {
        return r.error("lines", "must be a list of 1 to 40 lines ({\"text\"} or {\"field\"})");
    }
    for (std::size_t i = 0; i < lines->asArray().size(); ++i) {
        Reader l(lines->asArray()[i], "notes line " + std::to_string(i + 1));
        if (auto ok = l.object({"comment", "field", "text"}); !ok) {
            return tl::unexpected(ok.error());
        }
        NoteLine line;
        RAY_TB_TRY(text, l.text("text", std::string()));
        RAY_TB_TRY(field, fieldOf(l));
        RAY_TB_TRY(comment, l.text("comment", std::string(), 2000));
        if (text->empty() && field->empty()) {
            return l.error("", "needs a 'text' or a 'field'");
        }
        line.text = std::move(*text);
        line.field = std::move(*field);
        line.comment = std::move(*comment);
        n.lines.push_back(std::move(line));
    }
    return n;
}

// ---------- Writing ----------
Value num(double d)
{
    return Value::number(d);
}
Value str(std::string s)
{
    return Value::string(std::move(s));
}

Value toValue(const TitleTemplate& t)
{
    const TitleCell dc;
    Value::Array cells;
    for (const TitleCell& c : t.cells) {
        Value::Object m{{"x", num(c.x)}, {"y", num(c.y)}, {"width", num(c.w)}, {"height", num(c.h)}};
        if (!c.label.empty()) {
            m.emplace_back("label", str(c.label));
        }
        if (c.labelHeight != dc.labelHeight) {
            m.emplace_back("labelHeight", num(c.labelHeight));
        }
        if (!c.field.empty()) {
            m.emplace_back("field", str(c.field));
        }
        if (!c.text.empty()) {
            m.emplace_back("text", str(c.text));
        }
        if (c.textHeight != dc.textHeight) {
            m.emplace_back("textHeight", num(c.textHeight));
        }
        if (c.align != dc.align) {
            m.emplace_back("align", str(nameOf(c.align, kAligns)));
        }
        if (c.lineWeight != dc.lineWeight) {
            m.emplace_back("lineWeight", str(nameOf(c.lineWeight, kWeights)));
        }
        if (c.projectionSymbol) {
            m.emplace_back("projectionSymbol", Value::boolean(true));
        }
        if (c.wrap) {
            m.emplace_back("wrap", Value::boolean(true));
            if (c.minTextHeight > 0) {
                m.emplace_back("minTextHeight", num(c.minTextHeight));
            }
        }
        if (!c.image.empty()) {
            m.emplace_back("image", str(base64Encode(*c.image.bytes)));
        }
        if (!c.comment.empty()) {
            m.emplace_back("comment", str(c.comment));
        }
        cells.push_back(Value::object(std::move(m)));
    }
    const bool newer =
        std::any_of(t.cells.begin(), t.cells.end(), [](const TitleCell& c) { return c.wrap || !c.image.empty(); });
    Value::Object out{{"schema", num(newer ? kSchema : kSchemaPlain)},
                      {"id", str(t.id)},
                      {"name", str(t.name)},
                      {"block", Value::object({{"width", num(t.width)},
                                               {"height", num(t.height)},
                                               {"cells", Value::array(std::move(cells))}})}};
    if (!t.comment.empty()) {
        out.emplace_back("comment", str(t.comment));
    }
    if (t.margins != Margins{}) {
        out.emplace_back("margins", Value::object({{"left", num(t.margins.left)},
                                                   {"bottom", num(t.margins.bottom)},
                                                   {"right", num(t.margins.right)},
                                                   {"top", num(t.margins.top)}}));
    }
    if (t.zones) {
        const ZoneMarkers dz;
        Value::Object z{{"size", num(t.zones->size)}};
        if (t.zones->textHeight != dz.textHeight) {
            z.emplace_back("textHeight", num(t.zones->textHeight));
        }
        if (t.zones->from != dz.from) {
            z.emplace_back("from", str(nameOf(t.zones->from, kFroms)));
        }
        out.emplace_back("zones", Value::object(std::move(z)));
    }
    if (t.revisions) {
        const RevisionTable dr;
        const RevisionTable& r = *t.revisions;
        Value::Array cols;
        for (const RevisionTableColumn& c : r.columns) {
            cols.push_back(Value::object(
                {{"key", str(nameOf(c.key, kColumns))}, {"title", str(c.title)}, {"width", num(c.width)}}));
        }
        Value::Object m{{"anchor", str(nameOf(r.anchor, kAnchors))},
                        {"columns", Value::array(std::move(cols))},
                        {"rowHeight", num(r.rowHeight)}};
        if (!r.title.empty()) {
            m.emplace_back("title", str(r.title));
        }
        if (r.textHeight != dr.textHeight) {
            m.emplace_back("textHeight", num(r.textHeight));
        }
        if (r.maxRows != dr.maxRows) {
            m.emplace_back("maxRows", num(r.maxRows));
        }
        if (r.showEmpty) {
            m.emplace_back("showEmpty", Value::boolean(true));
        }
        out.emplace_back("revisions", Value::object(std::move(m)));
    }
    if (t.notes) {
        const NotesBlock dn;
        const NotesBlock& n = *t.notes;
        Value::Array lines;
        for (const NoteLine& l : n.lines) {
            Value::Object m;
            if (!l.text.empty()) {
                m.emplace_back("text", str(l.text));
            }
            if (!l.field.empty()) {
                m.emplace_back("field", str(l.field));
            }
            if (!l.comment.empty()) {
                m.emplace_back("comment", str(l.comment));
            }
            lines.push_back(Value::object(std::move(m)));
        }
        Value::Object m{{"x", num(n.x)}, {"y", num(n.y)}, {"width", num(n.width)}, {"lines", Value::array(lines)}};
        if (n.textHeight != dn.textHeight) {
            m.emplace_back("textHeight", num(n.textHeight));
        }
        if (n.lineSpacing != dn.lineSpacing) {
            m.emplace_back("lineSpacing", num(n.lineSpacing));
        }
        if (!n.frame) {
            m.emplace_back("frame", Value::boolean(false));
        }
        out.emplace_back("notes", Value::object(std::move(m)));
    }
    return Value::object(std::move(out));
}

} // namespace

bool RasterImage::operator==(const RasterImage& o) const
{
    if (empty() || o.empty()) {
        return empty() == o.empty();
    }
    return format == o.format && width == o.width && height == o.height && (bytes == o.bytes || *bytes == *o.bytes);
}

Result<RasterImage> rasterImageFromBytes(std::string bytes)
{
    if (bytes.size() > kMaxRasterImageBytes) {
        return tl::unexpected(imageError("the picture is " + std::to_string((bytes.size() + 1023) / 1024) +
                                         " KB; a title block picture may be at most " +
                                         std::to_string(kMaxRasterImageBytes / 1024) + " KB"));
    }
    RasterImage out;
    static constexpr std::string_view kPng("\x89PNG\r\n\x1A\n", 8);
    const std::string_view s(bytes);
    if (s.substr(0, 8) == kPng) {
        // The IHDR chunk comes first: length, "IHDR", width, height (big-endian).
        if (s.size() < 24 || s.substr(12, 4) != "IHDR") {
            return tl::unexpected(imageError("the PNG file is damaged: it has no image header"));
        }
        out.format = RasterImage::Format::Png;
        out.width = static_cast<int>(std::min<std::uint32_t>(bigEndian(s, 16, 4), 1u << 30));
        out.height = static_cast<int>(std::min<std::uint32_t>(bigEndian(s, 20, 4), 1u << 30));
    } else if (s.size() >= 3 && static_cast<unsigned char>(s[0]) == 0xFF && static_cast<unsigned char>(s[1]) == 0xD8 &&
               static_cast<unsigned char>(s[2]) == 0xFF) {
        const auto size = jpegSize(s);
        if (!size) {
            return tl::unexpected(imageError("the JPEG file is damaged: its size cannot be read"));
        }
        out.format = RasterImage::Format::Jpeg;
        out.width = size->first;
        out.height = size->second;
    } else {
        return tl::unexpected(imageError("the picture must be a PNG or JPEG file"));
    }
    if (out.width <= 0 || out.height <= 0) {
        return tl::unexpected(imageError("the picture has no pixels"));
    }
    out.bytes = std::make_shared<const std::string>(std::move(bytes));
    return out;
}

const char* rasterImageExtension(RasterImage::Format f)
{
    return f == RasterImage::Format::Jpeg ? "jpg" : "png";
}

double RevisionTable::width() const
{
    double w = 0;
    for (const RevisionTableColumn& c : columns) {
        w += c.width;
    }
    return w;
}

TitleTemplate defaultTitleTemplate()
{
    TitleTemplate t;
    t.id = "raycad-metric";
    t.name = "RayCAD metric (ISO style)";
    t.comment = "RayCAD's default title block, drawn for RayCAD.";
    t.width = 180;
    t.height = 40;
    TitleCell projection = cell(150, 0, 30, 20, "Projection", "", 3.5);
    projection.projectionSymbol = true;
    t.cells = {
        cell(0, 30, 180, 10, "Company", "company", 3.5),    cell(0, 20, 125, 10, "Title", "title", 5),
        cell(125, 20, 25, 10, "Units", "units", 3.5),       cell(150, 20, 30, 10, "Tolerances", "tolerance", 2.5),
        cell(0, 10, 70, 10, "Material", "material", 3.5),   cell(70, 10, 55, 10, "Part number", "partNumber", 3.5),
        cell(125, 10, 25, 10, "Revision", "revision", 3.5), projection,
        cell(0, 0, 40, 10, "Drawn by", "drawnBy", 3.5),     cell(40, 0, 30, 10, "Date", "date", 3.5),
        cell(70, 0, 25, 10, "Scale", "scale", 3.5),         cell(95, 0, 30, 10, "Sheet", "sheet", 3.5),
        cell(125, 0, 25, 10, "Size", "size", 3.5),
    };
    RevisionTable r;
    r.anchor = RevisionTable::Anchor::AboveTitle;
    r.columns = {column(RevisionColumn::Rev, "Rev", 15), column(RevisionColumn::Description, "Description", 95),
                 column(RevisionColumn::Date, "Date", 30), column(RevisionColumn::Approved, "Approved", 40)};
    r.rowHeight = 6;
    r.textHeight = 2.5;
    r.maxRows = 8;
    r.showEmpty = false;
    t.revisions = r;
    return t;
}

TitleTemplate ansiTitleTemplate()
{
    TitleTemplate t;
    t.id = "raycad-ansi";
    t.name = "RayCAD inch (ANSI style)";
    t.comment = "RayCAD's inch title block, drawn for RayCAD: zones, revisions at the top right, general notes.";
    t.margins = Margins{10, 10, 10, 10};
    ZoneMarkers z;
    z.size = 50;
    z.textHeight = 3;
    z.from = ZoneMarkers::From::BottomRight;
    t.zones = z;
    t.width = 180;
    t.height = 48;
    TitleCell company = cell(0, 38, 180, 10, "", "company", 5, TextAlign::Centre);
    company.lineWeight = LineWeight::Thick;
    TitleCell projection = cell(145, 0, 35, 12, "PROJECTION", "", 3.5);
    projection.projectionSymbol = true;
    t.cells = {
        company,
        cell(0, 24, 125, 14, "TITLE", "title", 5),
        cell(125, 24, 55, 14, "DWG NO.", "partNumber", 4),
        cell(0, 12, 60, 12, "MATERIAL", "material", 3),
        cell(60, 12, 30, 12, "DRAWN", "drawnBy", 2.5),
        cell(90, 12, 30, 12, "CHECKED", "checkedBy", 2.5),
        cell(120, 12, 25, 12, "SIZE", "size", 3.5, TextAlign::Centre),
        cell(145, 12, 35, 12, "REV", "revision", 3.5, TextAlign::Centre),
        cell(0, 0, 30, 12, "DATE", "date", 2.5),
        cell(30, 0, 30, 12, "APPROVED", "approvedBy", 2.5),
        cell(60, 0, 30, 12, "SCALE", "scale", 3, TextAlign::Centre),
        cell(90, 0, 30, 12, "SHEET", "sheet", 3, TextAlign::Centre),
        cell(120, 0, 25, 12, "UNITS", "units", 3, TextAlign::Centre),
        projection,
    };
    RevisionTable r;
    r.anchor = RevisionTable::Anchor::TopRight;
    r.title = "REVISIONS";
    r.columns = {column(RevisionColumn::Rev, "REV", 12), column(RevisionColumn::Description, "DESCRIPTION", 88),
                 column(RevisionColumn::Date, "DATE", 25), column(RevisionColumn::Approved, "APPROVED", 25)};
    r.rowHeight = 6;
    r.textHeight = 2.5;
    r.maxRows = 10;
    r.showEmpty = true;
    t.revisions = r;
    NotesBlock n;
    n.x = -112;
    n.y = 0;
    n.width = 108;
    n.textHeight = 2.5;
    n.lineSpacing = 1.6;
    n.frame = true;
    n.lines = {noteText("UNLESS OTHERWISE SPECIFIED:"),
               noteField("unitsNote"),
               noteField("toleranceNote"),
               noteField("edgeNote"),
               noteField("finishNote"),
               noteField("standardNote")};
    t.notes = n;
    return t;
}

TitleTemplate metricNotesTitleTemplate()
{
    TitleTemplate t;
    t.id = "raycad-metric-notes";
    t.name = "RayCAD metric with notes and zones (ISO style)";
    t.comment = "RayCAD's metric title block, drawn for RayCAD: a filing margin, zones, general notes above the block.";
    t.margins = Margins{20, 10, 10, 10};
    ZoneMarkers z;
    z.size = 50;
    z.textHeight = 3.5;
    z.from = ZoneMarkers::From::TopLeft;
    t.zones = z;
    t.width = 180;
    t.height = 44;
    TitleCell title = cell(0, 32, 120, 12, "Title", "title", 5);
    title.lineWeight = LineWeight::Thick;
    TitleCell projection = cell(130, 0, 50, 20, "Projection", "", 3.5);
    projection.projectionSymbol = true;
    t.cells = {
        title,
        cell(120, 32, 60, 12, "Drawing number", "partNumber", 4),
        cell(0, 20, 70, 12, "Company", "company", 3.5),
        cell(70, 20, 60, 12, "Material", "material", 3),
        cell(130, 20, 20, 12, "Rev.", "revision", 3.5, TextAlign::Centre),
        cell(150, 20, 30, 12, "Size", "size", 3.5, TextAlign::Centre),
        cell(0, 10, 35, 10, "Drawn", "drawnBy", 2.5),
        cell(35, 10, 35, 10, "Checked", "checkedBy", 2.5),
        cell(70, 10, 35, 10, "Approved", "approvedBy", 2.5),
        cell(105, 10, 25, 10, "Date", "date", 2.5),
        cell(0, 0, 30, 10, "Units", "units", 3, TextAlign::Centre),
        cell(30, 0, 45, 10, "Scale", "scale", 3, TextAlign::Centre),
        cell(75, 0, 55, 10, "Sheet", "sheet", 3, TextAlign::Centre),
        projection,
    };
    RevisionTable r;
    r.anchor = RevisionTable::Anchor::TopRight;
    r.title = "Revisions";
    r.columns = {column(RevisionColumn::Rev, "Rev.", 15), column(RevisionColumn::Description, "Description", 95),
                 column(RevisionColumn::Date, "Date", 30), column(RevisionColumn::Approved, "Approved", 40)};
    r.rowHeight = 6;
    r.textHeight = 2.5;
    r.maxRows = 8;
    r.showEmpty = false;
    t.revisions = r;
    NotesBlock n;
    n.x = 0;
    n.y = 46;
    n.width = 180;
    n.textHeight = 2.5;
    n.lineSpacing = 1.6;
    n.frame = true;
    n.lines = {noteText("GENERAL NOTES:"), noteField("unitsNote"),  noteField("toleranceNote"),
               noteField("edgeNote"),      noteField("finishNote"), noteField("standardNote")};
    t.notes = n;
    return t;
}

std::vector<TitleTemplate> builtinTitleTemplates()
{
    return {defaultTitleTemplate(), metricNotesTitleTemplate(), ansiTitleTemplate()};
}

TitleTemplate newDrawingTitleTemplate(UnitSystem units)
{
    return units == UnitSystem::Inch ? ansiTitleTemplate() : metricNotesTitleTemplate();
}

std::string titleTemplateToJson(const TitleTemplate& t)
{
    return tjson::writeCompact(toValue(t));
}

std::string titleTemplateFileJson(const TitleTemplate& t)
{
    return tjson::writePretty(toValue(t));
}

Result<TitleTemplate> titleTemplateFromJson(std::string_view json)
{
    auto parsed = tjson::parse(json);
    if (!parsed) {
        return tl::unexpected(Error{ErrorCode::FormatError, "not valid JSON: " + parsed.error().message, {}});
    }
    const Value& v = *parsed;
    Reader r(v, "");
    if (auto ok = r.object({"block", "comment", "id", "margins", "name", "notes", "revisions", "schema", "zones"});
        !ok) {
        return tl::unexpected(ok.error());
    }
    const Value* schema = r.find("schema");
    if (schema == nullptr) {
        return r.error("schema", "is missing (it is 1, or 2 with pictures or wrapping cells)");
    }
    if (!schema->isNumber() || schema->asNumber() != std::floor(schema->asNumber())) {
        return r.error("schema", "must be a whole number (1 or 2)");
    }
    if (schema->asNumber() > kSchema) {
        return tl::unexpected(
            Error{ErrorCode::FormatTooNew,
                  "the template needs a newer RayCAD (its format is " + tjson::writeCompact(*schema) + ")",
                  {}});
    }
    if (schema->asNumber() < kSchemaPlain) {
        return r.error("schema", "must be 1 or 2");
    }
    TitleTemplate t;
    RAY_TB_TRY(id, r.text("id", std::nullopt, 64));
    RAY_TB_TRY(name, r.text("name"));
    RAY_TB_TRY(comment, r.text("comment", std::string(), 2000));
    if (!idOk(*id)) {
        return r.error("id",
                       "must be letters, digits, '-', '_' or '.' (not first), at most 64 (it is \"" + *id + "\")");
    }
    if (name->empty()) {
        return r.error("name", "must not be empty");
    }
    t.id = std::move(*id);
    t.name = std::move(*name);
    t.comment = std::move(*comment);
    if (const Value* m = r.find("margins")) {
        Reader mr(*m, "margins");
        if (auto ok = mr.object({"bottom", "left", "right", "top"}); !ok) {
            return tl::unexpected(ok.error());
        }
        const Margins d;
        RAY_TB_TRY(left, mr.number("left", d.left, 0, 200));
        RAY_TB_TRY(bottom, mr.number("bottom", d.bottom, 0, 200));
        RAY_TB_TRY(right, mr.number("right", d.right, 0, 200));
        RAY_TB_TRY(top, mr.number("top", d.top, 0, 200));
        t.margins = Margins{*left, *bottom, *right, *top};
    }
    if (const Value* z = r.find("zones")) {
        Reader zr(*z, "zones");
        if (auto ok = zr.object({"from", "size", "textHeight"}); !ok) {
            return tl::unexpected(ok.error());
        }
        ZoneMarkers zm;
        RAY_TB_TRY(size, zr.number("size", std::nullopt, 10, 1000));
        RAY_TB_TRY(textHeight, zr.number("textHeight", zm.textHeight, kMinText, 20));
        RAY_TB_TRY(from, zr.choice("from", kFroms, zm.from));
        zm.size = *size;
        zm.textHeight = *textHeight;
        zm.from = *from;
        t.zones = zm;
    }
    const Value* block = r.find("block");
    if (block == nullptr) {
        return r.error("block", "is missing (the title block: {\"width\", \"height\", \"cells\"})");
    }
    Reader br(*block, "block");
    if (auto ok = br.object({"cells", "height", "width"}); !ok) {
        return tl::unexpected(ok.error());
    }
    RAY_TB_TRY(width, br.number("width", std::nullopt, 0, kMaxLength, true));
    RAY_TB_TRY(height, br.number("height", std::nullopt, 0, kMaxLength, true));
    t.width = *width;
    t.height = *height;
    const Value* cells = br.find("cells");
    if (cells == nullptr || !cells->isArray() || cells->asArray().size() > 500) {
        return br.error("cells", "must be a list of at most 500 cells");
    }
    for (std::size_t i = 0; i < cells->asArray().size(); ++i) {
        RAY_TB_TRY(c, readCell(cells->asArray()[i], "cell " + std::to_string(i + 1), t.width, t.height));
        t.cells.push_back(std::move(*c));
    }
    if (const Value* rv = r.find("revisions")) {
        RAY_TB_TRY(rt, readRevisions(*rv));
        t.revisions = std::move(*rt);
    }
    if (const Value* n = r.find("notes")) {
        RAY_TB_TRY(nb, readNotes(*n));
        t.notes = std::move(*nb);
    }
    return t;
}

std::string titleTemplateId(std::string_view name)
{
    std::string out;
    bool dash = false;
    for (const char ch : name) {
        char c = ch;
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
            if (dash && !out.empty()) {
                out += '-';
            }
            dash = false;
            out += c;
        } else {
            dash = true;
        }
        if (out.size() >= 60) {
            break;
        }
    }
    return out.empty() ? std::string("template") : out;
}

std::vector<std::string> titleTemplateFields(const TitleTemplate& t)
{
    std::vector<std::string> out;
    auto add = [&](const std::string& f) {
        if (!f.empty() && std::find(out.begin(), out.end(), f) == out.end()) {
            out.push_back(f);
        }
    };
    for (const TitleCell& c : t.cells) {
        add(c.field);
    }
    if (t.notes) {
        for (const NoteLine& l : t.notes->lines) {
            add(l.field);
        }
    }
    return out;
}

} // namespace ray::drawing
