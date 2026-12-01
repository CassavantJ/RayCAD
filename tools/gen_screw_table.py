#!/usr/bin/env python3
"""Writes resources/standards/screws.json: clearance holes, counterbores and countersinks for socket head and flat
(countersunk) head socket cap screws, metric and inch.

Every value is either a dimension of a standard size as given by a free public summary (cited below and in the file's
`sources`) or computed here from a rule stated in the file's `method`; nothing is copied from a handbook, a paid
standard or a vendor catalogue. The inputs are:

  - Metric clearance holes, ISO 273 fine / medium / coarse series (written close / normal / loose here), as listed
    for DIN EN 20273 (the European adoption of ISO 273) in https://de.wikipedia.org/wiki/Durchgangsbohrung; the
    same values appear in the metric clearance table of https://mechanicalc.com/reference/fastener-size-tables.
  - Inch clearance holes, ASME B18.2.8 close / normal / loose minimum hole diameters, as summarised in
    https://mechanicalc.com/reference/fastener-size-tables.
  - ISO 4762 socket head cap screws: head diameter dk max and head height k max, as summarised in
    https://engineersedge.com/iso_socket_head_screw.htm.
  - ISO 10642 countersunk socket head screws: theoretical (sharp) head diameter dk max and head height k max, as
    summarised in https://engineersedge.com/hardware/bs_en_iso_10642_14583.htm (sizes M3 to M20).
  - ASME B18.3 inch socket head cap screws: head diameter A max and head height H max, as summarised in
    https://www.engineersedge.com/cap_head.htm. From 1/4 in up these are exactly 1.5 D and D, the nominal head of
    https://en.wikipedia.org/wiki/List_of_screw_and_bolt_types (socket screw); the script checks that.
  - Countersink angles: 90 degrees for ISO metric and 82 degrees for unified inch countersunk-head screws, as in
    https://en.wikipedia.org/wiki/Countersink.
  - Drill gauges: the number, letter and fractional drill lists of tools/gen_thread_table.py
    (https://en.wikipedia.org/wiki/Drill_bit_sizes).

Computed (see METHOD): the counterbore diameter and depth from the head size plus a stated allowance, the drill that
gives each inch clearance hole, and the millimetre values of the inch series (x 25.4).

Not included, because no free public summary was found: the countersink diameter of ASME B18.3 inch flat head
socket cap screws (the inch flat head series gives the angle and the clearance holes only), and the countersink of
metric flat head sizes outside ISO 10642's M3 to M20 (M2, M2.5 and M24 give clearance holes only).

Usage: gen_screw_table.py [--out resources/standards/screws.json] [--check]
  --check  exit 1 if the file on disk differs from what this script writes (for CI and reviews).
Standard library only; the output is the same on every run.
"""
import argparse
import json
import math
import os
import sys
from fractions import Fraction

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gen_thread_table as gtt  # noqa: E402  (the drill gauges and the inch size rule)

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_OUT = os.path.join(ROOT, "resources", "standards", "screws.json")

INCH = 25.4

# ISO 273 clearance holes (mm): nominal diameter, fine (close), medium (normal), coarse (loose).
METRIC_CLEARANCE = {
    "1.6": ("1.7", "1.8", "2"),
    "2": ("2.2", "2.4", "2.6"),
    "2.5": ("2.7", "2.9", "3.1"),
    "3": ("3.2", "3.4", "3.6"),
    "4": ("4.3", "4.5", "4.8"),
    "5": ("5.3", "5.5", "5.8"),
    "6": ("6.4", "6.6", "7"),
    "8": ("8.4", "9", "10"),
    "10": ("10.5", "11", "12"),
    "12": ("13", "13.5", "14.5"),
    "16": ("17", "17.5", "18.5"),
    "20": ("21", "22", "24"),
    "24": ("25", "26", "28"),
}

# ISO 4762 socket head cap screws (mm): head diameter dk max, head height k max.
ISO_4762 = [
    ("1.6", "3.0", "1.6"),
    ("2", "3.8", "2"),
    ("2.5", "4.5", "2.5"),
    ("3", "5.5", "3"),
    ("4", "7", "4"),
    ("5", "8.5", "5"),
    ("6", "10", "6"),
    ("8", "13", "8"),
    ("10", "16", "10"),
    ("12", "18", "12"),
    ("16", "24", "16"),
    ("20", "30", "20"),
    ("24", "36", "24"),
]

# ISO 10642 countersunk socket head screws (mm): theoretical (sharp) head diameter dk max, head height k max. None:
# the size is outside the M3 to M20 range of the public summary; the size gives its clearance holes only.
ISO_10642 = [
    ("2", None),
    ("2.5", None),
    ("3", ("6.72", "1.86")),
    ("4", ("8.96", "2.48")),
    ("5", ("11.20", "3.1")),
    ("6", ("13.44", "3.72")),
    ("8", ("17.92", "4.96")),
    ("10", ("22.40", "6.2")),
    ("12", ("26.88", "7.44")),
    ("16", ("33.60", "8.8")),
    ("20", ("40.32", "10.16")),
    ("24", None),
]

# ASME B18.2.8 clearance holes (in): close, normal, loose minimum hole diameters.
INCH_CLEARANCE = {
    "#4": ("0.120", "0.128", "0.144"),
    "#6": ("0.154", "0.170", "0.185"),
    "#8": ("0.180", "0.196", "0.213"),
    "#10": ("0.206", "0.221", "0.238"),
    "1/4": ("0.266", "0.281", "0.297"),
    "5/16": ("0.328", "0.344", "0.359"),
    "3/8": ("0.391", "0.406", "0.422"),
    "7/16": ("0.453", "0.469", "0.484"),
    "1/2": ("0.531", "0.562", "0.609"),
    "5/8": ("0.656", "0.688", "0.734"),
    "3/4": ("0.781", "0.812", "0.906"),
    "7/8": ("0.906", "0.938", "1.031"),
    "1": ("1.031", "1.094", "1.156"),
}

# ASME B18.3 socket head cap screws (in): head diameter A max, head height H max.
ASME_B18_3 = [
    ("#4", "0.183", "0.112"),
    ("#6", "0.226", "0.138"),
    ("#8", "0.270", "0.164"),
    ("#10", "0.312", "0.190"),
    ("1/4", "0.375", "0.250"),
    ("5/16", "0.469", "0.313"),
    ("3/8", "0.562", "0.375"),
    ("7/16", "0.656", "0.438"),
    ("1/2", "0.750", "0.500"),
    ("5/8", "0.938", "0.625"),
    ("3/4", "1.125", "0.750"),
    ("7/8", "1.312", "0.875"),
    ("1", "1.500", "1.000"),
]

METRIC_COUNTERSINK_ANGLE = 90
INCH_COUNTERSINK_ANGLE = 82

# Counterbore allowances: diameter = head diameter max + CB_DIA_K x d + CB_DIA_C, rounded up to CB_DIA_STEP;
# depth = head height max + CB_DEPTH_K x d + CB_DEPTH_C, rounded up to CB_DEPTH_STEP.
METRIC_CB = {"diaK": Fraction(1, 10), "diaC": Fraction(2, 5), "diaStep": Fraction(1, 2),
             "depthK": Fraction(1, 20), "depthC": Fraction(1, 5), "depthStep": Fraction(1, 10)}
INCH_CB = {"diaK": Fraction(1, 10), "diaC": Fraction(1, 64), "diaStep": Fraction(1, 64),
           "depthK": Fraction(1, 20), "depthC": Fraction(1, 100), "depthStep": Fraction(1, 200)}

DRILL_MATCH_IN = 0.0005  # a listed inch hole is "a drill" when a drill is this close to it

SOURCES = [
    {
        "title": "Durchgangsbohrung (German Wikipedia): clearance holes fine / medium / coarse of DIN EN 20273 (ISO 273)",
        "url": "https://de.wikipedia.org/wiki/Durchgangsbohrung",
    },
    {
        "title": "MechaniCalc fastener size tables: ASME B18.2.8 inch close / normal / loose clearance holes; metric "
        "clearance holes (same values as ISO 273)",
        "url": "https://mechanicalc.com/reference/fastener-size-tables",
    },
    {
        "title": "Engineers Edge, ISO 4762 socket head cap screw data: head diameter dk max, head height k max",
        "url": "https://engineersedge.com/iso_socket_head_screw.htm",
    },
    {
        "title": "Engineers Edge, BS EN ISO 10642 hexagon socket countersunk head screws: dk theoretical max, k max",
        "url": "https://engineersedge.com/hardware/bs_en_iso_10642_14583.htm",
    },
    {
        "title": "Engineers Edge, ANSI (ASME B18.3) socket head cap screw data: head diameter A, head height H",
        "url": "https://www.engineersedge.com/cap_head.htm",
    },
    {
        "title": "List of screw and bolt types (Wikipedia): socket head cap screw head nominally 1.5 d across, d high",
        "url": "https://en.wikipedia.org/wiki/List_of_screw_and_bolt_types",
    },
    {
        "title": "Countersink (Wikipedia): 90 degrees for ISO metric, 82 degrees for unified inch countersunk heads",
        "url": "https://en.wikipedia.org/wiki/Countersink",
    },
    {
        "title": "Drill bit sizes (Wikipedia): number and letter gauge drill diameters",
        "url": "https://en.wikipedia.org/wiki/Drill_bit_sizes",
    },
]

METHOD = {
    "clearanceMetric": "ISO 273 clearance holes: close = fine series, normal = medium series, loose = coarse series, "
    "as listed for DIN EN 20273 (German Wikipedia, Durchgangsbohrung; the MechaniCalc metric table gives the same "
    "values).",
    "clearanceInch": "ASME B18.2.8 minimum clearance hole diameters for close, normal and loose fit, as summarised by "
    "MechaniCalc; millimetre values are the inch values x 25.4.",
    "clearanceDrill": "clearanceDrill names the drill for each inch clearance hole: a fractional drill (1/64 in steps) "
    "within 0.0005 in of the listed diameter, else a number or letter gauge drill within 0.0005 in (the lists of "
    "tools/gen_thread_table.py). Every hole in this table has one.",
    "head": "head gives the screw head the hole is sized for: ISO 4762 dk max and k max, ISO 10642 theoretical "
    "(sharp) dk max and k max, ASME B18.3 A max and H max, as summarised by Engineers Edge. ISO 4762 k max equals d "
    "and ASME B18.3 heads from 1/4 in up are 1.5 D across and D high (to the 0.001 in the summary gives), the nominal "
    "head of the Wikipedia socket screw entry (both checked).",
    "counterboreMetric": "Counterbore for a socket head cap screw, metric: diameter = dk max + 0.1 d + 0.4 mm, rounded "
    "up to 0.5 mm; depth = k max + 0.05 d + 0.2 mm, rounded up to 0.1 mm, so the largest head sits below the "
    "surface. Example: M6, dk 10, k 6: diameter 11.0, depth 6.5.",
    "counterboreInch": "Counterbore for a socket head cap screw, inch: diameter = A max + 0.1 D + 1/64 in, rounded up "
    "to 1/64 in; depth = H max + 0.05 D + 0.010 in, rounded up to 0.005 in. Millimetre values are the inch values x "
    "25.4. Example: 1/4 in, A 0.375, H 0.250: diameter 27/64 in, depth 0.275 in.",
    "countersinkMetric": "Countersink for an ISO 10642 flat head: diameter = theoretical (sharp) head diameter dk max, "
    "angle 90 degrees; the largest head then sits flush, so countersink deeper to set it below the surface.",
    "countersinkInch": "Countersink for an ASME B18.3 flat head: angle 82 degrees. The diameter is left out: no free "
    "public summary of the B18.3 flat head dimensions was found.",
    "omitted": "Left out where no free public summary was found: the countersink diameter of every inch flat head "
    "size, and the countersink of metric flat head sizes outside the M3 to M20 range of ISO 10642 (M2, M2.5, M24).",
}

NOTE = ("Typical values for general holes, not the standards' own tables. Check the screw's own drawing (head size, "
        "head height, chamfer under the head) and the fit the assembly needs before machining.")


def ceil_to(value, step):
    """value rounded up to a whole number of step (both Fractions)."""
    return math.ceil(value / step) * step


def num(x, places=6):
    """A JSON number: Fractions and floats rounded to places decimals."""
    return round(float(x), places)


def inch_hole_drill(d_in):
    """The drill for a listed inch hole: a fractional drill within DRILL_MATCH_IN first, else a gauge drill."""
    fractional, gauge = [], []
    for name, d in gtt.inch_drills():
        if abs(d - d_in) <= DRILL_MATCH_IN + 1e-9:
            (fractional if name.endswith(" in") else gauge).append((abs(d - d_in), name))
    for found in (fractional, gauge):
        if found:
            return min(found)[1]
    return None


def check_clearance(designation, d, close, normal, loose):
    if not (d < close < normal < loose):
        raise SystemExit("%s: clearance holes out of order" % designation)


def metric_counterbore(d, dk, k):
    dia = ceil_to(dk + METRIC_CB["diaK"] * d + METRIC_CB["diaC"], METRIC_CB["diaStep"])
    depth = ceil_to(k + METRIC_CB["depthK"] * d + METRIC_CB["depthC"], METRIC_CB["depthStep"])
    return dia, depth


def inch_counterbore(d, a, h):
    dia = ceil_to(a + INCH_CB["diaK"] * d + INCH_CB["diaC"], INCH_CB["diaStep"])
    depth = ceil_to(h + INCH_CB["depthK"] * d + INCH_CB["depthC"], INCH_CB["depthStep"])
    return dia, depth


def metric_clearance(nominal):
    close, normal, loose = (Fraction(v) for v in METRIC_CLEARANCE[nominal])
    check_clearance("M" + nominal, Fraction(nominal), close, normal, loose)
    return loose, {"close": num(close), "normal": num(normal), "loose": num(loose)}


def metric_socket_series():
    sizes = []
    for nominal, dk, k in ISO_4762:
        d, dk, k = Fraction(nominal), Fraction(dk), Fraction(k)
        if k != d:
            raise SystemExit("M%s: ISO 4762 head height %s is not d" % (nominal, k))
        loose, clearance = metric_clearance(nominal)
        dia, depth = metric_counterbore(d, dk, k)
        if not (dia > dk and dia > loose and depth > k):
            raise SystemExit("M%s: counterbore too small" % nominal)
        sizes.append(
            {
                "designation": "M" + nominal,
                "nominalDiameter": num(d),
                "clearance": clearance,
                "counterbore": {"diameter": num(dia), "depth": num(depth)},
                "head": {"diameter": num(dk), "height": num(k)},
            }
        )
    return {
        "id": "iso_metric_socket_head",
        "name": "Metric socket head cap screw",
        "system": "metric",
        "head": "socket",
        "standard": "ISO 273 clearance holes; ISO 4762 head",
        "sizes": sizes,
    }


def metric_flat_series():
    sizes = []
    for nominal, head in ISO_10642:
        d = Fraction(nominal)
        loose, clearance = metric_clearance(nominal)
        entry = {"designation": "M" + nominal, "nominalDiameter": num(d), "clearance": clearance}
        if head is not None:
            dk, k = Fraction(head[0]), Fraction(head[1])
            if not dk > loose:
                raise SystemExit("M%s: countersink smaller than the clearance hole" % nominal)
            entry["countersink"] = {"diameter": num(dk), "angle": METRIC_COUNTERSINK_ANGLE}
            entry["head"] = {"diameter": num(dk), "height": num(k)}
        sizes.append(entry)
    return {
        "id": "iso_metric_flat_head",
        "name": "Metric flat (countersunk) head socket cap screw",
        "system": "metric",
        "head": "flat",
        "standard": "ISO 273 clearance holes; ISO 10642 head, 90 degree countersink",
        "sizes": sizes,
    }


def inch_base(nominal):
    d = gtt.nominal_inches(nominal)
    close, normal, loose = (Fraction(v) for v in INCH_CLEARANCE[nominal])
    check_clearance(nominal, d, close, normal, loose)
    drills = {}
    for key, value in (("close", close), ("normal", normal), ("loose", loose)):
        name = inch_hole_drill(float(value))
        if name is None:
            raise SystemExit("%s: no drill for the %s clearance hole %s in" % (nominal, key, value))
        drills[key] = name
    entry = {
        "designation": nominal,
        "nominalDiameter": num(d * Fraction(INCH)),
        "nominalDiameterIn": num(d),
        "clearance": {"close": num(close * Fraction(INCH)), "normal": num(normal * Fraction(INCH)),
                      "loose": num(loose * Fraction(INCH))},
        "clearanceIn": {"close": num(close), "normal": num(normal), "loose": num(loose)},
        "clearanceDrill": drills,
    }
    return d, loose, entry


def inch_socket_series():
    sizes = []
    for nominal, a, h in ASME_B18_3:
        d, loose, entry = inch_base(nominal)
        a, h = Fraction(a), Fraction(h)
        # The summary rounds to 0.001 in (0.469 for 1.5 x 5/16 = 0.46875).
        if d >= Fraction(1, 4) and (abs(a - Fraction(3, 2) * d) > Fraction(1, 2000) or abs(h - d) > Fraction(1, 2000)):
            raise SystemExit("%s: B18.3 head is not 1.5 D by D" % nominal)
        dia, depth = inch_counterbore(d, a, h)
        if not (dia > a and dia > loose and depth > h):
            raise SystemExit("%s: counterbore too small" % nominal)
        entry["counterbore"] = {"diameter": num(dia * Fraction(INCH)), "depth": num(depth * Fraction(INCH))}
        entry["counterboreIn"] = {"diameter": num(dia), "depth": num(depth)}
        entry["head"] = {"diameter": num(a * Fraction(INCH)), "height": num(h * Fraction(INCH))}
        entry["headIn"] = {"diameter": num(a), "height": num(h)}
        sizes.append(entry)
    return {
        "id": "inch_socket_head",
        "name": "Inch socket head cap screw",
        "system": "inch",
        "head": "socket",
        "standard": "ASME B18.2.8 clearance holes; ASME B18.3 head",
        "sizes": sizes,
    }


def inch_flat_series():
    sizes = []
    for nominal, _a, _h in ASME_B18_3:
        _d, _loose, entry = inch_base(nominal)
        entry["countersink"] = {"angle": INCH_COUNTERSINK_ANGLE}
        sizes.append(entry)
    return {
        "id": "inch_flat_head",
        "name": "Inch flat (countersunk) head socket cap screw",
        "system": "inch",
        "head": "flat",
        "standard": "ASME B18.2.8 clearance holes; ASME B18.3 flat countersunk head, 82 degree countersink",
        "sizes": sizes,
    }


def table():
    return {
        "schema": 1,
        "title": "RayCAD screw clearance, counterbore and countersink sizes",
        "generatedBy": "tools/gen_screw_table.py",
        "units": "Lengths in mm; inch series also give inches in fields ending in In. Angles in degrees.",
        "method": METHOD,
        "sources": SOURCES,
        "note": NOTE,
        "series": [metric_socket_series(), metric_flat_series(), inch_socket_series(), inch_flat_series()],
    }


def render():
    return json.dumps(table(), indent=1, ensure_ascii=True) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", default=DEFAULT_OUT)
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    text = render()
    if args.check:
        try:
            with open(args.out, "r", encoding="utf-8", newline="") as f:
                current = f.read()
        except OSError:
            current = None
        if current != text:
            print("%s is out of date; run tools/gen_screw_table.py" % args.out)
            return 1
        return 0
    os.makedirs(os.path.dirname(args.out), exist_ok=True)
    with open(args.out, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    count = sum(len(s["sizes"]) for s in table()["series"])
    print("wrote %s: %d sizes" % (args.out, count))
    return 0


if __name__ == "__main__":
    sys.exit(main())
