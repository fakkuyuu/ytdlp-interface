# Maintaining the fakkuyuu Windows fork

- `main` tracks ErrorFlynn/main with the fork's automation in .github. The application source here is upstream.
- `integration` contains the experimental Windows fork. Each push runs **Build Windows x64** with read-only repository access. Work on this branch, keeping the revision in ytdlp-interface/fork_update.hpp higher than the last published one. Keep windows-build.yml identical here and on main.
- `custom` is the approved line, starting with r13. Neither daily sync nor building changes this branch.
- The old fix/recover-unfinished-downloads branch remains at r13 as a fallback.

**Sync upstream** runs daily at 21:17 UTC and can be started manually from main. It updates the upstream mirror on main and links any pending stable release in the job summary. It never pushes to integration or custom. Changes to upstream automation require manual review.

## Review a stable release

1. Compare the release with the last shared commit and check the affected behavior in integration, even when Git reports no conflicts. Keep fork fixes that cover more cases. Check queue recovery, channel downloads, Watch, local encoding, the formats dialog and the fork updater where relevant.
2. Merge the reviewed stable tag into integration, keeping both parents. Resolve overlaps by behavior, keep the fork build workflow intact, and increase the revision in ytdlp-interface/fork_update.hpp. Document any upstream fixes superseded by fork code in the merge commit.
3. Push integration to run **Build Windows x64**. Check the build and regression tests for that exact commit. A failed build can be rerun or dispatched manually on integration. Publishing stays separate.

## Test and approve

1. Open the successful Build Windows x64 run. Download ytdlp-interface-windows-x64 and try the executable with a copy of your installation including 7z.dll. Check existing queues, restart recovery, downloads and UI settings. Keep the run ID from the summary or URL.
2. To publish, the owner runs **Publish approved build** from **main**, entering that run ID. This is public release approval. It can publish an earlier tested candidate if it still descends from custom. A superseded fork revision cannot be published.
3. The workflow checks the successful run's origin and commit, compares the EXE with the single file in the update archive, then advances custom and the release tag together. It publishes ytdlp-interface.7z on this fork. If the release upload is interrupted after pushing the tag, inspect any draft before retrying the same run.

r13 still uses the upstream updater. Replace its executable manually once. Starting with r14 only published stable fork releases with a matching package appear in the application updater. Existing yt-dlp, FFmpeg and Deno updater channels are independent.
