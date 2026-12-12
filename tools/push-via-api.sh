#!/bin/bash
# Push this folder to GitHub as one commit on main, through the GitHub API (no git needed).
# This Mac has no Command Line Tools, so git does not work here.
# Usage: GH=/path/to/gh tools/push-via-api.sh <owner/repo> "<commit message>"
# GH defaults to the gh on PATH. Run it from the project folder.
set -euo pipefail
GH="${GH:-gh}"
REPO="$1"; MSG="$2"
WORK=$(mktemp -d)

if ! HEAD=$("$GH" api "repos/$REPO/git/ref/heads/main" --jq .object.sha 2>/dev/null); then
  "$GH" api -X PUT "repos/$REPO/contents/README.md" -f message="Initial commit" \
    -f content="$(base64 -i README.md)" --jq .commit.sha >/dev/null
  HEAD=$("$GH" api "repos/$REPO/git/ref/heads/main" --jq .object.sha)
fi
BASE_TREE=$("$GH" api "repos/$REPO/git/commits/$HEAD" --jq .tree.sha)

{
  printf '{"base_tree":"%s","tree":[' "$BASE_TREE"
  first=1
  while IFS= read -r f; do
    f=${f#./}
    # the content goes in a file (big images are too long for a command line)
    { printf '{"encoding":"base64","content":"'; base64 -i "$f" | tr -d '\n'; printf '"}'; } > "$WORK/blob.json"
    sha=$("$GH" api "repos/$REPO/git/blobs" --input "$WORK/blob.json" --jq .sha)
    [ $first = 1 ] || printf ','
    first=0
    mode=100644; [ -x "$f" ] && mode=100755
    printf '{"path":"%s","mode":"%s","type":"blob","sha":"%s"}' "$f" "$mode" "$sha"
    echo "uploaded $f" >&2
  done < <(find . -type f ! -name .DS_Store ! -path './installers/*' ! -path './releases/*' ! -name '00 INSTALL*' ! -path './check/*' ! -path './build/*' ! -path './.git/*' | sort)
  printf ']}'
} > "$WORK/tree.json"
TREE=$("$GH" api "repos/$REPO/git/trees" --input "$WORK/tree.json" --jq .sha)

printf '{"message":"%s","tree":"%s","parents":["%s"]}' "$MSG" "$TREE" "$HEAD" > "$WORK/commit.json"
COMMIT=$("$GH" api "repos/$REPO/git/commits" --input "$WORK/commit.json" --jq .sha)
"$GH" api -X PATCH "repos/$REPO/git/refs/heads/main" -f sha="$COMMIT" --jq .object.sha
rm -rf "$WORK"
