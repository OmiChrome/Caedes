#!/usr/bin/env python3
"""Writes pkg/caedes_emoji/table.blood from Unicode's and CLDR's own files, whose exact bytes are named here.

Usage: tools/emoji-data.py [--check] [FOLDER]
FOLDER keeps the downloads (default: out/emoji-data). --check only compares with the committed table.
What counts as an emoji and as a keyword follows src/lib/glyph/scripts by the Vicinae contributors, GPL-3.0.
"""
import hashlib, json, pathlib, re, sys, unicodedata, urllib.request

EMOJI, CLDR = "17.0", "48.2.0"
CLDR_ROOT = f"https://raw.githubusercontent.com/unicode-org/cldr-json/{CLDR}/cldr-json"
FILES = {
    "emoji-test.txt": (f"https://www.unicode.org/Public/{EMOJI}.0/emoji/emoji-test.txt",
                       "1d8a944f88d7952f7ef7c5167fef3c67995bcae24543949710231b03a201acda"),
    "annotations.json": (f"{CLDR_ROOT}/cldr-annotations-full/annotations/en/annotations.json",
                         "f22083cb86dffb63a643d5bacb5d9899f82d2fa5d388ad4f3aed72184acef505"),
    "derived.json": (f"{CLDR_ROOT}/cldr-annotations-derived-full/annotationsDerived/en/annotations.json",
                     "15c9457afa703a32dcc78d54626418a91e820fe0ddd67b7d491c4c4d9f5846ab"),
}
TONES = [chr(0x1F3FB + i) for i in range(5)]
WIDE = "\ufe0f"  # asks for the coloured form of a character
OUT = pathlib.Path(__file__).resolve().parent.parent / "pkg/caedes_emoji/table.blood"
HEAD = f"""/// Every emoji with its name and keywords, one line each. Made by tools/emoji-data.py; do not edit by hand.
/// Data: Unicode's emoji-test.txt {EMOJI} and the English annotations of CLDR {CLDR}, Copyright Unicode, Inc.,
/// Unicode License v3 (NOTICE).
namespace cae.emoji

/// The kernel loads this page by page from the program file and can drop it again, so it is searched as it
/// stands. `#GROUP` and `=SUBGROUP` lines stand before what they hold; an emoji is `RULE CHARS|NAME|KEYWORD|...`
/// without the space, where RULE says how `toned` works: 0 no skin tone, 1 after the first character,
/// 2 after the first and the last.
"""


def load(folder):
    folder.mkdir(parents=True, exist_ok=True)
    got = {}
    for name, (url, sha) in FILES.items():
        at = folder / name
        if not at.exists():
            with urllib.request.urlopen(url, timeout=60) as answer:
                at.write_bytes(answer.read())
        got[name] = at.read_bytes()
        if hashlib.sha256(got[name]).hexdigest() != sha:
            sys.exit(f"{at} is not the pinned file. Delete it and try again.")
    return got


def toned(chars, rule, tone):
    ends = {"1": {0}, "2": {0, max(i for i, c in enumerate(chars) if c != WIDE)}}[rule]
    return "".join("" if c == WIDE and i - 1 in ends else c + tone if i in ends else c for i, c in enumerate(chars))


def plain(text):
    """Without accents and typographic quotes, as people type."""
    flat = "".join(c for c in unicodedata.normalize("NFKD", text) if not unicodedata.combining(c))
    return re.sub(r"[^\x00-\x7f]", " ", flat.replace("\u2019", ""))


def words(text):
    return [w for w in re.split(r"[^0-9a-z]+", text.lower()) if w]


def table(got):
    notes = {}
    for name, key in ("annotations.json", "annotations"), ("derived.json", "annotationsDerived"):
        notes |= json.loads(got[name])[key]["annotations"]
    group, lines, with_tone = "", [], [set() for _ in TONES]
    rows = []
    for line in got["emoji-test.txt"].decode().splitlines():
        if head := re.match(r"# group: (.+)", line):
            group = head[1]
            if group != "Component":
                rows.append("#" + group)
        elif head := re.match(r"# subgroup: (.+)", line):
            if group != "Component":
                rows.append("=" + head[1].replace("-", " "))
        elif found := re.match(r"([0-9A-F ]+); fully-qualified +# \S+ E[\d.]+ (.+)", line):
            chars = "".join(chr(int(c, 16)) for c in found[1].split())
            tones = {c for c in chars if c in TONES}
            if len(tones) == 1:
                with_tone[TONES.index(tones.pop())].add(chars)
            elif not tones and group != "Component":
                rows.append((chars, found[2]))
    used = [set() for _ in TONES]
    for row in rows:
        if isinstance(row, str):
            lines.append(row)
            continue
        chars, name = row
        rule = "0"
        for r in "12":
            forms = [toned(chars, r, t) for t in TONES]
            known = [f in with_tone[i] for i, f in enumerate(forms)]
            assert all(known) or not any(known), chars
            if all(known):
                rule = r
                for i, f in enumerate(forms):
                    used[i].add(f)
                break
        has = set(words(name))
        keys = []
        extra = [] if name.isascii() else words(plain(name))
        for key in notes[chars.replace(WIDE, "")]["default"] + extra:
            key = key.lower()
            # What the name says already finds it, and ranks higher.
            if key not in keys and not (key.isascii() and words(key) and set(words(key)) <= has):
                keys.append(key)
            if not key.isascii() and (flat := " ".join(words(plain(key)))) and flat not in keys:
                keys.append(flat)
        parts = [rule + chars, name, *keys]
        assert not any(c in p for p in parts for c in '|"\n'), parts
        lines.append("|".join(parts))
    # The two rules must give every toned form Unicode lists, and no other.
    assert used == with_tone
    return HEAD + 'priv const TABLE: str = r"' + "\n".join(lines) + '\n"\n'


def main():
    args = [a for a in sys.argv[1:] if a != "--check"]
    got = load(pathlib.Path(args[0]) if args else OUT.parents[2] / "out/emoji-data")
    data = table(got).encode()
    if "--check" not in sys.argv:
        OUT.write_bytes(data)
    elif OUT.read_bytes() != data:
        sys.exit("FAIL: the table differs from what the data gives")
    print("ok: emoji data")


main()
