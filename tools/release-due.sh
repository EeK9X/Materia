#!/usr/bin/env bash
# release-due.sh <version> <latest.json now on the builds branch> <notes file> -- decides what the Release workflow does
# after a merge into main. Prints "due" or "skip"; fails when a new version still has the last version's notes.
# Skip: this version already has a GitHub release (needs gh, GH_TOKEN and GITHUB_REPOSITORY).
set -euo pipefail
V="${1:?usage: release-due.sh <version> <published latest.json> <notes file>}"; PUBLISHED="$2"; NOTES="$3"
if answer=$(gh api "repos/$GITHUB_REPOSITORY/releases/tags/v$V" 2>&1); then echo skip; exit 0; fi
# Only "not found" means there is no release. After any other error, publishing could replace a released zip.
case "$answer" in *"HTTP 404"*) ;; *) echo "Couldn't tell whether v$V has a release: $answer" >&2; exit 1;; esac
python3 -I - "$V" "$PUBLISHED" "$NOTES" <<'PY'
import json, sys
version, published, notes = sys.argv[1], json.load(open(sys.argv[2], encoding="utf-8")), open(sys.argv[3], encoding="utf-8").read().strip()
key = lambda v: [int(p) for p in v.split(".")]
if key(version) < key(published["version"]): sys.exit(f"{version} is older than the published {published['version']}")
if not notes: sys.exit(f"{sys.argv[3]} is empty")
if version != published["version"] and notes == published["notes"].strip():
    sys.exit(f"{sys.argv[3]} still has the notes of {published['version']}: write what changed in {version}")
PY
echo due
