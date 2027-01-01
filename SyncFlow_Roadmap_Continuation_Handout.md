# SyncFlow Roadmap Continuation Handout

**Prepared:** 2027-01-01  
**Repository:** https://github.com/siavashdalir/syncflow  
**Branch:** `main`  
**Latest repository head inspected:** `87aa1b1b27164d2e71c73a1be9f40a6eae3b4f1f`
**Handout publication:** added at the repository root as `SyncFlow_Roadmap_Continuation_Handout.md`; the inspected `main` branch did not previously contain this path.  
**Previous verified CI baseline:** run #19 / `53162545413`, commit `2bc5afa02a9cd812aaec170e0cc8dff0a04ce92c`  
**Original roadmap:** `SyncFlow_Product_Review_and_Roadmap(1).md`

---

## 1. Goal and product direction

Continue implementing the original SyncFlow product and engineering roadmap until all deliverables are implemented and validated. SyncFlow is intended to become a high-tier native Linux workspace for software projects, AI agents, and isolated execution.

The central product model remains:

> A project is the central workspace. Chats, agents, tasks, files, tools, executions, approvals, changes and history belong to that project.

Preserve the native C++17/Xlib/Cairo/PangoCairo/Xlive direction. Do not introduce Qt, Electron, a browser frontend, or a web UI as a shortcut.

## 2. Verified repository state

- Repository: `https://github.com/siavashdalir/syncflow`
- Branch: `main`
- Latest inspected head: `7712c5ab9f2e17de2170a016829fc0cc4119e776`.
- The schema-v5 project registry, legacy-data adoption and cross-project persistence isolation passed GitHub Actions run ID `53170111663` for commit `a173372c585d175daee7077cef6f5d5043bee655`. The run's Configure, Build and Test steps all completed successfully.
- The recent-project registry and ordering correction passed GitHub Actions run ID `53170698907` for commit `e4cfcdc17046e3822a5021128f7dde2850d14a39`. The visible dropdown, project-menu click handling and Escape dismissal passed GitHub Actions run ID `53170983806` for code commit `0eaffafe97039ecc6a0c33bbae8fd9a90f483db7`. README and security/architecture wording corrections followed.
- No local build was run. Runtime interaction under X11, actual project switching with multiple directories, Incus cancellation, workspace relinking and the opened-directory relocation race remain unverified.

## 3. Work implemented in this batch

### 3.1 Per-invocation command approval — implemented, validation pending

The Gemini `run_command` path no longer calls `SandboxRunner::run()` immediately.

Changes:
- `include/syncflow/core/llm_client.hpp`
  - Added `CommandApproval` event type and command ID/program/argument payload.
  - Added `resolveCommandApproval()`.
  - Added condition-variable state for one pending command.
- `src/core/llm_client.cpp`
  - Emits a command approval event before execution.
  - Blocks the LLM worker until the matching command ID is explicitly approved or denied.
  - Calls the sandbox only after approval.
  - Denial returns a tool error to Gemini without executing the command.
  - Cancellation wakes the approval wait and prevents execution.
- `include/syncflow/ui/main_window.hpp`
  - Added pending command review state.
- `src/ui/main_window.part01.inc`
  - Routes status-bar Allow/Deny actions to command approval while a command is pending.
  - Renders the review overlay in normal and full-screen chat layouts.
- `src/ui/main_window.part03.inc`
  - Displays executable, argument vector, working directory, backend context, and Allow/Deny instructions.
- `src/ui/main_window.part04.inc`
  - Handles command approval events and resolves the worker wait.
- `docs/SECURITY.md`, `docs/ARCHITECTURE.md`, `README.md`
  - Updated command authorization behavior and validation status.

Important limitations:
- Approval is in-memory and per invocation; it is not a durable approval-request record.
- No risk classifier yet distinguishes destructive, network-capable, credential-sensitive, or long-running commands.
- No remembered project/policy-scoped approval rules.
- No dedicated broker audit log or persistent run timeline.
- The UI currently shows one active command approval at a time, consistent with the sequential worker tool loop.
- The command overlay needs interactive testing at small window sizes and with very long argument vectors.
- The approval lifecycle has not yet received dedicated automated state-machine tests.

### 3.2 Descriptor-anchored project file operations — implemented, validation pending

Changes:
- `include/syncflow/core/file_service.hpp`
  - `FileService` now owns an open project-root directory descriptor.
  - Copy construction/assignment are disabled to prevent descriptor ownership mistakes.
  - Added a destructor to close the root descriptor.
- `src/core/file_service.cpp`
  - Opens and retains the canonical project root.
  - Uses Linux `openat2` with `RESOLVE_BENEATH`, `RESOLVE_NO_SYMLINKS`, and `RESOLVE_NO_MAGICLINKS` for reads where available.
  - Falls back to descriptor-relative parent traversal using `openat(O_DIRECTORY|O_NOFOLLOW)` and final `openat(O_NOFOLLOW)`.
  - Writes create a private temporary file relative to the verified parent directory descriptor and replace the destination using `renameat`.
  - Existing regular-file permission bits are preserved; new files use mode `0600`.
  - Parent directory replacement cannot redirect the final read/write outside the opened project directory.
- `tests/test_core.cpp`
  - Added coverage for parent-directory symlink escape attempts on both read and write.
  - Added a concurrent path-swap stress test that alternates a real parent directory with a symlink to an outside directory while reads/writes execute; outside content must remain unchanged.
- `docs/SECURITY.md`, `docs/ARCHITECTURE.md`, `README.md`
  - Updated file-service security design and validation status.

Remaining verification:
- Add concurrent race/stress tests that repeatedly swap parent paths/symlinks during read and write attempts, including moving an already-opened parent directory outside the project tree; descriptor anchoring alone does not prevent that directory relocation.
- Verify `openat2` and fallback behavior on supported kernels.
- Review metadata behavior: ownership, ACLs, xattrs, timestamps and read-only destination semantics.
- `listFiles()` still uses filesystem traversal by path; actual file opens/writes are descriptor-anchored, but lazy bounded discovery and ignore rules remain outstanding.


### 3.3 Ordered SQLite migrations and durable run schema — implemented, validation pending

Changes:
- `src/core/chat_store.cpp`
  - Replaced the one-shot schema initializer with ordered, transactional migrations.
  - Fresh databases migrate through schema v1 and v2; existing v1 databases receive only v2.
  - Databases with a schema version newer than this build supports are rejected without downgrade.
  - Failed database opens now close the SQLite handle; the schema-version query is finalized before migration begins.
  - Schema v2 adds `agent_runs`, `run_events` and `command_approvals`, including foreign keys, status/decision checks, per-run event sequence uniqueness, per-run command identity uniqueness and lookup indexes.
- `tests/test_core.cpp`
  - Added checks for fresh v0-to-v2 migration and creation of all three durable tables.
  - Added a v1-to-v2 upgrade check.
  - Added a deliberately broken migration case to check transactional rollback and unchanged `user_version`.
  - Added a future-schema rejection check.
- `docs/ARCHITECTURE.md`, `docs/SECURITY.md`, `README.md`
  - Documented schema v2 and explicitly stated that the new durable tables are not yet connected to the in-memory LLM approval flow.

Implementation details:
- `include/syncflow/core/types.hpp` now defines durable run, event and command-approval records.
- `include/syncflow/core/chat_store.hpp` and `src/core/chat_store.cpp` expose create/update/load run operations, ordered event append/load, and command approval create/resolve/load.
- Run transitions cannot move backward from terminal states. Event writes require the next sequence number and are serialized in a transaction. A command approval can be resolved only once from `pending`.
- `src/core/llm_client.cpp` now accepts a pre-release callback; the native UI uses it to persist the approval decision before waking the model worker.
- `src/ui/main_window.part04.inc` creates a durable run before sending the model request, records lifecycle events, persists the exact command argv/workspace/backend, and fails closed by denying a command if approval persistence fails.
- Cancellation marks a pending approval and active run as cancelled.

Important limitations:
- Command execution exit status, stdout/stderr, timeout and artifact records are not yet appended to the durable run timeline.
- Project IDs are not yet backed by a stable project registry; current run records retain the chat ID and leave project ID empty.
- The v1 migration test uses a minimal v1-shaped database; add a fixture based on the complete historical v1 schema before considering migration compatibility fully verified.
- Backup/restore and migration interruption/recovery testing remain outstanding.
- Dedicated LLM/UI approval lifecycle tests and runtime UI checks remain outstanding.
- No build or test was executed in this session.



### 3.4 Sandbox process-launch and environment isolation — implemented, validation pending

Changes:
- `include/syncflow/core/sandbox.hpp`, `src/core/sandbox.cpp`
  - Resolve the sandbox launcher executable and construct argv/environment arrays in the parent process.
  - Removed post-fork C++ vector allocation and PATH-searching `execvp`; the child now calls `execve` with prebuilt data.
  - Restrict the child setup path to process/descriptor syscalls and immediate exec; fail closed if process setup or any resource limit cannot be applied.
  - Close inherited host descriptors before executing the launcher, including the X11 connection, SQLite handle and LLM wake pipe. Use `close_range` where supported and a bounded descriptor-loop fallback.
  - Give the host launcher a small environment allowlist. Bubblewrap now uses `--clearenv` and explicitly sets guest HOME, PATH and locale, preventing the Gemini API key and display/SSH-agent variables from entering sandboxed commands.
  - Incus host-client configuration variables are limited to HOME and XDG config/runtime paths; they are not forwarded to the guest command.
- `tests/test_core.cpp`
  - Added a fake bubblewrap launcher regression test that sets sentinel Gemini/display variables and checks the host launcher does not inherit them and that `--clearenv` is present.
- `README.md`, `docs/ARCHITECTURE.md`, `docs/SECURITY.md`
  - Documented process-launch, descriptor and environment boundaries.

Engineering rationale:
- Linux documents that after `fork()` in a multithreaded process, the child should call only async-signal-safe functions until `execve()`; GNU libc also marks PATH-searching `execvp()` as heap-unsafe. The implementation keeps the existing resource-limit and process-group behavior while removing child-side C++ allocation and environment inheritance. See the Linux `fork(2)` and GNU libc exec documentation.

Remaining verification:
- These changes were committed after the latest successful CI head and have not yet been compiled or tested.
- Add stress tests that launch/cancel multiple sandbox processes while other threads allocate and use SQLite.
- Verify descriptor cleanup and environment isolation under bubblewrap and Incus runtime configurations.
- Confirm the fallback descriptor loop on kernels without `close_range`.



### 3.5 Command risk classification and approval review — implemented, validation pending

Changes:
- `include/syncflow/core/command_policy.hpp`, `src/core/command_policy.cpp`
  - Added a deterministic classifier for low/medium/high/critical command risk.
  - Flags destructive file operations and Git history rewrites, network-capable Git/package-manager commands, credential-sensitive arguments, long-running build/test operations, and arbitrary interpreter execution.
  - Classification considers the selected sandbox backend. Bubblewrap network isolation is distinguished from Incus, where the configured instance's network policy must be checked.
  - Classification is advisory: every invocation still requires explicit user approval; no automatic approval or remembered policy is introduced.
- `src/core/llm_client.cpp`, `include/syncflow/core/llm_client.hpp`
  - Attach the classification to each command-approval event before it reaches the UI.
- SQLite schema v3 and `ChatStore`
  - Persist risk level, rationale and capability flags alongside the exact command invocation and approval decision.
  - Existing v2 approvals receive a conservative `medium` default during migration.
- `src/ui/main_window.part03.inc`, `src/ui/main_window.part04.inc`
  - Show risk level, destructive/network/credential/long-running flags and a rationale in the native approval overlay.
  - Keep the existing explicit Allow/Deny requirement.
- `tests/test_core.cpp`
  - Added v2-to-v3 migration coverage, persisted risk metadata checks and classifier tests for destructive commands, forced Git pushes, secret paths, interpreter execution, builds and safe reads.
- Updated CMake and canonical README/architecture/security documentation.

Important limitations:
- The classifier is heuristic and does not parse every command's semantics. It must not be treated as a substitute for sandbox enforcement or human review.
- The current policy still asks for explicit approval for all commands; risk-based deny/step-up policy and project-scoped remembered approvals remain open.
- Incus network capability is not inspected dynamically; the overlay warns that the configured instance policy must be checked.
- New schema v3, classifier, UI and test changes have not yet completed CI validation.



### 3.6 Durable command execution outcomes — implemented, validation pending

Changes:
- `src/core/llm_client.cpp`, `include/syncflow/core/llm_client.hpp`
  - Added a `CommandResult` event emitted after each approved sandbox invocation, carrying command ID, exit code, timeout state, stdout and stderr.
- SQLite schema v4 and `ChatStore`
  - Added execution status, exit code, timeout flag, bounded stdout/stderr and completion timestamp to command approvals.
  - Resolving an approval now transitions execution state to `running`, `denied` or `cancelled`.
  - Added `completeCommandExecution()`, which accepts results only for an allowed/running approval, stores at most 64 KiB per output stream and transitions to completed/failed/timed_out.
  - Existing v3 records with decision=allowed migrate to execution state `unknown`, because their actual outcome cannot be reconstructed.
- `src/ui/main_window.part04.inc`
  - Tracks the active approval through execution and persists the matching command result event.
  - Denied/cancelled approvals do not receive fabricated execution results.
- `tests/test_core.cpp`
  - Added v3-to-v4 migration coverage and tests for successful output capture, one-time result completion, denied status and timeout persistence.
- Updated README, architecture and security documentation.

Important limitations:
- Result persistence currently occurs when the UI drains the worker's result event. A process crash after command completion but before that event is handled can lose the captured result; move result persistence into a durable worker-side recorder or add a recovery protocol.
- Active process cancellation is not yet propagated from the UI into the sandbox process group.
- Artifact capture and reproducible run snapshots remain outstanding.



### 3.7 User-facing cancellation of active sandbox commands — implemented, validation pending

Changes:
- `include/syncflow/core/sandbox.hpp`, `src/core/sandbox.cpp`
  - Added an optional atomic cancellation flag to sandbox execution.
  - The process loop observes cancellation, sends SIGTERM to the launcher process group, allows a 500 ms grace period, then sends SIGKILL if the process group or captured-output pipes remain active.
  - Cancellation before launch is also reported distinctly.
- `src/core/llm_client.cpp`, `include/syncflow/core/llm_client.hpp`
  - Pass the LLM cancellation flag through to sandbox execution and emit a command-result event with a distinct cancelled state.
- SQLite schema v4 / `ChatStore`
  - Persist command execution state as cancelled, distinct from denied, failed or timed out.
- `src/ui/main_window.part01.inc`, `src/ui/main_window.part03.inc`
  - Added a native status-bar Cancel control while a model run is active, including while a command is waiting for approval or executing.
- `tests/test_core.cpp`
  - Added a fake-launcher process-group cancellation test and cancelled execution-result persistence coverage.
- Updated README, architecture and security documentation.

Limitations:
- CI has passed the main cancellation implementation/test commit; a later small result-message change is under a new CI run.
- Incus remote command termination when the local Incus client is killed has not been runtime-verified; process-group termination is verified only for the local launcher path.
- Closing the application during an executing command can leave an approval record in `running`; startup recovery should reconcile such records to `unknown` or `cancelled`.
- Cancellation is cooperative and process-group based; kernel tasks stuck in uninterruptible sleep may not terminate promptly.



### 3.8 Startup recovery for interrupted agent work — implemented, validation pending

Changes:
- `include/syncflow/core/types.hpp`, `include/syncflow/core/chat_store.hpp`, `src/core/chat_store.cpp`
  - Added `RecoverySummary` and `recoverInterruptedState()`.
  - In one SQLite transaction, stale pending approvals become cancelled, allowed commands whose execution was still marked running become unknown (not falsely successful/failed), and queued/running agent runs become failed.
  - Append recovery events to each affected run timeline using the next sequence number.
  - Recovery is idempotent; a second pass should report zero changes.
- `src/ui/main_window.part04.inc`, `include/syncflow/ui/main_window.hpp`
  - Acquire an exclusive `flock` on a database-adjacent lock file before recovery. A second SyncFlow process using the same database fails startup rather than treating another process's active run as interrupted.
  - Fail startup if the database cannot be opened, the lock cannot be acquired, or recovery cannot be committed.
  - Show a concise recovery summary in the status bar.
- `tests/test_core.cpp`
  - Added recovery coverage for stale pending approvals, running command results, interrupted runs, recovery timeline events and idempotence.
- Updated README, architecture and security documentation.

Limitations:
- The lock is process-local to the database path; older builds that do not use the lock are not coordinated.
- Recovery marks a command result unknown when the process stopped before its output was persisted. It cannot reconstruct the actual external side effects.
- Startup recovery and single-instance locking have not yet completed CI validation.



### 3.9 Bounded project discovery and ignore rules — implemented, validation pending

Changes:
- `include/syncflow/core/file_service.hpp`, `src/core/file_service.cpp`
  - Added configurable entry-count and depth bounds to `listFiles()`; defaults are 10,000 visited entries and 32 directory levels.
  - Added common generated/dependency exclusions (`.git`, `.syncflow`, build outputs, dependency directories, caches, virtual environments and editor metadata).
  - Reads root `.gitignore` and `.syncflowignore` through descriptor-anchored `readFile()`, supports comments, negation, directory-only rules and simple glob patterns.
  - Honors negation rules without unnecessarily traversing unrelated ignored directories; hard-excludes `.git` and `.syncflow`.
  - Returns a truncation indicator when entry/depth bounds are reached.
- `include/syncflow/ui/main_window.hpp`, `src/ui/main_window.part04.inc`
  - Uses bounded discovery for startup, file open and save refreshes.
  - Reports truncated discovery in the status bar and directs users to `.syncflowignore`.
- `tests/test_core.cpp`
  - Added coverage for default ignore directories, root `.gitignore` negation, `.syncflowignore`, entry limits and depth limits.
- Updated README, architecture and security documentation.

Limitations:
- Ignore files are currently read only from the project root; nested `.gitignore` files and the full Git ignore grammar (escaped comments/spaces, advanced glob semantics) are not implemented.
- Discovery still uses filesystem directory iteration rather than descriptor-anchored traversal; it is not an authorization boundary.
- File contents are not yet bounded by size/binary policy, and discovery is still eager rather than lazy.
- This milestone has not yet completed CI validation.



### 3.10 Bounded file reads and explicit text override — implemented, validation pending

Changes:
- `include/syncflow/core/file_service.hpp`, `src/core/file_service.cpp`
  - Added `FileReadOptions` with a 1 MiB default limit and `allowBinary=false`.
  - Check file size with `fstat` before reading and enforce the limit again while streaming in case the file grows after the initial stat.
  - Reject NUL-containing data by default with an explicit binary-content error.
  - Permit a caller-supplied bounded override; this does not disable the maximum byte limit.
- `include/syncflow/ui/main_window.hpp`, `src/ui/main_window.part04.inc`, `src/ui/main_window.part03.inc`, `src/ui/main_window.part01.inc`
  - When a file is rejected as binary or too large, the status bar offers **Open as text**.
  - The explicit UI override allows binary content and raises the cap to 16 MiB; it remains bounded.
- `tests/test_core.cpp`
  - Added binary rejection, explicit override, file-size rejection and larger bounded-read coverage.
- Updated README, architecture and security documentation.

Limitations:
- Binary detection is a NUL-byte heuristic, not comprehensive file-type detection.
- LLM file tools retain the strict default 1 MiB/non-binary behavior and cannot request the UI override.
- This file-discovery/read batch has not yet completed CI validation.



### 3.11 Editor dirty-state tracking and data-loss guards — implemented, validation pending

Changes:
- `include/syncflow/editor/editor_document.hpp`, `src/editor/editor_document.cpp`
  - Added unique edit-state identities and a saved-state identity.
  - Edit, undo and redo operations restore the correct state identity; undoing back to the saved revision clears dirty state, while divergent edits receive new identities.
  - `markSaved()` records the current state as saved.
- `include/syncflow/ui/main_window.hpp`, `src/ui/main_window.part04.inc`
  - Successful file saves mark the current editor revision saved.
  - Opening another file while dirty now defers navigation and asks for Save/Discard/Cancel.
  - WM close requests while dirty now ask for Save/Discard/Cancel rather than immediately destroying the window.
- `src/ui/main_window.part01.inc`, `src/ui/main_window.part03.inc`
  - Added status-bar Save/Discard/Cancel controls for dirty-document navigation and close prompts.
- `tests/test_core.cpp`
  - Added dirty-state tests for edit, undo to saved state, redo, save, undo after save and divergent edit after undo.
- Updated README, architecture and security documentation.

Limitations:
- Dirty editor contents are not yet journaled or restored after a crash.
- Save As for an untitled document is not implemented; if the user edits before opening a file, the Save action has no target path.
- This UI milestone has not yet completed CI validation.



### 3.12 Project-scoped persistence and legacy migration — implemented, CI-validated

Changes:
- Schema v5 in `src/core/chat_store.cpp`
  - Added a `projects` registry keyed by stable IDs and unique canonical root paths.
  - Added `project_id` to chat groups and chats; agent runs already had a project field and are now assigned during migration.
  - Added project indexes and triggers that reject references to unknown project IDs.
  - Migrated existing v4 records into a default project; first workspace registration safely adopts legacy global chat data into that first project.
- `include/syncflow/core/chat_store.hpp`, `src/core/chat_store.cpp`
  - Added `ensureProject()` and `activeProjectId()`.
  - Project identity is stable for a registered canonical path and stored in SQLite.
  - Group/chat loads and writes, drafts, messages, agent runs, run events and command approvals now verify the active project.
  - Cross-project writes and run/approval lookups are rejected or return no result.
- `src/ui/main_window.part04.inc`
  - Registers the canonical workspace after acquiring the database instance lock and before startup recovery or loading chats.
- `tests/test_core.cpp`
  - Updated migration fixtures through schema v5.
  - Added tests for legacy-data adoption, distinct project IDs, cross-project isolation of chats/drafts/messages/runs/events/approvals and returning to a prior project.
- Updated README, architecture and security documentation.

Limitations:
- The native UI still has no project picker/recent-project workflow; the active project is selected from `SYNCFLOW_WORKSPACE` or the current directory.
- Moving a workspace to a different path creates a new project identity; a project relink workflow is still needed.
- App-wide settings and editor-state storage are not yet fully project-scoped.
- CI build succeeded but the first v5 test run failed because an older test fixture supplied a project ID that did not match its active project. The fixture and expected persisted ID were corrected; rerun is pending.


### 3.13 Native recent-project dropdown and path entry — implemented, dropdown CI-validated

Changes:
- `include/syncflow/core/chat_store.hpp`, `src/core/chat_store.cpp`
  - Added `listProjects()`, returning registered project display names and canonical roots ordered by most recent use.
- `include/syncflow/ui/main_window.hpp`, `src/ui/main_window.part02.inc`, `src/ui/main_window.part03.inc`, `src/ui/main_window.part04.inc`
  - The global bar identifies the active project and opens a recent-project dropdown with project names and canonical paths; Escape closes it.
  - The dropdown includes an absolute project-folder path input so users can open a new existing directory without restarting with `SYNCFLOW_WORKSPACE`.
  - Project switching refuses to proceed while a model request, command approval or file proposal is active.
  - A dirty editor prompts Save/Discard/Cancel before switching.
  - The current chat draft is saved before switching; a failed draft persistence operation now blocks chat navigation, group/chat creation and project switching instead of silently dropping the draft.
  - Project switching restores the previous root/project context if the new project cannot be registered or loaded, and resets the editor and composer only after the new project loads.
  - Recent-use timestamps are monotonic even when multiple projects are opened within the same second, so dropdown ordering remains deterministic.
- `tests/test_core.cpp`
  - Added coverage for project listing, recency ordering and stable identity when returning to a previously opened root.
- Updated README, architecture and security documentation.

Limitations:
- The dropdown lists registered roots but does not yet support scrolling/paging when the registry grows beyond the visible rows.
- New roots can be entered as absolute paths; a graphical directory browser, trust state, project overview and workspace relinking remain outstanding.
- Dropdown UI passed CI in run `53170983806` for `0eaffafe97039ecc6a0c33bbae8fd9a90f483db7`. The subsequent path-input and Escape-focus refinements are newer and have not yet been validated by CI. Interactive X11 behavior has not been manually exercised; no local build was run.


### 3.14 Project-scoped editor crash recovery — implemented, CI-validated

Changes:
- `include/syncflow/core/types.hpp`, `include/syncflow/core/chat_store.hpp`, `src/core/chat_store.cpp`
  - Schema v6 adds `editor_recovery`, scoped to the active project.
  - Added save/load/clear APIs for a recovery record containing the relative file path, unsaved buffer, captured base content, base-existence flag and timestamp.
  - Recovery snapshots are capped at 16 MiB for both buffer and base content.
- `include/syncflow/editor/editor_document.hpp`
  - Exposed stable editor state identity and an explicit dirty mark used when restoring a crash snapshot.
- `include/syncflow/ui/main_window.hpp`, `src/ui/main_window.part01.inc`, `src/ui/main_window.part04.inc`
  - Dirty buffers are debounced for 700 ms before persistence.
  - Startup and project switching restore a snapshot only when the disk file still matches the captured base content.
  - A disk mismatch is retained rather than overwritten; the status bar offers an explicit **Discard recovery** action.
  - Successful save and explicit discard clear the corresponding snapshot. Existing conflicting snapshots are not silently overwritten by edits to another file.
- `tests/test_core.cpp`
  - Updated migration expectations to schema v6.
  - Added editor recovery persistence, project isolation, clear, migration-table and size-limit tests.
  - Added EditorDocument explicit dirty-state coverage.
- Updated README, architecture and security documentation.

Limitations:
- The database keeps one recovery snapshot per project, not multiple files/buffers.
- Recovery is best-effort and only snapshots an existing text file; Save As/untitled recovery and a full recovery history are not implemented.
- The base comparison is exact content comparison, not a cryptographic file hash.
- CI run ID `53171836410` passed Configure, Build and Test for an earlier schema-v6 recovery implementation head. Run `53171926746` passed the explicit conflict/discard UI code. Run `53172002002` passed Configure, Build and Test for commit `8dbbd2f6e2b8d4dbf82a9817df0d34b14d088292`, including the 16 MiB guard and its regression test.
- No local build or manual X11 crash/restart test was run.


### 3.15 Durable multi-proposal review queue — implemented, CI-validated

Changes:
- `include/syncflow/core/types.hpp`, `include/syncflow/core/chat_store.hpp`, `src/core/chat_store.cpp`
  - Schema v7 adds project-scoped `write_proposals` with unique IDs, originating run/chat, file path, proposed content, captured base content, reason, lifecycle status and timestamps.
  - Queue API supports create, resolve and load-pending operations, with active-project ownership checks.
  - Each content payload is capped at 16 MiB and each project may have at most eight pending proposals.
  - Approved proposals interrupted before the applied/failed outcome is persisted become `unknown` during startup recovery.
- `include/syncflow/core/llm_client.hpp`, `src/core/llm_client.cpp`
  - Captures the exact base file content before emitting a proposal.
  - Refuses to propose a write when the base cannot be safely read; new-file proposals record that the target did not exist.
- `include/syncflow/ui/main_window.hpp`, `src/ui/main_window.part01.inc`, `src/ui/main_window.part03.inc`, `src/ui/main_window.part04.inc`
  - Persists proposals before displaying them, supports multiple queued proposals and reloads pending proposals on startup.
  - Approval compares current content with the captured base; changed, unreadable or unsafe targets are rejected as stale.
  - Review card shows target path, reason and before/proposed content previews. Approve/Reject resolves the front proposal and advances to the next.
  - Decisions and applied/rejected/stale/failed outcomes are appended to the originating run timeline.
- `tests/test_core.cpp`
  - Added schema v7 migration/table checks, project isolation, pending queue load, approve/apply/reject transitions, interrupted-approved recovery and content limit tests.
- Updated README, architecture and security documentation.

Limitations:
- Stale detection uses exact base-content comparison, then rechecks target inode/size/timestamps immediately before atomic replacement; new files use no-replace creation. This is not a kernel-level atomic compare-and-swap, so a narrow race remains against non-cooperating external writers between final metadata check and rename. No cryptographic hash is stored.
- The review card previews one line of before/proposed content rather than a complete unified diff.
- The queue is capped at eight pending proposals per project and 16 MiB per content field.
- GitHub Actions run ID `53172637496` passed Configure, Build and Test for the schema-v7 queue API and regression tests. Run ID `53172752708` also passed Configure, Build and Test for the integrated queue UI, stale-base checks, review preview and run-timeline updates. A small follow-up makes empty existing files display distinctly from new files; that last preview refinement is newer than the green run.
- No local build or manual X11 multi-proposal test was run.


### 3.16 Graphical project directory browser — implemented, CI-validated

Changes:
- `src/ui/main_window.part00.inc`, `src/ui/main_window.part01.inc`, `src/ui/main_window.part03.inc`
  - The recent-project dropdown now offers both **Enter path** and **Browse folders**.
  - The in-app browser starts at the current project root and supports Home/Up navigation, folder entry, mouse-wheel scrolling, Open this folder and Cancel.
  - Directory enumeration is bounded to 2,048 entries and skips symlink entries; names are sorted case-insensitively.
  - Selecting a folder passes its path through the existing guarded project-switch flow; FileService canonicalizes and opens the root descriptor.
- Updated README, architecture and security documentation.

Limitations:
- The first CI build failed because the browser referenced nonexistent `theme::Tokens::surface_panel`; this was corrected to `surface_base`, and an unused hit-test local was removed. GitHub Actions run `53173607398` then passed Configure, Build and Test for the corrected browser head. Manual X11 interaction remains unverified.
- Directory enumeration is capped at 2,048 entries; no paging/search or bookmarks are provided.
- Project trust state, workspace relinking and project overview remain outstanding.


### 3.17 Explicit project trust and agent-tool gate — implemented, CI-validated

Changes:
- `src/core/chat_store.cpp`, `include/syncflow/core/chat_store.hpp`
  - Schema v8 adds persisted `projects.trust_state`.
  - Existing project rows migrate as trusted to preserve current workflows.
  - Newly registered project roots are untrusted by default; the legacy default-project adoption path remains trusted.
  - Added active-project trust read/update APIs.
- `include/syncflow/core/llm_client.hpp`, `src/core/llm_client.cpp`
  - LLM requests omit project tool declarations while the active project is untrusted.
  - The worker independently rejects any unexpected function call while untrusted; the gate covers read, proposed-write and command tools.
- `include/syncflow/ui/main_window.hpp`, `src/ui/main_window.part01.inc`, `src/ui/main_window.part02.inc`, `src/ui/main_window.part03.inc`, `src/ui/main_window.part04.inc`
  - Active trust state is loaded on startup/project switch and cached for rendering.
  - Global bar labels untrusted projects; status bar exposes an explicit **Trust project** action.
  - Chat-only model requests remain available before trust; project tools are enabled only after the user trusts the active root.
- `tests/test_core.cpp`
  - Tests legacy/default trust, new project untrusted defaults, explicit trust persistence and project switching.
- Updated README, architecture and security documentation.

Limitations:
- Trust is a binary project-wide decision; there are no granular read-only/write/command permissions or a detailed trust-review dialog.
- The UI exposes Trust and Revoke trust; revocation is blocked while a model request or command/write approval is active.
- Existing projects are migrated as trusted for compatibility; users should review their project roots before enabling agent tools.
- GitHub Actions run ID `53174474436` passed Configure, Build and Test for the schema-v8 trust implementation.
- Manual X11 interaction and runtime attempts to force unexpected tool calls in an untrusted project were not performed.


### 3.18 Workspace relinking for moved projects — implemented, CI-validated

Changes:
- `include/syncflow/core/chat_store.hpp`, `src/core/chat_store.cpp`
  - Added `relinkProject(oldRoot,newRoot)`, preserving the existing project ID and trust state.
  - An empty duplicate destination placeholder may be removed transactionally; populated destinations are rejected rather than merged.
  - Existing project data remains attached to the original project identity.
- `include/syncflow/ui/main_window.hpp`, `src/ui/main_window.part01.inc`, `src/ui/main_window.part03.inc`, `src/ui/main_window.part04.inc`
  - If opening a recent project fails because its root is missing, the status bar offers **Relink project**.
  - The graphical directory browser lets the user select the moved folder and relink the old root.
  - Save/Discard/Cancel protects dirty editor content before relinking.
  - Supports relinking onto the current empty project root and reloading the original project's chats/trust state.
- `tests/test_core.cpp`
  - Tests project ID/trust preservation, empty-destination replacement and rejection of populated destination roots.

Limitations:
- Relinking changes the registry association; it does not move files or merge two populated projects.
- If the destination path is already registered to a populated project, the operation is refused.
- If startup is configured with a missing `SYNCFLOW_WORKSPACE`, launch with the new folder or without that stale override to reach the UI relink flow.
- GitHub Actions run `53175019153` passed Configure, Build and Test for the database relink API and identity/trust tests. Run `53175151164` passed Configure, Build and Test for the integrated UI relink flow.
- No manual X11 relink test was run.


### 3.19 Project overview in recent-project dropdown — implemented, CI-validated

Changes:
- `src/ui/main_window.part03.inc`, `src/ui/main_window.part01.inc`
  - Expanded the recent-project dropdown header with active project root, chat count, discovered project-entry count and agent-tool trust state.
  - Updated menu geometry and click hit regions to match the overview header.
- Updated README and architecture documentation.

Limitations:
- Overview is a compact status summary; it does not yet include storage usage, Git status, task/run counts, project configuration or a dedicated full-page overview.
- GitHub Actions run ID `53175614301` passed Configure, Build and Test for the expanded dropdown layout and hit regions.
- No manual X11 interaction was run.


### 3.20 Project-scoped editor location persistence — implemented, CI-validated

Changes:
- `include/syncflow/core/types.hpp`, `include/syncflow/core/chat_store.hpp`, `src/core/chat_store.cpp`
  - Schema v9 adds `project_editor_state`, keyed by project ID, storing last active relative file, caret offset, scroll line and timestamp.
  - Migrates the most recently updated legacy global `editor_state` location into the default project; when legacy chat data is adopted by the first project, the editor location follows it.
  - Added save/load APIs and project-isolation coverage; relinking preserves editor location with the project identity.
- `include/syncflow/ui/main_window.hpp`, `src/ui/main_window.part01.inc`, `src/ui/main_window.part04.inc`
  - Saves editor location on file open/save, project switch and clean close.
  - Restores the last file/caret/scroll on startup and project switch when no crash-recovery snapshot takes precedence.
  - Reopening uses FileService's bounded, no-symlink read path.
- `tests/test_core.cpp`
  - Tests legacy location migration, adoption into first project, cross-project isolation and relink preservation.
- Updated README, architecture and security documentation.

Limitations:
- One last-opened file/caret/scroll position per project; no multi-tab history, per-file cursor map, folds or live debounce for clean buffers.
- Explicit binary/large-file text override is not yet persisted in the editor-location record; startup restoration uses the normal bounded read policy.
- Dirty-buffer crash recovery remains a separate single-buffer snapshot.
- GitHub Actions run ID `53176739399` passed Configure, Build and Test for schema v9, legacy editor-location migration and project isolation.


### 3.21 Project-specific model and thinking preferences — implemented, CI-validated

Changes:
- `include/syncflow/core/types.hpp`, `include/syncflow/core/chat_store.hpp`, `src/core/chat_store.cpp`
  - Schema v10 adds `project_settings` keyed by project ID.
  - Persists validated model alias and thinking level; supported values match the UI's model and thinking cycles.
  - Project relinking preserves settings; deleting an empty duplicate destination checks that it has no project settings or editor location.
- `include/syncflow/ui/main_window.hpp`, `src/ui/main_window.part03.inc`, `src/ui/main_window.part04.inc`
  - Loads per-project preferences on startup and project switch.
  - Saves immediately when the global bar cycles model or thinking level.
  - Projects without settings start with `hydrogen / medium`.
- `tests/test_core.cpp`
  - Tests project settings isolation, persistence across switching, and preservation through relinking.
- Updated README, architecture and security documentation.

Limitations:
- Preferences are limited to model alias and thinking level; there is no dedicated project settings page or project-specific system prompt/context yet.
- GitHub Actions run ID `53177150392` passed Configure, Build and Test for schema v10 and project settings UI integration.


### 3.22 External file-change protection for normal editor saves — implemented, CI-validated

Changes:
- `src/ui/main_window.part04.inc`
  - Normal editor saves now call `FileService::writeFileIfUnchanged` against the exact disk content captured when the file was opened.
  - An external modification blocks silent overwrite and marks the editor as conflicted.
- `src/ui/main_window.part01.inc`, `src/ui/main_window.part03.inc`
  - Conflict controls offer **Reload**, **Overwrite** and **Later**.
  - Overwrite is a separate explicit user action and uses the path-safe atomic FileService writer.
- Updated README, architecture and security documentation.

Limitations:
- No automatic three-way merge or inline diff is provided; users choose reload or explicit overwrite.
- Manual external-editor conflict interaction has not been tested under X11.
- GitHub Actions run ID `53177674903` passed Configure, Build and Test for the editor conflict UI and save-path changes.


### 3.23 Project overview includes active model preferences — implemented, CI-validated

Changes:
- `src/ui/main_window.part03.inc`
  - The recent-project overview now also shows the active model alias and thinking level alongside chat count, project entries and trust/tool state.
- Updated README and architecture documentation.

- GitHub Actions run ID `53177934411` passed Configure, Build and Test for the dropdown overview update.


## 4. Commits created in this batch

Verified project persistence and recent-project switching commits:
- `a173372c585d175daee7077cef6f5d5043bee655` — project persistence head with passing Configure, Build and Test.
- `52d3448f0f30d6e2cabd464bff7ec1460abee53e` — expose recent registered project roots.
- `a8d2a30a18e1457e25653b399606812a8c853f05` — implement project registry listing.
- `63276e0aac22cb8ff09ecfe3c60c792392ff76b2` — add project switching declarations.
- `d1ac18a643c98441c3ff83351ed702776e94aee1` — implement guarded project switching.
- `f297c461587245bdafc4dd8d331e90921c64a459` — expose project switch affordance.
- `c942e7cc95c592074ecea35b2d375c3deaf69d3f` — wire project label click.
- `7c0b3feb32572e46cbd5ec2077eeab2aa06438fe` — connect Save/Discard/Cancel to project switching.
- `20100fee427882271b6f33abe834ceac1cc0c24a` — test recent project listing and ordering.
- `e9c2e5e74d84ce2b7bcb8e588c1226cde2ed3c51` — update README storage and project switching notes.
- `8d5582632cd719c78cb4292a6c68792fad46d2a6` — update architecture notes.
- `9a40bbb4e05ef32218805a49bd8a1186cdbc6124` — document project switching safety.
- `d0debcd00395d6291d2299e3a8fa93cc38a50574` — render project-switch dirty-state actions.
- `d9d0c80f5226d21302c8a386eb8a813667dde2ec` — preserve prior project state on load failure.
- `16afbab9927c9dc4a1d2a5fdc711482aed8dcd1c` — normalize architecture paragraph breaks.
- `2310a14788cadb03a003dee89f4f83bb3a979f9d` — make draft persistence report failures.
- `fb990b3409cb92cada66b44322640484b3da209b` — block navigation when draft persistence fails.
- `7712c5ab9f2e17de2170a016829fc0cc4119e776` — correct recent-project cycling to visit all roots.
- `e4cfcdc17046e3822a5021128f7dde2850d14a39` — make project recency monotonic within a second (CI passed).
- `045195887c6ec4e163d0b586cb8a5e46e4c48751` — add visible recent-project dropdown.
- `d9d3e994877feffdf3a63e199f4ab332a0e29400` — render and handle project dropdown selection.
- `e6daf6b182fd2176a6ca1edd3bf8850dd42f787a` — remove obsolete cycle declaration.
- `300f8d5a7cad56c021f790364c111c3e9c2642ac` — remove obsolete cycle implementation.
- `f27bf18d9dabc4fdaae84d73474df57e3a66e210` — close the dropdown on unrelated top-bar actions.
- `d099cfea61dd225eefdd04ce27843f926eb93877` — update README for the dropdown.
- `9d9c1e9c668e452a4ef62a93971e15fbbb3e442f` — update architecture documentation.
- `b6eaadd538ddb94a442bcad7e5bb03fcadf64248` — update project-switching security documentation.
- `d71813018150748e72e9dc27d3d171185492cb4c` — add Escape dismissal.
- `0eaffafe97039ecc6a0c33bbae8fd9a90f483db7` — correct project-menu hit testing; dropdown code CI passed.
- `ba2eb64674d3b2262c546d6b308bfd7c57bb990c` — correct architecture status for the visible dropdown.
- `32233e2e69aca255a5025d4bf5c48d8d998ff425` — normalize security document paragraph breaks.
- `a8e973b40ba479e8074b295fd345c823626e8f31` — record recent-project dropdown CI validation in README.
- `9323c60a538f9c30914c079b0671a043bb623210` — add project-root path input.
- `f60fd79712444614188b64ecbf751c64d8f5de7e` — render path entry in the project dropdown.
- `c25ae0ddf33da27386556c70c84bb72ee3af2ce7` — route keyboard/pointer input to the path field.
- `b1ad46db760b98bd51cfd9abe65cca66c9b53188` — wire path entry and safe menu dismissal.
- `97f5f7877bbc8e30a7637c6d3a8e31fb7181e08d` — reset path-entry focus when closing the menu.
- `1b2d212d8c19981f7c15a6766560a45aca3ad742` — close path-entry focus on Escape.
- `e59e214f2d62d269617c10c1d37bec5231da0601` — document path-based project opening in README.
- `4ca6db9a5d0883e497b21aea36246a4b56ffc73f` — document path-based project opening in architecture.
- `062b9b80dfa59c9bad4d1e469f2e74a80aa7372f` — document path-based project opening in security guidance.
- `4baf7456627209dccd2ef3628d323335d9246813` — allow Escape to dismiss the menu while path input is focused.





- `928a186be348b4433c8567672b3ac518dfd290b4` — add typed editor recovery record.
- `4ffa2767eaf7828aec68fabea5e96dd665dcc227` — expose recovery persistence APIs.
- `edcb1c9fc16687c8c590f1e3d5f80feb1e365ba2` — add schema v6 editor recovery storage.
- `fc94b9ee0980e41c5258ded25a8da3b35be898a5` — expose editor revision identity and dirty marking.
- `b97c171eb4616510901f4cff7205d2cfbb01e080` — add UI recovery debounce state.
- `5be52219af0d14d6b0505d74c93dc7c70aad7643` — restore recovery snapshot when disk base matches.
- `3665f8b36cf8e9b21eeefd99f2dc0e243b7f311f` — debounce and persist dirty editor buffers.
- `f49e0e8fd1061b288f17e67b1cdea3c592055b9b` — maintain base content on open/save.
- `283b2a7fe37340fde2be2df6029a8a91cc9327bd` — restore editor recovery across project switching.
- `bd8a6f89fa49e56d2d5f64b29c258d26e25e7d79` — clear recovery on explicit discard.
- `95d169be17f4b7bbf6c702b2f510df24f794aecf` — track recovery path identity.
- `70398533f9c0204418e1fca49f772e34b4c66244` — protect stale snapshots from overwrite.
- `61eacf6d328ef5855123d9885a3a245329f7a9a9` — remove redundant retry branch.
- `67315007b569361190b0ae9cbdc7daa7e600330b` — preserve snapshots across unrelated file operations.
- `d77a051c39a7ec6a14f9556acdcb1327f5f45c7f` — clear in-memory recovery identity after discard.
- `41ff572e55d222038e40c9c4b5cfe23f13cb1391` — preserve unrelated snapshots on save/close.
- `0efe0cc38821b14ff7248651d6ee0bb9c150331a` — test restored dirty-state marking.
- `261a21fd8b9956d6df3e2eb321b909bd7eb015bd` — track recovery conflicts.
- `28fa50b73d02621c97fef23490883dde3388b945` — show conflict discard action.
- `8b3e4d2bcbf4527433a08a862a0cc1ee0abd7954` — wire explicit stale recovery discard.
- `b532aff9fb16aa11776d26cf522f36bd83a920cd` — resume crash protection after conflict discard.
- `3391f0678ccb84c79bc4d85409d8ae4ac4cd2e25` — require explicit resolution before overwriting conflicts.
- `f660f6d9c07cf3980239192edaf792847d5f21cd` — cap recovery snapshots at 16 MiB.
- `8dbbd2f6e2b8d4dbf82a9817df0d34b14d088292` — test the 16 MiB recovery limit.
- `8b37039814fec13ecb33860eaf6d54f6cad9d43b` — document editor recovery storage.
- `ddf763db50de4d8439080791f9f188524b77af72` — update the roadmap handout for schema v6 recovery.
- `d81ad92ec40141b2594a4450917ba929ce254015` — refresh next-chat prompt and validation state.
- `0bb2bcafc53370f89a30294acd7034f242553153` — record schema v6 recovery CI success in README.



- `25318dde3edaec084f59ba1b44fe58e0bbe4a70b` — add durable write proposal record type.
- `70ad52a1308b6489998d92552c390a66ccc244ec` — expose project-scoped proposal queue APIs.
- `790132e0897d7e73513a6b86b05579166d639478` — capture whether proposed target existed.
- `8a1fba2548a5becfc5ed043d735ce8542bffdd15` — capture and validate base file revision.
- `2a3aa969f362a2e006febe852aabf744cc22bb84` — add schema v7 durable proposal queue.
- `43a186bd4f2eed74a1a2756b084bdab239694180` — mark interrupted approved proposals unknown.
- `eda6df9827e62f066250f31b90627b8f397c9e1e` — add pending proposal queue to MainWindow.
- `608dea80cb691a5749d6b62db2b1b4630f626007` — implement approval queue and stale-base checks.
- `51755523943defe57dd02819d562e122c4e15d65` — persist and enqueue LLM proposals.
- `14ef2b00cc9c467059c1befb9a1981f9fc281fb7` — restore pending proposals at startup.
- `816a7f3bce1ce9bffe2a24b9ef6cec5cb0f5155a` — bound proposal size and queue depth.
- `c27f0522fb4578386a482988f6a38314ce651f7e` — preserve queued proposal when failed-write status persistence fails.
- `2370e2e60e0cb0b51f6bae254fef4f1a91619999` — test schema v7 queue and project isolation.
- `3e06fc02c5df9d049df5546e1807494133a394c1` — test interrupted approved proposal recovery.
- `6f71ce2b07c1b165c136fb0771d36cdce7f4fca3` — add write proposal preview card.
- `d8d8573840a1cfcb9b2150f0fdfc1508e085c69a` — render proposal review preview.
- `2a4c08088cb404f731ae7b253bcd336ec21c49f5` — record proposal decisions and outcomes in run timelines.
- `f19a0292bebb93b4cb3fbfa91a07558a7946684c` — track whether proposal base existed.
- `563074a54b9b8c69c0c7b9328b96b6cf19ba612d` — preserve base-existence state in proposal UI.
- `ba429c7bdc19d249306fdb4c0700f795114427b1` — distinguish empty existing files from new files in preview.
- `2f9d4ee08aea16c61a1387ed8650f213c105b89d` — record successful proposal queue CI validation in README.
- `bb21b3654946b748853cb895614e320e46d44779` — expose compare-before-write file service API.
- `28449ce1207dc4a077109d14bbad04e58774b91a` — implement descriptor-anchored compare-before-write.
- `532815ad4ca6724f9760370c839749ec544acf88` — apply proposals through compare-before-write.
- `219b3e97af14444999ebd18995ec653a9161b65a` — test existing/new target compare-before-write behavior.
- `db5437c0bcf6dbf643182e61fb6ce73d56eca36d` — document compare-before-write architecture.
- `cd9ba03d2bc1e17a8667b7219a4cb3eb3a4a1dce` — document residual external-writer race.
- `fe0617f5a5a166e39254ceb5015f08d4d9175942` — record latest proposal preview and CAS validation state.
- `c7740651b6fd2beb6e60405d0bbc21650ca1553c` — update handout with compare-before-write hardening.
- `751be14d5ea1a1d27c0aef2482b29aec3e589cda` — record successful compare-before-write CI validation.

- `c5d3ba3fe8a1ad3e54d3cda6f81bf1cd175cd794` — expose project trust state APIs.
- `3c80fd9e55323a5a86c78a46dc6550ca35ff76c8` — add schema v8 project trust state and default new roots to untrusted.
- `649447f25840cca65adea732920397b5819a7b45` — add trust gate to LLM tool execution API.
- `f2bb56b76aae832752235a779c797f6cf8d18c51` — pass project trust state to LLM and disable tools for untrusted roots.
- `27ccaaab304570ba283d98ffdd8ee952b1a413a8` — wrap all tool dispatch in the explicit trust gate.
- `6834f2cfbd9af051f1607dca01f7c9c7a33f44e6` — cache active project trust state.
- `b564401594859a2c0b7cb3d544e262b6d5659499` — display untrusted project state in global bar.
- `8d2d99ef208cba964b695511b56f493d55cacdae` — use supported accent token for trust indicator.
- `109a7ecf910df4171f47ea8ac924681c223f4d5b` — show explicit Trust project action.
- `6346a18bb64107efd464d2b3d9755cfef8879773` — wire trust confirmation action.
- `2b45ded0a6cfd0e015505602792c689e98b8ebf1` — load/cache trust before project use and LLM requests.
- `2df1e3fd0b2ca3316b0e50e61da4c41f7a6beeb0` — use cached trust decision without redundant DB reads.
- `2399df5a98485d580cee1b3d094bd4870aff4ca5` — explain untrusted tool restrictions on startup/switch.
- `406a1de9ca0e03a5826f2c8a76c6fcb72f5f79c6` — show cached trust state after startup and switch.
- `f05a7a04edd2fd3212c6dad6bdfb53df7922f38d` — restore cached trust state on project switch rollback.
- `a04cb457af62bd9d5c9613e03755f62dda456c54` — test schema v8 trust defaults and persistence.
- `041ddc6caf77d14233b06573363e0c19e10be7de` — document schema v8 trust gating.
- `d1e59bf9d537a684ed3fedb553c6d9b772289c2e` — document explicit trust requirement in security guide.
- `26287dd407aa19e15771468d28bdb1009085530d` — document trust gate in README.
- `acbd9313562465344f37afd84aa11ce587a7244b` — record trust gate CI success.

- `4dd522ab059b89613f1cb888a72fd29a6edf6f0b` — add bounded non-symlink directory enumeration.
- `d332d88175fbe5b13946fff18f85849b3e3801a3` — render project directory browser.
- `67e8fa3f5c87c2eff371719d161f75105c3344c5` — use supported neutral error color in browser.
- `e1ec04456540a5750a47a2c20782ed0a374b3220` — render directory browser overlay.
- `f8565cf59a3d2cbd604f3edb3482e2955a08c84c` — add wheel scrolling.
- `c1e40ca66e96102745e668b6b8836dd00625e022` — wire folder navigation and selection.
- `2ce4d6ef141b7f5f1ea56d7a3ccec646ffd47c22` — close browser mode on global project actions.
- `68c951e222b9087ffa09f6ad474625a70a7c0bd1` — add Escape return to project menu.
- `b3a7ec103589928ea6d9403c8132cda34219a6db` — align dropdown click regions with rendered rows.
- `5b9d33b2597dd7a73f95d53f828059f8e7bd0ad0` — include character classification for directory sorting.
- `fbdc2d548b830ae1c895913750f393b9503c51e7` — document directory browser in README.
- `6641983614747e35a96173612eadc0d80c29532c` — document native directory browser architecture.
- `bb68ef04993960f85ccb84514111b0c05fd78216` — document symlink-safe directory browsing.
- `6c9a005d97e9d10887cfe1334156fa9ce5744632` — use supported surface token in directory browser.
- `25b798313fd7ffb9be8e52cd9eb3e8d3133b39aa` — remove unused browser hit-test variable.
- `905a2ec36a966a120023ed8420a700538a9d4e66` — report directory browser truncation at 2,048 entries.
- `5b3d6c9f4264f6148bf891f4e2fcd2865b753b2f` — record directory browser CI success in README.




- `d2d26b2daa71b0bf642eed09cb3116c0cc0faa2b` — document schema v7 proposal storage.
- `62c9d92de11148c277a4b0030dc6d326ec52c330` — document proposal stale-base validation.
- `1d1bc0a1b80863316cc899142896de5db4b3c17e` — document proposal queue security policy.


- `7b4a872bbf77b22a1ecdc1f2dc0b35e7053c6cd9` — add project trust/revocation control to recent-project menu.
- `205f969d29b2e3034d33c82e30b9d11219fea009` — wire project menu trust and revocation actions.
- `403ae2775447c6c0437527fc06960b3417f85cce` — document trust revocation in README.
- `f5a575372ceda7a4461221ff382f5acf685dd9a2` — document trust revocation architecture.
- `d1312634ec9e92ac3830ff284971d3f8fe2d0b68` — document trust revocation security.
- `4a4ab76fa58e25ce5a9841efb28840abef057513` — record trust/revocation CI success.


- `2c62978ef70410530c000d58bc776c12e89a6a3e` — add current project overview to recent-project dropdown.
- `f70a91e8f163137e4e4b6abcbd5aa90ce8f7415e` — align dropdown hit regions with overview header.
- `a637453efad867ff526842f8d7362d0a666650cc` — document project overview in README.
- `98fe03deeead2a860c3bfeba0d3f15b5cb143aea` — document active project overview architecture.


- `0562b872458ff4b19e32e8f44f9d9e0cd40e286b` — add project editor state record.
- `3e50ad57f4dea43659f8fefc640ab3e948052988` — expose editor state persistence APIs.
- `b3df8bb386dec08e9cde85d824d333b6059c16bc` — create project-scoped editor state and migrate legacy location.
- `6ea88d35c04dc67f992375178cf038aec4e41e50` — declare MainWindow editor-state persistence.
- `1be4edffbf25e970b00c26e1070c6a1e6e69781f` — persist editor path/caret/scroll on save and navigation.
- `d594daba92ec7a58a51a85260ed2c3f7a414f47f` — persist editor state on switch and close.
- `d67805ace685afdce7611ae67c54f9abd82b7b99` — persist editor state after discard-close.
- `d56eacfa8848bdf97e597fcd7b4822228a825e66` — restore project editor location on workspace switch.
- `4357ba44e6e7fb1d49d8002793f6897e2b107fae` — test v9 editor-state isolation and legacy migration.
- `cbdf5d80bf3a4fd7319f2ecb6f7cf2b1272121c0` — handle legacy editor-state table detection errors.
- `75c0f47a4a4d5d651df434b9647feae55b156d3e` — record schema v9 editor state CI success.


- `0562b872458ff4b19e32e8f44f9d9e0cd40e286b` — add project editor state record.
- `3e50ad57f4dea43659f8fefc640ab3e948052988` — expose project editor state persistence APIs.
- `b3df8bb386dec08e9cde85d824d333b6059c16bc` — create project editor state and migrate legacy location.
- `6ea88d35c04dc67f992375178cf038aec4e41e50` — declare MainWindow editor-state persistence.
- `1be4edffbf25e970b00c26e1070c6a1e6e69781f` — persist editor path/caret/scroll on save/navigation.
- `d594daba92ec7a58a51a85260ed2c3f7a414f47f` — persist editor state on switch and close.
- `d67805ace685afdce7611ae67c54f9abd82b7b99` — persist editor state after discard-close.
- `d56eacfa8848bdf97e597fcd7b4822228a825e66` — restore editor location on project switch.
- `4357ba44e6e7fb1d49d8002793f6897e2b107fae` — test v9 editor-state isolation and legacy migration.
- `cbdf5d80bf3a4fd7319f2ecb6f7cf2b1272121c0` — handle legacy editor-state schema detection errors.
- `fa2f76bb3c18155251208dd709bcc00985dbe1dd` — add project settings record.
- `375f2a54f688165c9ff670fe782624b33a3bb02b` — expose project settings persistence API.
- `7a61cc8356e9ff06658697ceaba798c858662f42` — add schema v10 project settings table and API.
- `8121dd4829e1bfa1af984240aa661700bc209bb8` — include settings validation set.
- `e33f79f77cf96bcacb4a368b7429fa129554243a` — test project-specific model/thinking settings.
- `d786084f384fb05afbc3aefa93e19295b378115c` — declare MainWindow project settings persistence helper.
- `1e8efe82c1ad0efdfc730772685727494731e91e` — load and save project model preferences.
- `f4fa30cd66084776c61dbd98bef21f3375827b37` — persist global-bar model/thinking changes.
- `d33a9e5e9f262938794834e44e6c1d5516c737c0` — include project settings/editor state in empty destination relink checks.
- `41fe854afcbe0d11650a237fb90a0ac38e1cf0dc` — document schema v10 project settings in README.
- `480bbc0f97453d931a1ae1a29fd2e61c3a717171` — document schema v10 project settings architecture.
- `c89f4c9c17d91b5e74a8adf7076eb1122840e805` — document project settings security constraints.


- `95b2049311a06ca7f4b84a933225a1a164c0a658` — add external editor conflict state.
- `0557d4a9e81eb65ab2d2e4a5b48f473c6d5e2308` — prevent normal editor saves from overwriting external changes.
- `26c81747e7d0fc4fffc9257c65babb6a97a812dd` — track disk base content on file/project open.
- `d3a72f7255087c06799278306feffc20c37ef426` — render Reload/Overwrite/Later conflict controls.
- `c93a68e32661d0ee76bccb1828badbf5d181e33d` — wire explicit editor conflict resolution actions.
- `11bf4603f6b6615494c47f41186245d533bcf44b` — document editor conflict protection in README.
- `58d2f27ce6d0864bd97083228cc61dfa3298b677` — document editor conflict handling architecture.
- `53a728e3b92f60760fd9c63121b6a3a41cbddcc4` — document external-change overwrite protection security.


- `299988c33b12f729bd08e51ce18bd8d63dab3611` — include model/thinking preferences in project overview.
- `9225aad9bdcf86ec7f5c714c4e39695f21bb452e` — document model preferences in README project overview.
- `5c7a4ea8e12af4c3ba83840a82c37a99dd000470` — document model preferences in architecture project overview.


- `a0665817f7fd85ca4bc6b0a7e5509fbef4046ff7` — allow default destination preferences but protect custom settings during relink.
- `9716acb8959d3961d58adab3f82ba38b6f5ab91e` — test relinking onto default preferences and rejecting custom destination settings.
- `4143fc2c62c260fccd59ccd395c96f97ecce10c5` — clarify default preferences in architecture relink rules.
- `539de970f9ae4eb848a38a39828bce40c37ce0a7` — document custom destination preference protection.
- `2158f1fd7fbcb8dee590445c66bdfc66f235dc8a` — record expanded project overview CI success.


- `57c30ae76b45d05b7d26fcc85e050f3bea70534c` — default LlmClient project tools to disabled unless explicitly enabled.
- `0498c30103cedcb51a062b64214938bd8b1be359` — document fail-closed LLM tool API default.


- `9891146aa3da3ad8c8aa048ed912b766414fcbd9` — record refined relink destination validation CI result.
- `1b3aa13c47668622106872e979e53297481462a6` — record fail-closed LLM project-tool API CI validation.

## 5. Validation state

**Verified by CI:** schema v5-v8 migrations; project isolation; bounded file discovery/read; editor dirty-state and crash recovery; durable write proposals; stale-base compare-before-write; graphical directory browser; project trust defaults and LLM tool gating; database and UI project relinking Build/Test.

- GitHub Actions run `53173099445` passed Configure, Build and Test for descriptor-anchored compare-before-write and existing/new-file stale-write regression tests.
- GitHub Actions run `53173607398` passed Configure, Build and Test for the graphical project directory browser.
- GitHub Actions run `53174474436` passed Configure, Build and Test for schema v8 trust defaults, explicit trust persistence and LLM tool gating.
- GitHub Actions run `53175019153` passed Configure, Build and Test for project relinking, stable identity/trust preservation, empty-destination cleanup and populated-destination rejection.
- GitHub Actions run `53175151164` passed Configure, Build and Test for the integrated UI relink flow.
- Earlier failures were corrected: run `53173470210` exposed an unavailable `surface_panel` token; the browser was changed to `surface_base`, then run `53173607398` passed.
- No local build/test or manual X11 interaction/crash-restart/relink validation was performed.

## 6. Remaining roadmap — completed items removed

### Phase 0 — correctness, security and data integrity

1. **Complete command approval broker (BUG-001, partial)**
   - Add risk-based deny/step-up policy decisions and project-scoped remembered approvals that build on the advisory classifier.
   - Add crash-safe result persistence, active process cancellation and artifact records to the run timeline.
   - Scope remembered approvals by project and policy.
   - Add dedicated tests for allow, deny, stale IDs, cancellation, multiple tool calls, and no-execution-before-approval.
   - Record exact tool invocation, working directory, sandbox profile, mount/network policy and outcome.
2. **Complete race-resistant FileService verification (BUG-003, partial)**
   - Add race-oriented stress tests for symlink and parent replacement.
   - Validate openat2 and fallback behavior.
   - Define ACL/xattr/ownership and read-only-file behavior.
3. **Database migrations and failure coverage (BUG-005, partial)**
   - Add a full historical-v1 database fixture and verify the v1-to-v2 migration preserves existing chat data.
   - Test rollback for group, draft and all child-row failure paths.
   - Add backup/restore and interrupted-upgrade recovery after the migration model stabilizes.
4. **Project-scoped persistence (BUG-006, partial)**
   - Stable project IDs/registry, legacy chat migration, and isolation for groups, chats, drafts, messages, runs, timelines and command approvals are implemented.
   - Recent-project dropdown, absolute path entry and graphical directory browser are implemented; project trust state, workspace relinking and overview remain outstanding.
   - Scope app settings, editor state, tasks and context to project identity.
5. **Unsaved editor protection (BUG-007, partial)**
   - Dirty state, Save/Discard/Cancel guards, debounced project-scoped crash snapshots and base-content conflict protection are implemented.
   - One recovery snapshot per project is supported; multi-buffer recovery, Save As for untitled documents and manual runtime crash/restart validation remain.
6. **Durable multi-proposal review queue (BUG-008, partial)**
   - Project-scoped durable proposal IDs, originating run/chat identity, multiple pending proposals and restart recovery are implemented.
   - Exact base-content stale checks, inode/metadata revalidation before atomic replacement, no-replace new-file creation and before/proposed preview are implemented.
   - Cryptographic base hashes, kernel-level atomic compare-and-swap, full unified diff/conflict UI and manual multi-proposal runtime validation remain.
7. **Safe process launch (VERIFY-003, partial)**
   - Add multithreaded stress tests for process launch/cancellation while other threads allocate and use SQLite.
   - Verify resource-limit, process-group, timeout and output-capture behavior on supported kernels.
8. **Command cancellation and run lifecycle**
   - User-facing cancellation of active command processes.
   - Propagate cancellation to process groups and Incus.
   - Queued/running/cancelled/failed/completed states.
9. **Bounded file reads and discovery (VERIFY-007 / BUG-020, partial)**
   - Nested `.gitignore` support and full Git ignore semantics.
   - Lazy tree loading; entry/depth bounds, root ignore rules, 1 MiB default read cap and 16 MiB explicit text override are implemented.

**Phase 0 exit criteria remain unmet.** The command gate and descriptor-anchored file operations are significant partial implementations, but project ownership, editor protection, proposal review, process safety, policy completeness and validation remain open.

### Phase 1 — main UI and project experience

1. Recent-project dropdown, graphical folder browser, trust/revocation, workspace relinking and compact project overview are implemented; finish project-specific system prompts, app preferences, task/context and multi-file editor state.
2. Navigation rail and redesigned top/status bars.
3. Recursive split-tree layout with persistence.
4. Functional editor/module pane controls.
5. Implement a real module manager or remove the dead global Modules control.
6. Chat/task rename, archive, delete, search, reorder and auto-title.
7. Full chat scrolling, bottom-follow, unread/latest affordance and message expansion.
8. Reliable drafts and failed-run retry.
9. Clear project trust and sandbox status.

### Phase 2 — agent run and review workflow

1. ~~Durable run records and append-only event timeline.~~ Basic durable run/event persistence is implemented and connected to the native UI; execution output and artifact coverage remains under item 8.
2. Tool request/approval queue integrated with the Phase 0 broker.
3. Per-run budgets, timeouts and cancellation.
4. Diff-based write proposals.
5. Change sets with file-level review and conflict detection.
6. Agent profiles and permission presets.
7. Read-only, build/test and disposable sandbox profiles.
8. ~~Command exit status, timeout state and bounded stdout/stderr capture.~~ Basic command outcomes are persisted; artifact capture and crash-safe worker-side result recording remain outstanding.

### Phase 3 — provider platform and context engine

1. Provider-neutral interface and Gemini adapter refactor.
2. OpenAI-compatible and Anthropic adapters.
3. Model catalog and capability-aware selection.
4. Streaming, usage, retry and cancellation handling.
5. Credential storage integration.
6. Context inspector, project summaries and token budgeting.
7. Run snapshots and reproducible context manifests.

### Phase 4 — editor and code intelligence

1. Clipboard, find/replace, go-to-line, multi-cursor, indentation and line operations.
2. Dirty state and basic crash recovery are implemented; add multi-buffer recovery and external-change detection.
3. Large-file performance and cached rendering.
4. Tree-sitter incremental parsing.
5. LSP integration and diagnostics.
6. Formatter/linter support.
7. Project-wide code map and source-linked graph.

### Phase 5 — sandbox maturity and Git integration

1. Incus image/profile management and mount verification.
2. Resource controls and network policy.
3. Disposable workspaces and snapshots.
4. Git broker and isolated worktrees.
5. Remote allowlists and credential handling.
6. Sandbox preflight and security report.
7. Backend conformance tests.

### Phase 6 — modules, integrations and release quality

1. Versioned module manifest and permission system.
2. Built-in module SDK and documentation.
3. Import/export and compatibility validation.
4. Accessibility and RTL/localization pass.
5. Debian/Ubuntu packaging and upgrade path.
6. Crash recovery, diagnostics export and backup/restore.
7. Runtime tests under X11 and planned Wayland architecture evaluation.

## 7. Other unresolved bugs and UX work

- BUG-009: left editor-pane Module control has an incorrect Save hit target.
- BUG-010: global Modules button is effectively a no-op.
- BUG-011: Find and Go to Line are placeholders.
- BUG-012: chat history lacks correct scroll/bottom-follow behavior.
- BUG-013: message content is truncated without expansion.
- BUG-014: no streaming assistant response.
- BUG-015: editor clipboard shortcuts are missing.
- BUG-016: visible recent-project dropdown, path entry and graphical folder browser are implemented; project trust state, overview and workspace relinking remain outstanding.
- BUG-017: workspace layout and key preferences are not persisted.
- BUG-018: chat/group lifecycle operations are incomplete.
- BUG-019: failed LLM worker startup can leave a saved user message without retry state.
- VERIFY-001/002: Incus preflight, mount identity, remote timeout/cancellation semantics.
- VERIFY-004/005/006: cgroup limits, minimal system mounts, command cancellation.
- VERIFY-008: small-window/HiDPI responsive layout verification.

## 8. Required next engineering sequence

1. Inspect live `main`, latest commits, changed source, docs, tests and CI before editing.
2. Treat the full CMake build and CTest suite as consolidated validation; run focused checks when practical, but do not block safe implementation on unavailable CI.
3. Finish the visible project picker, native directory selection and workspace relinking; keep project switching guarded by draft and editor state.
4. Add a complete historical-v1 database fixture and continue migration rollback/recovery coverage.
5. Complete the durable multi-proposal review queue and risk-based approval policy.
6. Add race-stress tests for FileService and process launch/cancellation; validate Incus cancellation and artifact persistence.
7. Continue Phases 1–6 in dependency order; prioritize architecture, security and data integrity over visual polish.
8. Update README, `docs/ARCHITECTURE.md` and `docs/SECURITY.md` in place.
9. At every substantial milestone, update this handout under the exact same filename, remove completed roadmap items, record commits and validation evidence, and add a new subsequent-chat automation prompt.

## 9. Working rules and constraints

- Live GitHub `main` is authoritative; inspect current branch/head/source/docs/tests before edits.
- Work directly on `main`; no feature branches or PRs unless explicitly requested.
- Never invent test results or claim unverified work is complete.
- Follow **Understand → Hypothesize → Verify → Fix → Regression-test**.
- Preserve native C++17/Xlive/X11/Cairo/PangoCairo architecture.
- Keep controls functional; no dead UI controls.
- No invisible agent actions, silent file replacement, silent data loss, project ambiguity or unbounded background work.
- Ask before consequential, ambiguous or difficult-to-reverse trade-offs.
- **Implementation-first execution preference:** do not let unavailable runners, missing test infrastructure, or the inability to execute the full test suite interrupt roadmap progress. Use engineering judgment and the strongest evidence available to implement the code, add/update focused tests, and continue through the roadmap. The user explicitly accepts that the complete implementation can be tested as a consolidated effort later. Make reasonable, well-grounded decisions where details are underspecified; do not repeatedly pause for confirmation on routine implementation choices. Clearly mark assumptions and unverified behavior, and never represent an unrun test or unobserved CI result as passing. If a serious correctness or security concern makes continued implementation unsafe, address it directly rather than hiding or deferring it.
- Reuse/overwrite diagnostic filenames rather than creating incremental suffixes.
- Update canonical documentation in place; avoid changelogs and session logs.

## 10. Next Chat Automation Prompt

### Mandatory handout-first prompt-creation automation

**Ready-to-copy prompt for the next chat:**

> Continue implementing SyncFlow from the live GitHub repository. First read `SyncFlow_Roadmap_Continuation_Handout.md` from the root of `main`. Then inspect the live branch/head, recent commits, README, architecture/security documentation, relevant source and tests, and the latest GitHub Actions state. Treat live `main` as authoritative.
>
> Repository: `https://github.com/siavashdalir/syncflow`  
> Branch: `main`  
> Last handout head: `de175976b508ea3817a796646ad69b7c97aa3112`
>
> Continue implementation-first until the full roadmap is implemented. Do not stop at planning, and do not let unavailable CI or test infrastructure block safe progress. Use engineering judgment for routine decisions, add focused regression tests, inspect failure paths and security implications, and never claim an unrun test or unobserved CI result passed. Work directly on `main`; do not create branches or PRs unless explicitly requested.
>
> Current focus:
> 1. Confirm the CI result for the recent-project dropdown head `d71813018150748e72e9dc27d3d171185492cb4c`. Run `53170698907` passed the monotonic recency fix, and run `53170983806` passed the dropdown/Escape code head. Next, validate the absolute-path input and implement a graphical directory browser, workspace relinking and project trust/overview.
> 2. Finish the project experience: validate the dropdown's absolute-path input, add a graphical directory browser, project trust state and overview, and implement safe workspace relinking. Preserve Save/Discard/Cancel editor protection and durable draft-save failure handling.
> 3. Continue remaining Phase 0 work: historical-v1 migration fixture and rollback coverage; atomic stale-write compare-and-swap/full diff; complete command risk policy; FileService race stress tests; process launch/cancellation stress tests; Incus remote cancellation and artifact persistence. Extend editor recovery beyond one buffer per project and add external-change detection.
> 4. Continue Phases 1–6 in dependency order, including provider adapters, context engine, editor intelligence, sandbox/Git broker, module permissions, accessibility/localization, packaging and release validation.
>
> At every substantial milestone, update README, `docs/ARCHITECTURE.md` and `docs/SECURITY.md` in place where relevant; commit coherent changes directly to `main`; update this same root handout, removing only completed roadmap items; record exact commit IDs and validation evidence; and rewrite this embedded next-chat prompt for the following chat. Never create a parallel handout, changelog or session log.
>
> Preserve the native C++17/X11/Cairo/PangoCairo/Xlive architecture. The central product model is that chats, agents, tasks, files, tools, executions, approvals, changes and history belong to a project. Avoid silent data loss, unbounded background work, dead controls and speculative security shortcuts.

This handout is the single continuity source. Every next chat must read it first, inspect the live repository, continue implementation, update this exact file in place, and prepare the following chat's prompt. The user's implementation-first directive remains permanent: use best judgment, do not repeatedly ask for routine decisions, do not block on unavailable CI, and never fabricate validation.
