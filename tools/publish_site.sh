#!/usr/bin/env bash
# Publish build/site to the gh-pages branch of ANetResearch/ANetCard.
#
# The branch is an orphan that holds only the generated site; each publish
# replaces it with a single commit, so preview media never accumulates in
# history. The token is read from a file and handed to git through a
# credential helper; it is never written to the repository or the remote URL.
#
#   GH_TOKEN_FILE=/path/to/token tools/publish_site.sh
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SITE="${SITE:-$ROOT/build/site}"
REPO="${REPO:-https://github.com/ANetResearch/ANetCard.git}"
: "${GH_TOKEN_FILE:?set GH_TOKEN_FILE to a file holding a GitHub token with contents write access}"
[ -f "$SITE/index.html" ] || { echo "no site at $SITE (run tools/build_site.py)"; exit 1; }

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
cp -a "$SITE/." "$WORK/"
cd "$WORK"
git init -q -b gh-pages
git add -A
git -c user.name="${GIT_AUTHOR_NAME:-ANet Card build}" \
    -c user.email="${GIT_AUTHOR_EMAIL:-build@users.noreply.github.com}" \
    commit -q -m "Asset previews $(date -u +%Y-%m-%dT%H:%MZ)" -m "${COMMIT_TRAILER:-}"
git -c credential.helper= \
    -c credential.helper="!f() { echo username=x-access-token; echo \"password=\$(cat '$GH_TOKEN_FILE')\"; }; f" \
    push -q --force "$REPO" gh-pages:gh-pages
echo "published $(git rev-parse --short HEAD) to gh-pages"
