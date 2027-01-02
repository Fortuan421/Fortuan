#!/usr/bin/env python3
"""No glow in the app (Ilja, 24 Dec 2026 and 2 Jan 2027: "Make sure no lights have a glow, only cast lights").

A light shows by what it falls on: it may brighten a surface or an edge and throw a shadow. Nothing soft shines around it.
This looks for the ways a glow gets drawn:
  C++  a round run of colours (MakeRadial, MakeTwoPointConical), a blurred shape (MakeBlur), a dropped shadow filter,
       something called glow(...), glowLine(...), halo..., a choice named Glow or Soft light, and Lit::kGlow above 0
  JS   a shadow in a colour (shadowColor that is not black), createRadialGradient, blur(...), drop-shadow(...)
A use that is no glow (a dark shadow, a planet's ball) says why, on its line or the line before:  // no glow: a dark shadow

Usage: check_glow.py            the app (exit code 1 = a glow)
       check_glow.py FILE ...   these files or folders, such as the 3D page's code"""
import pathlib, re, sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
NOTE = re.compile(r"//\s*no glow:\s*\S")
CPP = [(re.compile(r"\bMake(?:Radial|TwoPointConical)\("), "a round run of colours"),
       (re.compile(r"\bSkMaskFilter::MakeBlur\("), "a blurred shape"),
       (re.compile(r"\bSkImageFilters::DropShadow(?:Only)?\("), "a dropped shadow filter"),
       (re.compile(r"\b(?:void|SkPaint|auto)\s+(?:glow|halo)\w*\s*(?:\(|=\s*\[)", re.I), "something that draws a glow"),
       (re.compile(r"\|(?:Glow|Soft light|Halo)\""), "a choice that is a glow"),
       (re.compile(r"\bkGlow\s*=\s*(?!0\s*[,;])[\d.]"), "Lit's glow is on")]
JS = [(re.compile(r"\bcreateRadialGradient\("), "a round run of colours"),
      (re.compile(r"\bshadowColor\s*=(?!=)\s*(?!['\"`](?:rgba?\(\s*0\s*,\s*0\s*,\s*0|#000(?:000)?(?:[0-9a-f]{1,2})?\b|black|transparent))"), "a shadow in a colour"),
      (re.compile(r"(?<![\w.])(?:drop-shadow|blur)\("), "a blur")]
KINDS = {".cpp": CPP, ".h": CPP, ".mm": CPP, ".inc": CPP, ".js": JS, ".mjs": JS, ".html": JS, ".css": JS}


def glows(text, rules):
    """(line number, line, what it is) for each glow in a file's text"""
    before = ""
    for i, line in enumerate(text.splitlines(), 1):
        code = re.sub(r"(?<!:)//.*", "", line)
        if not NOTE.search(line) and not NOTE.search(before):
            for rule, what in rules:
                if rule.search(code):
                    yield i, line.strip(), what
                    break
        before = line


def files(args):
    for p in map(pathlib.Path, args) if args else [ROOT / "native/app"]:
        for f in [p] if p.is_file() else sorted(p.rglob("*")):
            if f.suffix in KINDS and (args or "tests" not in f.relative_to(ROOT / "native/app").parts):
                yield f


def main(args):
    found = [(f, *g) for f in files(args) for g in glows(f.read_text(encoding="utf-8", errors="replace"), KINDS[f.suffix])]
    for f, i, line, what in found:
        print(f"{f.relative_to(ROOT) if f.is_relative_to(ROOT) else f}:{i}: {what}: {line[:140]}")
    print(f"{len(found)} glows. Let the light fall on something instead, or say why it is none: // no glow: ..." if found else "No glow")
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
