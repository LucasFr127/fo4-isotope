# SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
"""FO4Isotope's fit of the ACES 1.1 Output Transform tone scale, as src/tonemap/Aces1Fit.hpp
describes it. Reads the tone scale's outputs at the fitted peaks from
src/tonemap/Aces1Fit.reference.json and writes, or with --check verifies,
src/tonemap/Aces1Fit.generated.hpp. scripts/generate-aces1-fit.ps1 runs it with the locked
Python, NumPy and SciPy."""

import argparse
import json
import math
import re
import sys
from pathlib import Path

import numpy as np
from scipy.optimize import least_squares

# 11 knots, uniform in log10 ACES exposure from -4.25 to 4.
KNOT_LOW, KNOT_HIGH, KNOT_COUNT = -4.25, 4.0, 11
KNOTS = np.linspace(KNOT_LOW, KNOT_HIGH, KNOT_COUNT)
STOPS_PER_DECADE = math.log2(10.0)
GRAY_LOG10_ACES, GRAY_LOG10_NITS = math.log10(0.18), math.log10(15.0)
# Outputs below 0.01 nits weigh 0.05 in the fit; middle gray's own residual weighs 1000.
DIM_LOG10_NITS, DIM_WEIGHT, GRAY_WEIGHT = math.log10(0.01), 0.05, 1000.0
# What every fit must meet against its reference, from 0.01 nits up.
MAXIMUM_ERROR_STOPS, MAXIMUM_GRAY_STOPS = 0.01, 1e-4
# Blends between fitted peaks are checked for monotonicity at this many peaks, allowing
# rounding on flat segments of up to 1e-12 in log10.
BLEND_CHECKS, ROUNDING_LOG10 = 33, 1e-12
# OpenBLAS picks its kernels by CPU, which moves the fitted numbers by up to about 4e-8, so
# --check allows 1e-6 in each number of the table, far below what a change to the reference
# or the method moves; the header's text before the table must match exactly.
CHECK_TOLERANCE = 1e-6
TABLE_START = "kPeaks{{"
NUMBER = re.compile(r"-?\d+(?:\.\d+)?(?:[eE][-+]?\d+)?")


def hermite(values, slopes, log10_aces):
    """The curve's log10 nits, flat outside the knots."""
    u = np.clip(log10_aces, KNOTS[0], KNOTS[-1])
    index = np.clip(np.searchsorted(KNOTS, u) - 1, 0, KNOT_COUNT - 2)
    step = KNOTS[1] - KNOTS[0]
    t = (u - KNOTS[index]) / step
    t2, t3 = t * t, t * t * t
    return ((2 * t3 - 3 * t2 + 1) * values[index] + (t3 - 2 * t2 + t) * step * slopes[index]
            + (-2 * t3 + 3 * t2) * values[index + 1] + (t3 - t2) * step * slopes[index + 1])


def unpack(parameters, peak_nits):
    """Values rising from the foot to log10 of the peak, and slopes within Fritsch-Carlson's
    bound of 0 to 3 times the smaller neighbouring secant, from the solver's parameters."""
    top = math.log10(peak_nits)
    raw = parameters[1:KNOT_COUNT]
    shares = np.exp(raw - raw.max())
    shares /= shares.sum()
    values = np.minimum(parameters[0] + np.concatenate([[0.0], np.cumsum(shares * (top - parameters[0]))]), top)
    values[-1] = top
    secants = np.diff(values) / np.diff(KNOTS)
    bound = np.zeros(KNOT_COUNT)
    bound[1:-1] = 3.0 * np.maximum(np.minimum(secants[:-1], secants[1:]), 0.0)
    slopes = bound / (1.0 + np.exp(-np.clip(parameters[KNOT_COUNT:], -40.0, 40.0)))
    return values, slopes


def fit(log10_aces, reference, peak_nits):
    """One peak's curve: least squares in stops, middle gray held at 15 nits."""
    weight = np.where(reference >= DIM_LOG10_NITS, 1.0, DIM_WEIGHT)
    sampled = np.interp(KNOTS, log10_aces, reference)
    start = np.concatenate([[sampled[0]], np.log(np.maximum(np.diff(sampled), 1e-6)), np.zeros(KNOT_COUNT)])

    def residual(parameters):
        values, slopes = unpack(parameters, peak_nits)
        error = (hermite(values, slopes, log10_aces) - reference) * STOPS_PER_DECADE * weight
        gray = (hermite(values, slopes, np.array([GRAY_LOG10_ACES]))[0] - GRAY_LOG10_NITS) * STOPS_PER_DECADE
        return np.concatenate([error, [gray * GRAY_WEIGHT]])

    result = least_squares(residual, start, max_nfev=200000, x_scale="jac", xtol=1e-15, ftol=1e-15, gtol=1e-15)
    return unpack(result.x, peak_nits)


def blend(curves, peaks, peak_nits):
    """The curve at a peak between two fitted ones, values and slopes linear in log10 peak."""
    log10_peaks = np.log10(peaks)
    log10_peak = math.log10(peak_nits)
    low = min(max(int(np.searchsorted(log10_peaks, log10_peak)) - 1, 0), len(peaks) - 2)
    weight = (log10_peak - log10_peaks[low]) / (log10_peaks[low + 1] - log10_peaks[low])
    return tuple((1 - weight) * curves[low][lane] + weight * curves[low + 1][lane] for lane in range(2))


def check(log10_aces, references, curves, peaks):
    """Each fit within its bounds of its reference, and every blend rising; raises otherwise."""
    worst, gray = 0.0, 0.0
    for (values, slopes), reference in zip(curves, references):
        visible = reference >= DIM_LOG10_NITS
        fitted = hermite(values, slopes, log10_aces)
        worst = max(worst, float(np.max(np.abs(fitted[visible] - reference[visible]))) * STOPS_PER_DECADE)
        at_gray = hermite(values, slopes, np.array([GRAY_LOG10_ACES]))[0]
        gray = max(gray, abs(float(at_gray) - GRAY_LOG10_NITS) * STOPS_PER_DECADE)
    rising = all(np.all(np.diff(hermite(*blend(curves, peaks, peak), log10_aces)) >= -ROUNDING_LOG10)
                 for peak in np.geomspace(peaks[0], peaks[-1], BLEND_CHECKS))
    print("fit: %.5f stops at worst from 0.01 nits, middle gray %.1e stops, rising %s" % (worst, gray, rising))
    within = worst < MAXIMUM_ERROR_STOPS and gray < MAXIMUM_GRAY_STOPS and rising
    if not within:
        raise SystemExit("The fit misses its bounds.")


def literal(value):
    return repr(float(value))


def header(curves, peaks):
    lines = [
        # REUSE-IgnoreStart
        "// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions",
        # REUSE-IgnoreEnd
        "// Generated by scripts/generate-aces1-fit.ps1 from Aces1Fit.reference.json, the ACES 1.1",
        "// Output Transform tone scale's outputs (Y_MIN 0.0001, Y_MID 15, Y_MAX the peak) at %d" % len(peaks),
        "// peaks from %g to %g nits: the values and slopes of a monotone cubic Hermite in log10" % (peaks[0], peaks[-1]),
        "// nits over log10 ACES exposure, as Aces1Fit.hpp describes. Numbers only: no Academy code.",
        "// Do not edit.",
        "#pragma once",
        "",
        "#include \"Aces1Fit.hpp\"",
        "",
        "#include <array>",
        "",
        "namespace fo4hdr::aces1::fit {",
        "",
        "static_assert(kFitKnots == %dU && kFitLowLog10 == %s && kFitStepLog10 == %s);" % (
            KNOT_COUNT, literal(KNOT_LOW), literal((KNOT_HIGH - KNOT_LOW) / (KNOT_COUNT - 1))),
        "",
        "// A fitted peak: log10 of its luminance and its curve.",
        "struct Peak",
        "{",
        "    double log10Peak;",
        "    FittedToneScale curve;",
        "};",
        "",
        "inline constexpr std::array<Peak, %d> kPeaks{{" % len(peaks),
    ]
    for peak, (values, slopes) in zip(peaks, curves):
        lines.append("    {%s," % literal(math.log10(peak)))
        lines.append("        {{%s}," % ", ".join(literal(value) for value in values))
        lines.append("            {%s}}}," % ", ".join(literal(value) for value in slopes))
    lines += ["}};", "", "}  // namespace fo4hdr::aces1::fit", ""]
    return "\n".join(lines)


def rising_peaks(peaks):
    """At least two positive peaks, in rising order."""
    return len(peaks) >= 2 and peaks[0] > 0.0 and bool(np.all(np.diff(peaks) > 0.0))


def one_output_each(log10_aces, references):
    """Each peak's outputs finite, one per exposure."""
    return all(reference.shape == log10_aces.shape and bool(np.all(np.isfinite(reference)))
               for reference in references)


def table_difference(fresh, tracked):
    """Why the tracked header differs from the fresh fit's, or None: its text before the table
    must match exactly, and each number in the table within CHECK_TOLERANCE."""
    head, found, body = tracked.partition(TABLE_START)
    fresh_head, _, fresh_body = fresh.partition(TABLE_START)
    same_layout = bool(found) and head == fresh_head and NUMBER.sub("#", body) == NUMBER.sub("#", fresh_body)
    if not same_layout:
        return "its text differs from what the fit writes"
    pairs = zip(NUMBER.findall(fresh_body), NUMBER.findall(body))
    worst = max((abs(float(new) - float(kept)) for new, kept in pairs), default=0.0)
    if worst > CHECK_TOLERANCE:
        return "a table number differs by %.3g, over the %.0e allowed (CPUs differ by about 4e-08)" % (
            worst, CHECK_TOLERANCE)
    return None


def read_reference(path):
    """The exposure grid, the fitted peaks and each peak's log10 nits; raises when malformed."""
    data = json.loads(Path(path).read_text(encoding="utf-8"))
    grid = data["log10Aces"]
    log10_aces = np.linspace(float(grid["start"]), float(grid["stop"]), int(grid["count"]))
    peaks = np.array([float(entry["nits"]) for entry in data["peaks"]])
    references = [np.array(entry["log10Nits"], dtype=float) for entry in data["peaks"]]
    valid = rising_peaks(peaks) and one_output_each(log10_aces, references)
    if not valid:
        raise SystemExit("%s does not hold rising peaks with one finite output per exposure." % path)
    return log10_aces, peaks, references


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--reference", required=True, help="Aces1Fit.reference.json")
    parser.add_argument("--output", required=True, help="Aces1Fit.generated.hpp")
    parser.add_argument("--check", action="store_true", help="verify the output instead of writing it")
    arguments = parser.parse_args()
    log10_aces, peaks, references = read_reference(arguments.reference)
    curves = [fit(log10_aces, reference, peak) for reference, peak in zip(references, peaks)]
    check(log10_aces, references, curves, peaks)
    text = header(curves, peaks)
    output = Path(arguments.output)
    if not arguments.check:
        output.write_text(text, encoding="utf-8", newline="\n")
        print("Wrote %s." % output)
        return
    difference = table_difference(text, output.read_text(encoding="utf-8")) if output.is_file() else "it is missing"
    if difference:
        raise SystemExit("%s is not current: %s. Run scripts/generate-aces1-fit.ps1." % (output, difference))
    print("The ACES 1.1 fit is current.")


if __name__ == "__main__":
    sys.exit(main())
