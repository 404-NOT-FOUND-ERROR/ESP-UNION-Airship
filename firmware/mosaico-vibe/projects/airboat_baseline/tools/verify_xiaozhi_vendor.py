"""Verify or refresh the reviewable delta against the frozen Xiaozhi source."""
import argparse
import difflib
import hashlib
import json
from pathlib import Path
import subprocess

APP = Path(__file__).resolve().parents[1]
SOURCE = APP.parents[3] / "references/esp-xiaozhi-0.1.3_1"
DEST = APP / "third_party/esp_xiaozhi"
MANIFEST = APP / "third_party/esp_xiaozhi-source.json"
PATCH = APP / "third_party/esp_xiaozhi-airboat.patch"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--refresh", action="store_true", help="Record the current reviewed vendor delta")
    args = parser.parse_args()
    manifest = json.loads(MANIFEST.read_text(encoding="utf8"))
    expected = {entry["path"]: entry for entry in manifest["files"]}
    upstream = {p.relative_to(SOURCE).as_posix(): p for p in SOURCE.rglob("*") if p.is_file()}
    vendored = {p.relative_to(DEST).as_posix(): p for p in DEST.rglob("*") if p.is_file()}
    assert expected.keys() == upstream.keys() == vendored.keys(), "Vendor file inventory changed"
    files, diff, changed = [], [], []
    for name, entry in expected.items():
        base, local = upstream[name].read_bytes(), vendored[name].read_bytes()
        before = hashlib.sha256(base).hexdigest()
        after = hashlib.sha256(local).hexdigest()
        assert before == entry["upstream_sha256"], f"Pinned source changed: {name}"
        files.append({"path": name, "upstream_sha256": before, "vendored_sha256": after})
        if base != local:
            changed.append(name)
            diff.extend(difflib.unified_diff(base.decode("utf8").splitlines(True), local.decode("utf8").splitlines(True),
                fromfile="a/"+name, tofile="b/"+name))
    patch = "".join(diff)
    if args.refresh:
        manifest["files"] = files
        MANIFEST.write_text(json.dumps(manifest, indent=2)+"\n", encoding="utf8", newline="\n")
        PATCH.write_text(patch, encoding="utf8", newline="\n")
    else:
        assert files == manifest["files"], "Vendor hashes need refresh"
        assert PATCH.read_text(encoding="utf8") == patch, "Review patch needs refresh"
    subprocess.run(["git", "apply", "--no-index", "--reverse", "--check", str(PATCH)], cwd=DEST, check=True,
        capture_output=True)
    print(json.dumps({"status": "passed", "files": len(files), "patched": changed}))


if __name__ == "__main__":
    main()
