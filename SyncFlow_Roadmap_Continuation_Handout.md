# SyncFlow Roadmap Continuation Handout

**Prepared:** 2027-01-01  
**Repository:** https://github.com/siavashdalir/syncflow  
**Branch:** `main`  
**Latest repository head inspected:** `3ab8e7c1951fbb71eb9e9d34b2d13eb02b249d9b`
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
- The schema-v5 project registry, legacy-data adoption and cross-project persistence isolation passed GitHub Actions run #? / ID `53170111663` for commit `a173372c585d175daee7077cef6f5d5043bee655`. The run's Configure, Build and Test steps all completed successfully.
- The subsequent native recent-project switching, draft-save guard and documentation updates are being validated by GitHub Actions run ID `53170548155`; it was in progress at this handoff update.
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


### 3.13 Native recent-project switching and draft-safe navigation — implemented, CI pending

Changes:
- `include/syncflow/core/chat_store.hpp`, `src/core/chat_store.cpp`
  - Added `listProjects()`, returning registered project display names and canonical roots ordered by most recent use.
- `include/syncflow/ui/main_window.hpp`, `src/ui/main_window.part02.inc`, `src/ui/main_window.part03.inc`, `src/ui/main_window.part04.inc`
  - The global bar now identifies the active project and clicking the project label cycles through registered roots.
  - Project switching refuses to proceed while a model request, command approval or file proposal is active.
  - A dirty editor prompts Save/Discard/Cancel before switching.
  - The current chat draft is saved before switching; a failed draft persistence operation now blocks chat navigation, group/chat creation and project switching instead of silently dropping the draft.
  - Project switching restores the previous root/project context if the new project cannot be registered or loaded, and resets the editor and composer only after the new project loads.
  - The cycle selects the least-recently-used other project so repeated clicks visit all registered projects rather than oscillating between the two most recently used roots.
- `tests/test_core.cpp`
  - Added coverage for project listing, recency ordering and stable identity when returning to a previously opened root.
- Updated README, architecture and security documentation.

Limitations:
- This is a compact cycle-through-recent-roots control, not yet a visible dropdown/list or native directory picker.
- New roots are still opened through `SYNCFLOW_WORKSPACE`; explicit project open/reopen UI, trust state, project overview and workspace relinking remain outstanding.
- UI interaction and the current code head are awaiting the latest CI run; no local build was run.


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

## 5. Validation state

**Project persistence is CI-validated; the recent-project UI batch is pending validation.**

- GitHub Actions run ID `53170111663` passed Configure, Build and Test for `a173372c585d175daee7077cef6f5d5043bee655`. This validates schema v5 project registration, legacy-data adoption, cross-project isolation, startup recovery, bounded file discovery/reads, editor dirty-state tracking and the preceding security work.
- GitHub Actions run ID `53170548155` was in progress for `7712c5ab9f2e17de2170a016829fc0cc4119e776` when this handout was updated. It includes the recent-project registry API, UI switch path, dirty-editor prompt, draft-save failure guards and new recency-order tests.
- No local build/test was run.
- Do not mark 3.13 validated until the run completes successfully and its Configure, Build and Test steps are all green.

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
   - Native project picker/recent projects and workspace relinking.
   - Scope app settings, editor state, tasks and context to project identity.
5. **Unsaved editor protection (BUG-007, partial)**
   - Dirty state and saved revision tracking plus Save/Discard/Cancel guards on file open and window close are implemented.
   - Save As for untitled documents.
   - Crash recovery and restore tests.
6. **Durable multi-proposal review queue (BUG-008)**
   - Unique proposal IDs and originating run identity.
   - Base file revision/hash and stale approval checks.
   - Diff preview, conflicts, multiple pending proposals.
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

1. Recent-project cycling is implemented; finish a visible project picker, native folder open/reopen, trust state and project overview.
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
2. Dirty state, recovery and external-change detection.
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
- BUG-016: recent-project cycling is implemented; no visible project list/dropdown, native folder picker, trust state or workspace relinking yet.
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

This is a permanent part of the continuing automation system:

- Every new chat must begin by reading the latest `SyncFlow_Roadmap_Continuation_Handout.md` from the root of the live GitHub repository on `main`.
- The handout is the first continuity source, but the live repository remains authoritative. After reading it, inspect the current branch and head, recent commits, relevant source, tests, canonical documentation and CI state before changing code.
- At every substantial milestone, update this same root-level handout in place. Remove roadmap items only when implementation is complete. Keep implementation status distinct from verification status and record exact evidence.
- Rewrite the embedded **Next Chat Automation Prompt** at every milestone. It must explicitly instruct the next chat to read the repository handout first, inspect live `main`, continue implementation-first until the entire roadmap is implemented, update this same handout, and prepare the prompt for the following chat.
- Preserve the user's execution directive as a permanent rule: use engineering judgment and reasonable assumptions; do not repeatedly ask about routine decisions; do not let unavailable CI or test infrastructure stop implementation; add focused tests and inspect for obvious defects; defer comprehensive testing to a consolidated effort when appropriate; never fabricate validation; commit coherent changes directly to `main`.
- Do not create a differently named handout, parallel session log or separate prompt document. This handout and its embedded prompt are the single continuity source.

Continue implementing the SyncFlow roadmap using this handout and the live GitHub repository as the source of truth.

Repository: `https://github.com/siavashdalir/syncflow`  
Branch: `main`  
Last recorded head: `7712c5ab9f2e17de2170a016829fc0cc4119e776`

**Execution directive from the user:**

> Do not wait for a perfect testing environment or stop after planning. Use your best engineering judgment, make reasonable and well-grounded assumptions where necessary, and keep implementing the roadmap until all roadmap items have been addressed. We will run the comprehensive test and validation effort together once the implementation is substantially complete. Add and maintain focused tests as part of the work, but do not let unavailable runners or inability to execute the complete suite block continued implementation. Be transparent about assumptions, risks and anything not yet verified; never claim tests or CI passed unless they actually ran and passed.

Start by inspecting the live `main` branch, current head, recent commits, README, `docs/ARCHITECTURE.md`, `docs/SECURITY.md`, relevant source/header files, tests and available CI state. Treat the live repository as authoritative; the handout is a continuity aid, not a substitute for inspecting current code. Preserve the native C++17/Xlive/X11/Cairo/PangoCairo architecture and existing project decisions.

The last recorded implementation batch added ordered SQLite schema migrations through version 2; `ChatStore` APIs for durable run, event and command-approval records; and native UI integration that persists run lifecycle events and command approval decisions before releasing the waiting model worker. The batch also added fresh-database, v1-upgrade, failed-migration rollback, future-schema rejection, run/event ordering, lifecycle transition and approval-resolution tests. These tests have not been executed. Command execution results/output, stable project IDs, full migration fixtures, crash recovery and dedicated LLM/UI lifecycle tests remain outstanding. The descriptor-anchored FileService and in-memory approval gate remain implemented but not newly validated. Verify the current code and repository state rather than assuming this handout is current.

Proceed implementation-first. You may run focused checks when practical, but do not make running the entire test suite a prerequisite for every next feature. Where execution or CI is unavailable, inspect the code carefully, add appropriate tests, record the validation gap, and continue with the next dependency-safe implementation batch. Make routine implementation decisions without asking the user to approve every detail. Ask only when a decision is genuinely consequential, ambiguous or difficult to reverse. Do not introduce speculative shortcuts that compromise security, data integrity or the established architecture.

Continue Phase 0 in dependency order: complete command policy and durable approval/run records; strengthen FileService race resistance; implement ordered database migrations; introduce project-scoped persistence; protect unsaved editor state and recovery; build durable multi-proposal review; harden process spawning and cancellation; and bound file discovery. Then continue Phases 1–6 until the entire roadmap is implemented. Do not stop at a plan, issue list or partial report.

At every substantial milestone:
1. Implement a meaningful, coherent batch and add or update focused regression tests.
2. Inspect the resulting diff and reason through relevant failure paths and security implications.
3. Run available targeted checks when practical; use GitHub Actions when available, but do not let unavailable CI block safe continued implementation.
4. Record precisely which checks ran, which passed or failed, and which remain unverified.
5. Update canonical documentation in place, including README, `docs/ARCHITECTURE.md` and `docs/SECURITY.md` when relevant.
6. Commit coherent work directly to `main` and record exact commit IDs.
7. Update this exact file, `SyncFlow_Roadmap_Continuation_Handout.md`: remove completed roadmap items, retain unfinished items, and update verified repository state, implementation details, commits, validation status, risks and next steps. Do not create a differently named replacement handout.
8. Rewrite the **Next Chat Automation Prompt** so it reflects the new live state and tells the following chat to first read this handout from the repository root, then inspect the live repository, follow the same implementation-first directive, continue until the roadmap is done, update this same handout, and create the prompt for the chat after that. Treat this handout-first requirement as a permanent rule of the prompt-creation automation.

The next chat must preserve this cycle until the roadmap is finished: implement → document → commit → update the same handout → prepare the next-chat prompt. The user accepts consolidated testing later, but this is not permission to fabricate validation, ignore obvious defects, or knowingly introduce unsafe behavior. Never claim unverified work is complete.