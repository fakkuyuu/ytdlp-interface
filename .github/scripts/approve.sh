#!/usr/bin/env bash
set -euo pipefail
[[ $RUN_ID =~ ^[1-9][0-9]*$ ]] || { echo 'Enter a numeric run ID'; exit 1; }
sha=$(gh api "repos/$GITHUB_REPOSITORY/actions/runs/$RUN_ID" --jq '
  select(.path == ".github/workflows/windows-build.yml"
      and .head_branch == "integration" and .head_repository.full_name == "fakkuyuu/ytdlp-interface"
      and (.event == "push" or .event == "workflow_dispatch")
      and .status == "completed" and .conclusion == "success") | .head_sha')
[[ $sha =~ ^[0-9a-f]{40}$ ]] || { echo 'Not a successful integration build'; exit 1; }
git merge-base --is-ancestor "$sha" origin/integration
git merge-base --is-ancestor origin/custom "$sha"
git diff --exit-code HEAD "$sha" -- .github/workflows/windows-build.yml
version() {
  git show "$1:ytdlp-interface/gui.hpp" | sed -nE 's/.*ver_tag *\{"(v[0-9]+\.[0-9]+\.[0-9]+)"\}.*/\1/p'
}
revision() {
  git show "$1:ytdlp-interface/fork_update.hpp" | sed -nE 's/.*constexpr unsigned revision = ([0-9]+);/\1/p'
}
base=$(version "$sha")
rev=$(revision "$sha")
[[ $base =~ ^v[0-9]+\.[0-9]+\.[0-9]+$ && $rev =~ ^[1-9][0-9]{0,4}$ ]] || exit 1
if [[ $(git rev-parse origin/custom) != "$sha" ]]; then
  if [[ $(git rev-parse origin/custom) == 7d8ed2a2c7c1517b16ae5870addd4c8ae644b5c5 ]]; then
    old=13
  else
    old=$(revision origin/custom)
  fi
  [[ $old =~ ^[1-9][0-9]{0,4}$ && $rev -gt $old ]] || { echo 'Increase the fork revision before publishing'; exit 1; }
fi
tag="$base-r$rev"
if git show-ref --quiet --verify "refs/tags/$tag"; then
  [[ $(git rev-parse "refs/tags/$tag^{commit}") == "$sha" ]] || exit 1
fi
echo "sha=$sha" >> "$GITHUB_OUTPUT"
echo "tag=$tag" >> "$GITHUB_OUTPUT"
