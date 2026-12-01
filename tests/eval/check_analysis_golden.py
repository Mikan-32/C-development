"""Compare persisted C analysis with six frozen golden nights and nk_ref.py.

Never regenerates inputs/expected files. Synthetic data is not evidence of
clinical accuracy. Python 3.10+; standard library only.
"""
from __future__ import annotations

import argparse
import copy
import dataclasses
import hashlib
import json
import math
from pathlib import Path
import subprocess
import sys
import unittest

sys.dont_write_bytecode = True

CASES = (
    "g01_normal", "g02_long_sol", "g03_partner", "g04_gap",
    "g05_offbed", "g06_short_session",
)
TIME_FIELDS = {
    "valid_min", "tib_min", "unknown_min", "tst_min", "sol_min", "waso_min",
    "deep_min", "light_min", "wake_min", "snore_min",
}
INDEX_FIELDS = {"onset_idx", "final_wake_idx"}
INT_FIELDS = {"score", "awakenings", "turns"}


def number(value):
    return type(value) in (int, float) and math.isfinite(value)


def compare(expected, actual):
    """Return errors; absence and zero are different. No mutation of either input."""
    if not isinstance(actual, dict):
        return ["C result must be a JSON object"]
    errors = []
    missing = set(expected) - set(actual)
    extra = set(actual) - set(expected) - {"algo_ver"}
    if missing or extra:
        errors.append(f"result keys: missing={sorted(missing)}, extra={sorted(extra)}")
    for name, want in expected.items():
        if name not in actual:
            continue
        got = actual[name]
        if name == "hypnogram":
            if not isinstance(got, list) or len(got) != len(want):
                errors.append("hypnogram: different length or not an array")
            elif any(type(x) is not int or x not in (0, 1, 2, 3) for x in got):
                errors.append("hypnogram: invalid stage value")
            else:
                mismatch = sum(a != b for a, b in zip(want, got))
                if mismatch * 100 > len(want):
                    errors.append(f"hypnogram: {mismatch}/{len(want)} differ (>1%)")
        elif name == "reasons":
            if not isinstance(got, list) or any(not isinstance(x, str) for x in got):
                errors.append("reasons: must be an array of reason names")
            elif sorted(want) != sorted(got):
                errors.append(f"reasons: expected {want!r}, got {got!r}")
        elif name == "score_reference_only":
            # AI-4 section 2 / AI-6 section 1: Q07 hides the score entirely.
            # A hidden score has no reference/normal display mode. Python keeps
            # True for Q07/INSUFFICIENT; the DB requires False with a NULL score.
            # Both must still hide score, parts and label (checked independently).
            if type(got) is not bool:
                errors.append("score_reference_only: must be a boolean")
            elif expected["score"] is not None and got != want:
                errors.append("score_reference_only: different display mode")
            elif expected["score"] is None and got:
                errors.append("score_reference_only: stored hidden score must use False")
        elif want is None or got is None:
            if want is not got:
                errors.append(f"{name}: expected {want!r}, got {got!r} (NULL != zero)")
        elif name in TIME_FIELDS or name in INDEX_FIELDS or name in {"se", "breath_bpm"}:
            tolerance = 1.0 if name in TIME_FIELDS else 2.0 if name in INDEX_FIELDS else (
                0.0001 if name == "se" else 0.1
            )
            if not number(got) or (name in INDEX_FIELDS and type(got) is not int):
                errors.append(f"{name}: invalid numeric value {got!r}")
            elif abs(got - want) > tolerance + 1e-12:
                errors.append(f"{name}: expected {want}, got {got} (tolerance {tolerance})")
        elif name == "score_parts":
            if not isinstance(got, dict) or set(got) != set(want):
                errors.append("score_parts: different set of available components")
            else:
                for part, points in want.items():
                    if not number(got[part]) or abs(got[part] - points) > 0.01 + 1e-12:
                        errors.append(f"score_parts.{part}: expected {points}, got {got[part]!r}")
        elif name in INT_FIELDS:
            if type(got) is not int or want != got:
                errors.append(f"{name}: expected integer {want!r}, got {got!r}")
        elif type(got) is not type(want) or got != want:
            errors.append(f"{name}: expected {want!r}, got {got!r}")
    return errors


def reject_constant(value):
    raise ValueError(f"non-finite JSON number: {value}")


def read_json(path):
    return json.loads(path.read_text(encoding="utf-8"), parse_constant=reject_constant)


def sha256(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def evaluate(runner, golden_dir, reference):
    rows = []
    for name in CASES:
        row = {"case": name, "passed": False, "errors": []}
        rows.append(row)
        try:
            input_path = golden_dir / f"{name}.input.json"
            expected_path = golden_dir / f"{name}.expected.json"
            source = read_json(input_path)
            expected = read_json(expected_path)
            row["input_sha256"] = sha256(input_path)
            row["expected_sha256"] = sha256(expected_path)
            if source["algo_ver"] != reference.ALGO_VER:
                raise ValueError("fixture algo_ver differs from nk_ref.ALGO_VER")
            reference_result = dataclasses.asdict(
                reference.analyze_night(source["session"], source["epochs"])
            )
            reference_result["score_label"] = reference.score_label(reference_result["score"])
            if reference_result != expected:
                changed = sorted(k for k in set(expected) | set(reference_result)
                                 if expected.get(k) != reference_result.get(k))
                row["errors"].append(f"reference != frozen expected: {changed}; investigate specification")
            process = subprocess.run(
                [str(runner), str(input_path)], capture_output=True,
                encoding="utf-8", errors="strict", timeout=60, check=False,
            )
            if process.returncode:
                raise ValueError(f"C runner exit={process.returncode}: {process.stderr.strip()[:1500]}")
            actual = json.loads(process.stdout, parse_constant=reject_constant)
            if not isinstance(actual, dict):
                raise ValueError("C runner must return a JSON object")
            if actual.get("algo_ver") != reference.ALGO_VER:
                row["errors"].append("C saved algo_ver differs from nk_ref.ALGO_VER")
            row["errors"].extend(compare(expected, actual))
            stages = actual.get("hypnogram", [])
            expected_stages = expected["hypnogram"]
            agreement = None
            if isinstance(stages, list) and len(stages) == len(expected_stages):
                agreement = (sum(a == b for a, b in zip(stages, expected_stages)) /
                             len(stages)) if stages else 1.0
            time_errors = [abs(actual[k] - expected[k]) for k in TIME_FIELDS
                           if number(actual.get(k)) and number(expected.get(k))]
            row.update(
                quality=actual.get("quality"), reasons=actual.get("reasons"),
                score=actual.get("score"), stage_agreement=agreement,
                max_time_error_min=max(time_errors, default=0.0),
            )
            row["passed"] = not row["errors"]
        except (OSError, ValueError, KeyError, TypeError, subprocess.TimeoutExpired) as error:
            row["errors"].append(str(error))
        status = "PASS" if row["passed"] else "FAIL"
        agreement = row.get("stage_agreement")
        agreement_text = f"{agreement:.2%}" if agreement is not None else "unavailable"
        print(f"{status} {name}: quality={row.get('quality')} score={row.get('score')} "
              f"stages={agreement_text} max_time_error_min={row.get('max_time_error_min')}")
        for error in row["errors"]:
            print(f"  {error}")
    return rows


class ComparatorTests(unittest.TestCase):
    """Make sure the acceptance check cannot silently accept known regressions."""

    def setUp(self):
        self.expected = {
            "quality": "OK", "reasons": [], "score": 75, "score_parts": {"duration": 30.0},
            "score_reference_only": False, "score_label": "良い", "tst_min": 40.0,
            "se": 0.8, "onset_idx": 2, "final_wake_idx": 99,
            "snore_min": None, "breath_bpm": None, "turns": 0, "hypnogram": [2] * 100,
        }
        self.actual = copy.deepcopy(self.expected)

    def test_identical(self):
        self.assertEqual([], compare(self.expected, self.actual))

    def test_score_must_match_exactly(self):
        self.actual["score"] += 1
        self.assertTrue(compare(self.expected, self.actual))

    def test_quality_and_reasons_must_match(self):
        for key, value in (("quality", "FAILED"), ("reasons", ["Q04"])):
            with self.subTest(key=key):
                changed = copy.deepcopy(self.actual)
                changed[key] = value
                self.assertTrue(compare(self.expected, changed))

    def test_exactly_99_percent_stages_pass(self):
        self.actual["hypnogram"][0] = 1
        self.assertEqual([], compare(self.expected, self.actual))

    def test_below_99_percent_stages_fails(self):
        self.actual["hypnogram"][:2] = [1, 1]
        self.assertTrue(compare(self.expected, self.actual))

    def test_shortened_hypnogram_fails(self):
        self.actual["hypnogram"].pop()
        self.assertTrue(compare(self.expected, self.actual))

    def test_one_minute_boundary(self):
        self.actual["tst_min"] += 1
        self.assertEqual([], compare(self.expected, self.actual))
        self.actual["tst_min"] += 0.001
        self.assertTrue(compare(self.expected, self.actual))

    def test_onset_two_epochs_equal_one_minute(self):
        self.actual["onset_idx"] += 2
        self.assertEqual([], compare(self.expected, self.actual))
        self.actual["onset_idx"] += 1
        self.assertTrue(compare(self.expected, self.actual))

    def test_null_is_not_zero(self):
        self.actual["snore_min"] = 0
        self.assertTrue(compare(self.expected, self.actual))

    def test_nonfinite_and_boolean_are_not_numbers(self):
        for value in (float("nan"), float("inf"), True):
            with self.subTest(value=value):
                self.actual["tst_min"] = value
                self.assertTrue(compare(self.expected, self.actual))

    def test_missing_field_fails(self):
        del self.actual["score"]
        self.assertTrue(compare(self.expected, self.actual))

    def test_missing_score_component_fails(self):
        self.actual["score_parts"] = {}
        self.assertTrue(compare(self.expected, self.actual))

    def test_hidden_score_q07_display_mode(self):
        self.expected.update(quality="INSUFFICIENT", reasons=["Q07"], score=None,
                             score_parts=None, score_label=None, score_reference_only=True)
        self.actual = copy.deepcopy(self.expected)
        self.actual["score_reference_only"] = False
        self.assertEqual([], compare(self.expected, self.actual))
        self.actual["score_parts"] = {"duration": 0}
        self.assertTrue(compare(self.expected, self.actual))

    def test_finite_json_only(self):
        with self.assertRaises(ValueError):
            json.loads('{"score": NaN}', parse_constant=reject_constant)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--runner", type=Path)
    parser.add_argument("--golden-dir", type=Path,
                        default=Path(__file__).resolve().parents[1] / "golden" / "analysis")
    parser.add_argument("--report", type=Path)
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args()
    if args.self_test:
        result = unittest.TextTestRunner(verbosity=2).run(
            unittest.defaultTestLoader.loadTestsFromTestCase(ComparatorTests)
        )
        return 0 if result.wasSuccessful() else 1
    if args.runner is None or not args.runner.is_file():
        parser.error("--runner must name the built C test helper")
    # The reference is loaded from this repository, not installed packages.
    import nk_ref as reference
    reference_path = Path(reference.__file__).resolve()
    rows = evaluate(args.runner.resolve(), args.golden_dir.resolve(), reference)
    passed = len(rows) == len(CASES) and all(row["passed"] for row in rows)
    report = {
        "passed": passed, "algo_ver": reference.ALGO_VER,
        "reference_sha256": sha256(reference_path),
        "criteria": {"quality_reasons_score": "exact", "stage_agreement_min": 0.99,
                     "time_error_min_max": 1.0, "se_error_max": 0.0001,
                     "breath_bpm_error_max": 0.1,
                     "hidden_score": "score/parts/label are null; DB reference flag is false"},
        "note": "Synthetic regression check; not a measure of real sleep accuracy.",
        "cases": rows,
    }
    if args.report is not None:
        args.report.parent.mkdir(parents=True, exist_ok=True)
        args.report.write_text(json.dumps(report, ensure_ascii=False, indent=2, allow_nan=False) + "\n",
                               encoding="utf-8")
        print(f"Report: {args.report}")
    print(f"{sum(row['passed'] for row in rows)}/{len(CASES)} golden nights passed")
    return 0 if passed else 1


if __name__ == "__main__":
    raise SystemExit(main())
