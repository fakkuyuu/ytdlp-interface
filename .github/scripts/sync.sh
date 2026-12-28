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
# Keep the upstream mirror current, but never auto-merge a release into the fork.
# A clean text merge can still change the behavior of an existing fork feature.
if git merge-base --is-ancestor "$stable" origin/integration; then
    note "Integration already includes $tag."
else
    fork_base=$(git merge-base origin/integration "$stable")
    note "### Review needed for [$tag](https://github.com/$upstream/releases/tag/$tag)"
    note "[Upstream changes](https://github.com/$upstream/compare/$fork_base...$stable)"
    git diff --shortstat "$fork_base" "$stable" | tee -a "$GITHUB_STEP_SUMMARY"
    note "Compare overlapping fixes with the fork before merging. Integration and custom are unchanged."
    echo "::notice::Upstream $tag is ready for review. No automatic integration."
fi
