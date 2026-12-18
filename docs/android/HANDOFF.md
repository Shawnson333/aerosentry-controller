# Android and controller handoff

Updated 2026-12-18. Starter only. No Android code built, no device checks performed for this work. See [the prompt](../../android/START_HERE.md) and [contract](CONTRACT.md).

| Owner | Branch | Next work |
| --- | --- | --- |
| Android Studio Codex | android-app | Create the Gradle project under android/, implement live control, CSV import, graphs, export, sharing and mock archive client. Record gaps here. |
| Controller Codex | v1-beta | Review the proposed archive interface and plan a read-only source of controller CSVs. Preserve the existing web client. Review Purge settings side effects and live status gaps before proposing changes. |

## Working together

Use separate worktrees. Fetch origin before starting. Check branch, HEAD and working tree. Read the other branch's handoff with Git when it has newer work. Bring reviewed changes across via PRs. Do not overwrite the other checkout, change its branch, force-push or store live data in Git. Git shares committed work, not chat history or running sessions.

Append dated entries with owner, branch, commit or PR, behavior delivered, tests actually run, gaps, requests for the other side and the next step. Use separate entries for concurrent work. Keep NEXT_SESSION.md concise and reconcile handoffs when merging. Changes to the contract need matching examples, consumer and provider checks.

## Open requests

- No SD download service yet. Controller owner to confirm archive v1, source folder, snapshot consistency and eventual automated transfer. Android owner to start with the synthetic fixtures and file picker.
- Android owner to map panel functions to supported, read-only, local-only or missing. Request only the missing data or capabilities. No remote Recharge or remote Auto Recharge under any circumstances.
- Keep Android and controller test permissions separate. No live operations are authorized by these files.
