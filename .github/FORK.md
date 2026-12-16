# Maintaining the fakkuyuu Windows fork

- `main` tracks ErrorFlynn/main with the fork's automation in .github. The application source here is upstream.
- `integration` contains the experimental Windows fork. Each push runs **Build Windows x64** with read-only repository access. Work on this branch, keeping the revision in ytdlp-interface/fork_update.hpp higher than the last published one. Keep windows-build.yml identical here and on main.
- `custom` is the approved line, starting with r13. Neither daily sync nor building changes this branch.
- The old fix/recover-unfinished-downloads branch remains at r13 as a fallback.

**Sync upstream** runs daily at 21:17 UTC and can be started manually from main. Only stable upstream releases are merged into integration. Merges keep their parents. A new release increments the fork revision. Existing candidates are retained and a clean sync does not rebuild them. An incoming .github change or a conflict fails the sync. See the job summary, resolve conflicts on integration, and push a merge commit with an increased revision. To retry a failed build, use Re-run jobs on that build or run Build Windows x64 on integration.

## Test and approve

1. Open the successful Build Windows x64 run. Download ytdlp-interface-windows-x64 and try the executable with a copy of your installation including 7z.dll. Check existing queues, restart recovery, downloads and UI settings. Keep the run ID from the summary or URL.
2. To publish, the owner runs **Publish approved build** from **main**, entering that run ID. This is public release approval. It can publish an earlier tested candidate if it still descends from custom. A superseded fork revision cannot be published.
3. The workflow checks the successful run's origin and commit, compares the EXE with the single file in the update archive, then advances custom and the release tag together. It publishes ytdlp-interface.7z on this fork. If the release upload is interrupted after pushing the tag, inspect any draft before retrying the same run.

r13 still uses the upstream updater. Replace its executable manually once. Starting with r14 only published stable fork releases with a matching package appear in the application updater. Existing yt-dlp, FFmpeg and Deno updater channels are independent.
