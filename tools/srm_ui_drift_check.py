"""Compares the srm interface toolkit with the TAS editor files it was copied from.

    python tools/srm_ui_drift_check.py [--all]

xr_3da/xrGame/srm_ui is a copy of the clean part of xr_3da/xrGame/tas_editor (spec C.4 of
the design): the same code under other names. A fix in
one of the two has to be made in the other as well, and this script shows where that did not happen.

For each pair of PAIRS the origin is read, its names are replaced as NAME_RULES say, and the result
is compared with the copy. Each difference (hunk) that tools/srm_ui_drift_allow.txt does not list is
printed, "-" for a line of the origin, "+" for a line of the copy.

Exit code 0: only allowed differences are left. 1: there are others, or a file is missing.
2: the allow list cannot be read. --all prints the allowed differences too.

The allow list holds hunks as this script prints them, so a wanted difference is allowed by pasting
the printed hunk, with its reason, under the name of the file:

    [xrGame/srm_ui/SrmUiGeometry.h]
    # why this difference is wanted
    @@
    -a line of the origin
    +a line of the copy

A changed line inside an allowed hunk makes it a new hunk: a later change of the origin at such a
place is reported again. An entry that matches nothing any more is named, without an effect on the
exit code. Line ends are not compared.
"""
import collections
import difflib
import os
import re
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "xr_3da")
ALLOW = os.path.join(os.path.dirname(os.path.abspath(__file__)), "srm_ui_drift_allow.txt")

TAS = "xrGame/tas_editor/"
SRM = "xrGame/srm_ui/"

PAIRS = []          # (origin, copy), relative to xr_3da
for _name in ("Theme.h", "Draw.h", "Draw.inl", "Atlas.h", "Atlas.inl", "GdiFont.h", "GdiFont.inl",
              "Context.h", "Context.inl", "Widgets.h", "Widgets.inl"):
    PAIRS.append((TAS + "ui/TasUi" + _name, SRM + "SrmUi" + _name))
for _name in ("WorldDraw.h", "WorldDraw.inl"):
    PAIRS.append((TAS + "ui/TasEd" + _name, SRM + "SrmUi" + _name))
for _name in ("TimelineMath.h", "TimelineMath.inl", "Geometry.h", "Geometry.inl", "Camera.h", "Camera.inl",
              "Keys.h", "Keys.inl"):
    PAIRS.append((TAS + "core/TasEd" + _name, SRM + "SrmUi" + _name))
PAIRS += [
    ("tests/tas_ui_test.cpp", "tests/srm_ui_test.cpp"),
    ("tests/tas_widgets_test.cpp", "tests/srm_widgets_test.cpp"),
    ("tests/tas_core_math_test.cpp", "tests/srm_math_test.cpp"),
    ("tests/tas_test_util.h", "tests/srm_ui_test_util.h"),
    ("tests/tas_real_atlas.h", "tests/srm_ui_real_atlas.h"),
    ("tests/tas_ui_soft.h", "tests/srm_ui_soft.h"),
    ("tests/tas_ui_preview.h", "tests/srm_ui_preview.h"),
    ("tests/tas_ui_preview.cpp", "tests/srm_ui_preview.cpp"),
    ("tests/preview_pages/atlas.cpp", "tests/srm_ui_pages/atlas.cpp"),
    ("tests/preview_pages/primitives.cpp", "tests/srm_ui_pages/primitives.cpp"),
    ("tests/preview_pages/widgets.cpp", "tests/srm_ui_pages/widgets.cpp"),
]

# Applied in this order to the text of an origin.
_ED = r"(Camera|Geometry|Keys|TimelineMath|WorldDraw)\b"
NAME_RULES = [(re.compile(pattern), replacement) for pattern, replacement in (
    (r'#include "\.\./core/', '#include "'),                                   # the copy is one flat folder
    (r'#include "(?:ui|core)/(?=TasUi|TasEd' + _ED + ')', '#include "xrGame/srm_ui/'),
    (r"\b(?:ui|core)/(?=TasUi|TasEd" + _ED + ")", "srm_ui/"),
    (r"TasUi", "SrmUi"),
    (r"TasEd" + _ED, r"SrmUi\1"),
    (r"TasEdFrontendUnit", "SrmUiUnit"),
    (r"\btased\b", "srmui"),
    (r"\bTASUI_", "SRMUI_"),
    (r"\btas_tests_bin(\\|/)(\w+)\.exe", r"srm_tests_bin\1\2\1\2.exe"),        # one folder for each test
    (r"\bbuild_test\.bat\b", "build_srm_test.bat"),
    (r"\btas_core_math_test\b", "srm_math_test"),
    (r"\btas_widgets_test\b", "srm_widgets_test"),
    (r"\btas_test_util\b", "srm_ui_test_util"),
    (r"\btas_real_atlas\b", "srm_ui_real_atlas"),
    (r"\btas_ui_", "srm_ui_"),
    (r"\btas_test\b", "srm_test"),
    (r"\btas_preview\b", "srm_preview"),
    (r"\bTAS_PREVIEW_PAGE\b", "SRM_PREVIEW_PAGE"),
    (r"\bpreview_pages\b", "srm_ui_pages"),
    (r"\bTAS editor", "demo editor"),
)]


def rename(text):
    for pattern, replacement in NAME_RULES:
        text = pattern.sub(replacement, text)
    return text


def read_lines(path):
    with open(path, encoding="latin-1") as f:        # every byte reads; line ends become \n
        return f.read().split("\n")


def hunks(old, new):
    """The differing stretches as (first line in old, first line in new, text). Stretches with fewer
    than three equal lines between them are one, else a rewritten function falls into splinters."""
    stretches = []
    for tag, a0, a1, b0, b1 in difflib.SequenceMatcher(None, old, new, autojunk=False).get_opcodes():
        if tag == "equal":
            continue
        if stretches and a0 - stretches[-1][1] < 3:
            stretches[-1][1], stretches[-1][3] = a1, b1
        else:
            stretches.append([a0, a1, b0, b1])
    result = []
    for a0, a1, b0, b1 in stretches:
        text = "\n".join(["-" + line for line in old[a0:a1]] + ["+" + line for line in new[b0:b1]])
        result.append((a0 + 1, b0 + 1, text))
    return result


def read_allow_list(path):
    """{copy: Counter of hunk texts}"""
    allowed = collections.defaultdict(collections.Counter)
    name, hunk = None, None

    def close():
        if hunk:
            allowed[name]["\n".join(hunk)] += 1

    known = set(copy for _, copy in PAIRS)
    for number, line in enumerate(read_lines(path), 1):
        if hunk is not None and line[:1] in ("-", "+"):
            hunk.append(line)
            continue
        close()
        hunk = None
        if line.startswith("[") and line.endswith("]"):
            name = line[1:-1]
            if name not in known:
                raise ValueError("line %d: %s is not a copied file" % (number, name))
        elif line.startswith("@@") and name:
            hunk = []
        elif line.strip() and not line.startswith("#"):
            raise ValueError("line %d: not a file, a comment or a hunk: %s" % (number, line))
    close()
    return allowed


def main(arguments):
    show_all = "--all" in arguments
    if [a for a in arguments if a != "--all"]:
        print(__doc__)
        return 2
    try:
        allowed = read_allow_list(ALLOW)
    except (OSError, ValueError) as error:
        print("srm_ui_drift_check: the allow list: %s" % error)
        return 2
    bad = good = 0
    for origin, copy in PAIRS:
        try:
            old = rename("\n".join(read_lines(os.path.join(ROOT, origin)))).split("\n")
            new = read_lines(os.path.join(ROOT, copy))
        except OSError as error:
            print("MISSING  %s" % error)
            bad += 1
            continue
        left = allowed[copy]
        here_good = here_bad = 0
        for old_line, new_line, text in hunks(old, new):
            is_allowed = left[text] > 0
            if is_allowed:
                left[text] -= 1
                here_good += 1
            else:
                here_bad += 1
            if not is_allowed or show_all:
                print("%s\n[%s]\n@@ %s:%d, copy:%d\n%s\n" % ("allowed" if is_allowed else "DRIFT", copy, origin, old_line, new_line, text))
        for text in left.elements():
            print("note: an entry of the allow list for %s matches nothing:\n@@\n%s\n" % (copy, text))
        print("%-8s %-36s %4d lines, %d allowed, %d not allowed" % ("DRIFT" if here_bad else "ok", copy, len(new) - 1, here_good, here_bad))
        bad += here_bad
        good += here_good
    print("%d files, %d allowed differences, %d problems" % (len(PAIRS), good, bad))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
