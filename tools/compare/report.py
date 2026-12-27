#!/usr/bin/env python3
"""Build a local HTML page from capture.py results, with each engine beside the reference.

  report.py RESULTS_DIR [--set test-set.json] [--reference DIR] [--engines base,final]

A reference is DIR/<id>/ref-<seconds>.png; without one the wallpaper's own preview is shown,
labelled as a guide only. Scores flag likely problems for a person to look at, nothing more.
Ratings typed into RESULTS_DIR/ratings.json ({"id": {"engine": ["wrong", "note"]}}) are shown.
"""
import argparse, html, json, re
from pathlib import Path
from PIL import Image, ImageChops, ImageStat

WORKSHOP = Path.home() / ".local/share/Steam/steamapps/workshop/content/431960"
PROBLEMS = [("shader failed", r"unit parsing Failed|Program Linking Failed|shader compil\w* failed"),
            ("object skipped", r"Failed to setup object"), ("puppet rejected", r"Unsupported puppet|usable MDLV"),
            ("script error", r"(Type|Reference|Syntax|Range)Error"), ("crash", r"terminate called|Segmentation|SIGSEGV")]


def small(path):
    return Image.open(path).convert("RGB").resize((160, 90))


def difference(a, b):
    return sum(ImageStat.Stat(ImageChops.difference(small(a), small(b))).mean) / 3


def frames(folder, name):
    return sorted(folder.glob(f"{name}-[0-9]*.png"), key=lambda p: float(p.stem.rsplit("-", 1)[1]))


def flags(folder, name):
    """Return (list of flags, counts per problem) for one engine's run."""
    info = json.loads((folder / f"{name}.json").read_text())
    log = (folder / f"{name}.log").read_text(errors="replace") if (folder / f"{name}.log").exists() else ""
    counts = {label: n for label, pattern in PROBLEMS if (n := len(re.findall(pattern, log)))}
    shots, found = frames(folder, name), []
    if info.get("error"):
        found.append("capture error")
    if info.get("exit") is not None:
        found.append(f"engine exited ({info['exit']})")
    if info.get("first_frame") is None:
        found.append("nothing drawn")
    elif shots and max(ImageStat.Stat(small(shots[-1])).stddev) < 3:
        found.append("flat colour")
    if len(shots) > 1 and max(difference(shots[0], s) for s in shots[1:]) < 0.02:
        found.append("no motion")
    return found, counts


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("results", type=Path)
    parser.add_argument("--set", type=Path)
    parser.add_argument("--reference", type=Path)
    parser.add_argument("--engines", type=lambda s: s.split(","), help="only show these, in this order")
    args = parser.parse_args()
    root = args.results.resolve()
    about = json.loads(args.set.read_text()) if args.set else {}
    ratings = json.loads((root / "ratings.json").read_text()) if (root / "ratings.json").exists() else {}
    order = {"base": 0, "merged": 1}
    summary, body = {}, []
    for folder in sorted(p for p in root.iterdir() if p.is_dir()):
        names = sorted((p.stem for p in folder.glob("*.json")), key=lambda n: (order.get(n, 9), n))
        if args.engines:
            names = [n for n in args.engines if n in names]
        if not names:
            continue
        wid, info = folder.name, about.get(folder.name, {})
        cells = []
        refs = frames(args.reference / wid, "ref") if args.reference else []
        previews = [] if refs else sorted((WORKSHOP / wid).glob("preview.*"))
        picture = lambda p: f'<a href="{p.as_uri()}"><img loading="lazy" src="{p.as_uri()}"></a>'
        cells.append(f"<td><b>{'Reference' if refs else 'Preview (guide only)'}</b><br>{''.join(map(picture, refs or previews[:1]))}</td>")
        for name in names:
            found, counts = flags(folder, name)
            summary.setdefault(wid, {})[name] = {"flags": found, "counts": counts}
            first = frames(folder, names[0])
            shots = frames(folder, name)
            change = f"{difference(first[-1], shots[-1]):.1f}" if name != names[0] and first and shots else ""
            rating, note = (ratings.get(wid, {}).get(name) or ["unrated", ""])
            text = ", ".join(found + [f"{k} x{v}" for k, v in counts.items()]) or "no flags"
            cells.append(f'<td><b>{html.escape(name)}</b> <span class="{rating.split()[0]}">{rating}</span> {html.escape(note)}'
                         f"<br><small>{html.escape(text)}{' | change ' + change if change else ''}</small><br>{''.join(map(picture, shots))}</td>")
        body.append(f'<h3 id="{wid}">{html.escape(str(info.get("title", wid)))} <small>{wid} {info.get("type", "")} '
                    f'{html.escape(", ".join(info.get("feats", {})))}</small></h3><table><tr>{"".join(cells)}</tr></table>')
    (root / "summary.json").write_text(json.dumps(summary, indent=1))
    (root / "index.html").write_text("""<!doctype html><meta charset="utf-8"><title>Engine comparison</title><style>
body{font:14px system-ui;background:#181818;color:#ddd;margin:1em}img{width:300px;margin:2px;vertical-align:top}
table{border-collapse:collapse}td{vertical-align:top;padding:4px;border-left:1px solid #444}small{color:#999}a{color:#8cf}
.correct{color:#6d6}.minor{color:#dd6}.wrong,.blank,.crash{color:#f77}</style><h1>Engine comparison</h1>
<p>Pictures run left to right in time. Flags and change scores only suggest where to look.</p>""" + "\n".join(body))
    print(root / "index.html", len(body), "wallpapers")


if __name__ == "__main__":
    main()
