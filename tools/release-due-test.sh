#!/usr/bin/env bash
# Tests tools/release-due.sh with a stand-in for gh: v9.0.0 has a release, v7.0.0 gets a server error, others have none.
set -uo pipefail
cd "$(dirname "$0")/.."
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
cat > "$T/gh" <<'GH'
#!/bin/sh
case "$2" in
*/v9.0.0) echo '{}';;
*/v7.0.0) echo 'gh: Server Error (HTTP 502)' >&2; exit 1;;
*) echo 'gh: Not Found (HTTP 404)' >&2; exit 1;;
esac
GH
chmod +x "$T/gh"; export PATH="$T:$PATH" GITHUB_REPOSITORY=owner/app
echo '{"version": "6.0.0", "notes": "Old notes."}' > "$T/latest.json"
fail=0
t() {   # t <what> <version> <notes> <expected: skip, due, or part of the error>
    printf '%s\n' "$3" > "$T/notes.txt"
    out=$(bash tools/release-due.sh "$2" "$T/latest.json" "$T/notes.txt" 2>&1); rc=$?
    case "$4" in skip|due) [ $rc -eq 0 ] && [ "$out" = "$4" ];; *) [ $rc -ne 0 ] && [[ "$out" == *"$4"* ]];; esac \
        && echo "PASS release-due: $1" || { echo "FAIL release-due: $1 ($rc: $out)"; fail=1; }
}
t "a released version is left alone" 9.0.0 "New." skip
t "a new version with new notes is published" 8.0.0 "New." due
t "a published version without a release gets one" 6.0.0 "Old notes." due
t "the last version's notes stop it" 8.0.0 "Old notes." "still has the notes of 6.0.0"
t "empty notes stop it" 8.0.0 "" "is empty"
t "an older version stops it" 5.0.0 "New." "older than the published 6.0.0"
t "an error from GitHub stops it" 7.0.0 "New." "Couldn't tell"
exit $fail
