#!/usr/bin/env bash
set -euo pipefail
upstream=ErrorFlynn/ytdlp-interface
note() { echo "$*" | tee -a "$GITHUB_STEP_SUMMARY"; }
fail() { note "::error::$*"; exit 1; }
merge_checked() {
    if ! git merge --no-ff --no-edit -m "$2" "$1"; then
        git diff --name-only --diff-filter=U | tee -a "$GITHUB_STEP_SUMMARY"
        git merge --abort || true
        fail "Manual merge needed on $3. No conflicting changes were pushed."
    fi
}

git config user.name 'github-actions[bot]'
git config user.email '41898282+github-actions[bot]@users.noreply.github.com'
tag=$(gh api "repos/$upstream/releases/latest" --jq .tag_name)
[[ $tag =~ ^v[0-9]+\.[0-9]+\.[0-9]+$ ]] || fail "Unexpected upstream release tag"
git fetch --no-tags "https://github.com/$upstream.git" \
    "refs/heads/main:refs/remotes/source/main" "refs/tags/$tag:refs/upstream/stable"
stable=$(git rev-parse 'refs/upstream/stable^{commit}')
git merge-base --is-ancestor "$stable" source/main || fail "Release is outside upstream main"
git merge-base --is-ancestor origin/custom origin/integration || fail "Integrate custom changes into integration first"
git switch -C main origin/main
base=$(git merge-base HEAD source/main)
git diff --quiet "$base" source/main -- .github || fail "Review upstream automation changes first"
git diff --quiet "$(git merge-base origin/integration "$stable")" "$stable" -- .github || fail "Review release automation changes first"
if ! git merge-base --is-ancestor source/main HEAD; then
    merge_checked source/main "Track $upstream main" main
    git push origin HEAD:refs/heads/main
    note "Updated main with upstream source."
fi
git switch -C integration origin/integration
if ! git merge-base --is-ancestor "$stable" HEAD; then
    merge_checked "$stable" "Merge $upstream $tag" integration
    # Do not run any scripts from the newly merged code with a write token.
    python3 - "$tag" <<'PY'
from pathlib import Path
import re
import sys
src = Path('ytdlp-interface')
if 'ver_tag {"' + sys.argv[1] + '"}' not in (src/'gui.hpp').read_text():
    sys.exit("Unexpected release version in gui.hpp")
path = src/'fork_update.hpp'
s = path.read_text()
match = re.findall(r'constexpr unsigned revision = (\d+);', s)
if len(match) != 1 or not 0 < int(match[0]) < 65535:
    sys.exit("Review fork version layout")
path.write_text(s.replace(f'constexpr unsigned revision = {match[0]};',
                          f'constexpr unsigned revision = {int(match[0])+1};'))
PY
    git add ytdlp-interface/fork_update.hpp
    git commit -m "Prepare next fork revision for $tag"
    git push origin HEAD:refs/heads/integration
    note "Updated integration to $tag. The published version is unchanged."
else
    note "Integration already includes $tag."
fi
sha=$(git rev-parse HEAD)
# GITHUB_TOKEN pushes do not trigger push workflows. Dispatch explicitly.
# Recheck on later schedules so a dispatch interruption can recover.
runs=$(gh api "repos/$GITHUB_REPOSITORY/actions/workflows/windows-build.yml/runs?branch=integration&head_sha=$sha&per_page=1" --jq '.total_count')
if [[ "$runs" == 0 ]]; then
    gh workflow run windows-build.yml --ref integration
    note "Requested Windows tests for $sha."
else
    note "Existing Windows build for $sha. Check the Build Windows x64 workflow for the result."
fi
