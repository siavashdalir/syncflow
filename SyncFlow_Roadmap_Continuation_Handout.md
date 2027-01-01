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

- Only `main` was returned by the GitHub branch search.
- Latest commit at handoff: `3ab8e7c1951fbb71eb9e9d34b2d13eb02b249d9b`.
- All implementation and documentation changes in this batch were committed directly to `main`.
- Previous baseline CI run #19 (`53162545413`) passed Build and Test for commit `2bc5afa02a9cd812aaec170e0cc8dff0a04ce92c`.
- GitHub Actions run #70 (ID `53166074725`) was observed in progress for an earlier code commit in this batch; the final documentation head has not yet been checked for a completed run. No passing result is claimed.
- No local checkout/build environment was available. The newly added migration, run persistence and UI integration tests have not been executed; do not claim compilation or tests passed.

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



### 3.12 Project-scoped persistence and legacy migration — implemented, validation pending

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


## 4. Commits created in this batch

All commits are on `main`:

| Commit | Change |
|---|---|
| `2d91d81c11d690064d1d5dc36dfa8811bc2f3888` | Add explicit command approval event contract |
| `9f89a32e8d8bb04f8b20616dbaada02bc2c9dc97` | Gate agent command execution on explicit user approval |
| `e8b887d206726af5ac110649370d141dba1d9e55` | Add native command approval state to workspace |
| `1902cb24712623368c685d95bd1f42548a287d04` | Connect command approval events to native UI actions |
| `fc25db2cd5d131af97ae3cf54cb97d5496a8bf84` | Wire status-bar command approval controls |
| `948bf897669abce794137750d10d399b0401fd00` | Display explicit command approval and denial controls |
| `1347fbc418a3ae387f3e3c3962f6946dc9a77ada` | Document per-invocation command authorization |
| `3e96f5e2de0433f811ead289b546ba4dd990b803` | Document command authorization architecture |
| `fc6d36a5c7d21ef7def7a8d9ee6ffd8de5598d90` | Document command authorization in README |
| `5d335dfb165e9e062c02642b3ebdc295173b61be` | Anchor project file service to an open root directory |
| `78136bb903b2dcebdca6ba0f4262f56c9684f11c` | Use descriptor-anchored race-resistant project file operations |
| `e93f1fc4958d22264aefaa194d6fd7ce426f32db` | Test parent symlink escape resistance in project file I/O |
| `9d4d91dc8d8d74d388916717f3af0df532a7c451` | Fix secure-open descriptor scope for Linux fallback builds |
| `282b98deed4cec903c454124b27b9dcd180dc542` | Document descriptor-anchored file access security |
| `320957f3ee9a068052b1ea8060c2f13294f14b0e` | Document descriptor-anchored file access architecture |
| `65a9bfe9aa71c3bc05cef176474a21dbecac4ec1` | Document descriptor-anchored file access in README |
| `856ca26246d782ebd69b3c35a6b845d5800d7e7c` | Retain exact command argv for approval review |
| `0d3162ca840caf091c7f61b942876ea2a53b6100` | Preserve command details in approval review state |
| `bd3107799be410c1cd425abf97275183d751569e` | Show command and sandbox context before approval |
| `6146f347ffdba779b78161b2f68cff690b10ad44` | Render command approval details in all chat layouts |
| `6f674f1129f8803a09df443452e01338806ed07b` | Correct atomic-write implementation details in security notes |
| `6100a7034eecc1d83426082783be10d6ac9b4540` | Mark latest security batch validation as pending |
| `a8f822e2889636a052d2fc28547fcda1eeb9e2ab` | Add ordered schema migration for durable agent run records |
| `c0bd617563ea1d4b6737b6f4173f746700c52948` | Test fresh and upgraded SyncFlow database migrations |
| `9aa23e2e73815e28947925e9d9a2f0f861ab9d0e` | Fix migration test SQLite handle declaration |
| `a8fc59647e38a85290d1c993c5e13b24a6c3b60d` | Document durable run and approval schema |
| `3ed07d424fcc8dac975b75cfe6e32c550b1ae9d6` | Document durable approval audit schema status |
| `3ef0346592480831a1c67fd86964530d98acba7a` | Update SyncFlow persistence schema status |
| `ae773b4e2594b4370124c73a21e862f91401c0ad` | Close failed database opens and release migration version query |
| `6f93b944bcb6acdada07b7ad5edc214598929049` | Cover rollback of failed database migrations |
| `1a7166e2f16714ac29ce9d6b885b9e6275439043` | Add durable agent run and command approval record types |
| `2faca7656b299d27772c990c1c09c950448c5df7` | Expose durable run and command approval storage APIs |
| `61572ae1ce9e88d7ff4219e4f702052ff5f94153` | Implement durable agent run and command approval persistence |
| `b2f9e43975d23c5601e1c8dfae335d2ab9319f4f` | Add agent run recovery lookup API |
| `0c92f76bcd968b9f91cb9297c9b0ad16cb2f6ff0` | Implement persisted agent run recovery lookup |
| `895dbd345e89bc0bdbe84017a1a45545d63b75ce` | Test persisted agent run recovery lookup |
| `72d8cbf57c58c04793836d23ec7cc29b61cc952b` | Enforce monotonic run events and terminal run transitions |
| `372bdc71c59aef91fea943a09cfbb2ef80173a65` | Finalize run sequence query before appending event |
| `b0a77cac6bf9a06a7845cd77bc850b07d7d2fb96` | Test ordered run event append and terminal lifecycle |
| `8385a089a166d328663585d8200a3bfc83cfa100` | Allow durable approval persistence before releasing command worker |
| `e200d24c7aab77ae7b2e46a13ae81c553eb08e71` | Persist command decision before waking the model worker |
| `1e1e002a92c21c60e7da0507c4f5479535489f23` | Add active run and approval tracking to workspace |
| `5b7680309e97eb223609a95c4a537d455e63f178` | Add safe JSON serialization for persisted command arguments |
| `2c46167ff11d2c6543c9bb71e9576d3c1c0d9cde` | Persist agent run timeline and gate commands on durable approval |
| `0725f6530610d25c91d615ae7ffff49c64c51b21` | Close pending approval records when runs are cancelled |
| `981e8c2520667cbe00bbfcd963aa4c93489b00e9` | Document runtime persistence of agent runs and command approvals |
| `670ec30ecf905974c96c81a10a50744dc23a36b7` | Document fail-closed durable command approval integration |
| `b1d7c2bc12bd35fc7417a4b915a70010478e8f6f` | Update README with active run and approval persistence |
| `bf7ff4245e6fe1535b04c452b784cbea4fd9dd0b` | Remove unsafe post-fork allocation and close inherited host descriptors |
| `126580daf19bc6ff53161d886da413a9e114bff2` | Fail closed when sandbox process setup limits cannot be applied |
| `535d8d93ea2a1d7ce333d019daa394668272d60a` | Pass an explicit environment to sandbox process launch |
| `33cf7d3991bebe33ca252969dc0787a649e2896e` | Sanitize sandbox host and guest environments to prevent credential leakage |
| `4eabb89cb2148d62dbd15904e59de4313b79af00` | Use portable close-on-exec pipe setup for sandbox launch |
| `5b77c88dcc5c55a23c1a23113c5e9a49ef3f1beb` | Correct backslash validation character literal |
| `34b19de3d51a413647e0b474640f6fbe9f9bceeb` | Test sandbox launcher environment and guest environment isolation |
| `6ec42d7f47399878d2563d20c650985e391be306` | Document safer sandbox process launch and environment boundary |
| `c71dff0604bb531132a41859d0dd6133ed28b4bf` | Document sandbox process and environment isolation hardening |
| `f6f81b886704bd07a2e08a08483d1dcc2fa6121b` | Document sandbox environment and descriptor isolation |
| `6af69441e55033083689f8b6e9f605834e55e01f` | Harden descriptor cleanup fallback for unlimited file descriptor limits |
| `701e164822bba665c3a2137b48b0f120bb2f93ff` | Record verified CI baseline and pending sandbox hardening validation |
| `4a38efc1c3ba4ae5420450b499ab08a2fc0cd58e` | Clarify FileService directory-rename race and security section numbering |
| `52bf64a43aef2fba6b77cbc5edfb520d7e7f8aa9` | Record remaining FileService directory-rename race limitation |
| `6718d9863515b2e5a15117ddfa6864483ecc2ec2` | Stress FileService against concurrent parent symlink substitution |
| `f06d086feb0bb24fa286828ff650caa7bd12b0cd` | Add command risk classification contract |
| `e063a5f4ad3267695fe4774aea28303a5f8d5155` | Implement command risk and capability classification |
| `9339a145c01b32c133d7fbff0c8285edf8ff924a` | Build the command policy classifier |
| `619936fce0537eb85f1984e625d864dafe288bbe` | Attach command classification to approval events |
| `3d1851a2abdada255c0111ace611228b4656eb35` | Classify command risk before requesting user approval |
| `43a6a13903031dc84d85a1a89b930cbc939564aa` | Add command risk metadata to persisted approval records |
| `84408588e79fb2e1cf52db9e7f74b6568b5028de` | Add schema v3 for persisted command risk classifications |
| `436fcd2734673080d114bf933270379a3b0941a2` | Persist and load command approval risk metadata |
| `6c6b524579b3c9feae0d55429066844a5efc7707` | Track command risk classification in approval review state |
| `df795f0e1d6a61e512f2be9b0559c2dbde6978b2` | Persist command classification and retain it for approval review |
| `16f55a88bd96a1014fc57ff0a68b3c4ac1c16ea8` | Show command risk and capability reasons in approval overlay |
| `b4195faa12870f39acb7493d09c0a4f77aa097e7` | Test schema v3 and command risk classification metadata |
| `dff7330e94b71f2fa441999819c5b0ef563950b7` | Clarify ordered schema migration progression |
| `0f308afec2733d10b0e8f0706743b32c9cfd8f0a` | Document command risk classification and schema v3 |
| `d1d00f7ad3dba0829b5dcf40447364586d213111` | Document command risk classification and schema v3 |
| `1f6161ab81f53fb3f25d12e435e12670a0d666e3` | Update README with command risk review |
| `653f5bc2e74f1528cb060397d62386732f3ba8cf` | Expect schema v3 after upgrading a v1 database |
| `18dfc2d85be4d45c8f369891dfb0a666be250f35` | Classify interpreter execution as high risk even with network disabled |
| `cc222d8693b00548db2edc35ced6455a82e660bc` | Test elevated risk for interpreter execution |
| `4bfd735390e828e30c977c23f97ac11184ab81c4` | Clear command risk review state after cancellation |
| `e9f1da62b3ffafe4bfa18bf47898d7b77345f7ba` | Add command execution result event payload |
| `e5b65fac2d055679e223eb6df4e5010e89846e03` | Add persisted command execution result fields |
| `8a4b5d82c3f6a4246412e2569a08f9e2211744d2` | Add schema v4 for command execution outcomes and captured output |
| `571222be0ff979cb87dbd8ac791691ad22225c3c` | Expose durable command execution result persistence |
| `7e2c0eb64972188f2eaaabe5f89e4f214732686a` | Persist command execution status, exit code and bounded output |
| `077ae1f7b5ad6e628082f73be7e010d2279fa8e4` | Emit durable command execution result events after sandbox completion |
| `8ee9dee9fe7ffeadbcbbf927fd8b05d0e2d846de` | Track the executing approval until its command result is persisted |
| `6ba5d7329aac7a96f263d039608310a04930bf4b` | Persist command execution results into the durable approval record |
| `f91841c05755034f6340cda6133ed858f3e66a49` | Test schema v4 command execution result persistence |
| `7216d91697ad4ee00a765ef9500e64c62bb2732f` | Document schema v4 command execution result persistence |
| `7b9da0fb4df1d28bc16f35ac586253666337ac41` | Document schema v4 command outcome audit data |
| `d5a24fc3cc6ff3eaf8ddd98b5e4421b8b64a9660` | Update README with command execution audit persistence |
| `c2ed873b4fd589ed557130a8e79d59e618b21600` | Clear stale active command approval references safely |
| `4862713893213f20ed5d8cf6b499acec23c39ac5` | Expect schema v4 for legacy v1 and v2 upgrades |
| `d8748a63f9d34b8f0ffac99849aa173d1fa27d5d` | Expect schema v4 after v2 upgrade |
| `21997338ae52fba19fe5c8ca3ab6bc714a450c1c` | Use a v2-shaped approval table in migration test |
| `0a95fedb7675d2fccf2f8027a8ead70b88fc9eb6` | Test timed-out command execution result persistence |
| `fc23f38e89ff317c152518c4c6216d8c1d7bbd89` | Add cooperative cancellation to sandbox process API |
| `6b56f2ff8367360c98eeb24e1d59dfd5e3d6044b` | Expose optional process cancellation and align captured output bound |
| `3451a10904bcc27d54d447f17bd0c624eebb402f` | Terminate sandbox process groups cooperatively on cancellation |
| `3cc1c59915f41842c6cab8d88ab33868615530d3` | Include command cancellation in result events |
| `ece54e912149dd7bfa47540295c1a040bc8d3caf` | Persist cancellation state for approved command executions |
| `594560217f9fb9c856dd2563575ab9be40380883` | Persist cancelled command executions as a distinct terminal result |
| `4776c5f88af91637586b26c62931f2691c8ef6df` | Pass model cancellation into sandbox and emit cancelled command result |
| `99a48f20d47bea5029fc47bca774b2c68f832122` | Persist sandbox cancellation outcome in the approval record |
| `5f7877dcaddb90abc271d4f3eea8b72a063a0a52` | Test cancelled command execution result persistence |
| `1760aeaa58d2474243204a2229c1b18f994369f1` | Add native Cancel control for active model and sandbox work |
| `e587b232cd25bdacc03fd989bcbd005c8bc98a6f` | Wire status bar Cancel to LLM and sandbox cancellation |
| `046451899ad5503a08364d7f8b9f95026d074062` | Remove inert working status button |
| `108bd197d8a466a0cd168fc5951f2bf3ad756f4b` | Test process-group cancellation of active sandbox commands |
| `480423218b4a4fc39e39fc46821fca019a9c6d0e` | Fix sandbox cancellation test script line endings |
| `a688d105b6abd4ad91e95a0dce72eb8ee9d97aa7` | Report sandbox cancellation in captured command result |
| `9adabdf95d76b2fe5781ea6829cfa1b07f7dada5` | Document user-facing process-group cancellation |
| `dcd1a3f1c5cc880ee9eb673adf179ce279f7318a` | Document sandbox cancellation behavior and limitations |
| `2e00958d35ed37ff21374ab575282fae3008b3d4` | Document active model and sandbox cancellation |
| `f6f7c5608bdd8b67e26d15d54592bc439f9d3960` | Add startup recovery summary record |
| `7e7e1e853fde64a4fed8c0b4ff780cdd88a65529` | Expose recovery of interrupted runs and command approvals |
| `8139a9bd18f3508fdeabdaab099f5d46903fec30` | Include standard size type for recovery summary |
| `037a6b9c6cb616fc6d0031519b3d67149fb00fc9` | Recover stale runs and approvals with durable timeline events |
| `c806ea59fc856f6e14b1075a01c8e7da15621f59` | Run durable recovery for interrupted agent work at startup |
| `1b3a9599a3524a4b8fd54d538d51526b01c89af9` | Fix recovery test run event initialization |
| `267d6a54efd8650502c49508f1d6c063d3318c8d` | Track exclusive workspace database instance lock |
| `a09aafd0d72dd766b3e77dea6ab18be3a69b8a20` | Include advisory file locking for single-instance database ownership |
| `287a672acca9ba66c09ba78eca269fa6754df454` | Lock the database to one application instance before recovery |
| `f53d2bde9ed2cd6ea34a94f21cbae508cb3274d0` | Include database instance lock and diagnostic declarations |
| `2f5ffeb0bea8f3466633b2ab9213080d71dbf70f` | Fix newline escapes in instance lock diagnostics |
| `e4c5063f91d9a9acf8d5bd3062f5bbb051e9cf8a` | Fail startup when durable run database is unavailable |
| `723331986c9fafbc2c87f3f9504b4c2b9818e957` | Fix database diagnostic newline escape |
| `c760ea74b54e1937c87a5f0390af06e1a4620b12` | Document startup recovery and single-instance database ownership |
| `ae3c685bf27143d823fc0abd182340f63fd39d04` | Document exclusive database lock and interrupted-state recovery |
| `982e9a89beae114e2fb20735d21c8f7daeafbe06` | Document single-instance lock and interrupted-run recovery |
| `37bc2946b7d68c49c9252ec9067ed31fad2ade09` | Fail startup when interrupted-run recovery cannot be committed |
| `5c1959108628066d9b6f54d5c091bd046b1a061d` | Declare the database instance lock descriptor in MainWindow |
| `ae80747d9ff93d50fcd68a6e5ac08e20fed06c8c` | Fix embedded-NUL path validation character literal |
| `527742d12e81ff5a1c8e3bb8fa080327c6c2d0a2` | Keep regression assertions enabled in Release test builds |
| `2120a9cadba1c46c07ce4dd64fd59d88aaa5bf5e` | Record successful CI validation of startup recovery and Release test assertions |
| `d72a6378a7bda58d31dc2cab5765e2fff8524172` | Add bounded project file listing controls |
| `406a272b2f98013b13b148b2567b64d7189842a2` | Fix line break in bounded file listing declaration |
| `1fba79039f0e9af3e6bd6e0f55069b95804560c0` | Bound project discovery and honor root ignore rules |
| `3b14e3f69229a1347cd6fd58a25dbb633c995938` | Correct default ignore patterns and hard-exclude repository metadata |
| `02dfc6f3cbce52e23e05e6865fd08e4a0730ca75` | Track bounded file listing state in the workspace UI |
| `288f390204f9c6791b4300b0353667cd573f6478` | Integrate bounded file listing and truncation feedback in workspace UI |
| `3326e323fd10fc4bd1d0591a81b151961b402c9a` | Use bounded file refresh after editor saves and file opens |
| `6ed2d83de3f12120a751663f71b760650a78b864` | Test bounded project discovery and configurable ignore rules |
| `af35bb91f88b82cd5de3b24fecb54ce1ed30879e` | Fix newline escapes in ignore-rule test fixtures |
| `13cc514ed3b039e10fd24f4cbe79a9a835b5acef` | Prune ignored directories without possible negated descendants |
| `752e853a2a2aa4fbd9a52fe090e9bd67d4492ed9` | Align ignore matching with root-relative Git ignore slash semantics |
| `e2ce6888bd80c3f01041ac5676f8303bd5781503` | Document bounded file discovery and project ignore rules |
| `b64166f509e816390d187ca8ca4dbe36a0a7ceb7` | Document bounded file discovery and ignore rules |
| `27ee64e6b813e525204ff30be7f8968273814009` | Document bounded but path-based file discovery limitation |
| `be96ee124eaf00e11bfbcfb56872de5c1b987aa1` | Add explicit bounded text/binary file read options |
| `4a71cb2644d4f4e68e772dd1e8c63aad4653711f` | Fix line break in bounded read options declaration |
| `bc75a8b614ccc71d8a805eef37d939698cb1965a` | Bound project file reads and reject binary content by default |
| `2d9e11b37f9fff7e51ac8517ad94f0116f78d7eb` | Include fixed-width size type for bounded reads |
| `b917cc0e78c90a3d3f3141418e2aa1920576a65d` | Test file size limits and explicit binary read override |
| `99be13171901f3899cafcf5fd6ad079c2ac2b125` | Use actual NUL bytes in binary read regression test |
| `f249ee1a1a1c95354ee8b0098cf078c646eb7357` | Add explicit text override state to native file open workflow |
| `c126c5b7315527a94afceeabefb33da388039e8d` | Declare explicit text override for file opening |
| `eae864b98faa27c5a422f84a9806d36a2ca7ce39` | Offer a bounded explicit text override for binary and large files |
| `98b125753e10f4dbc2dcf494570ba2f316d13219` | Show explicit Open as text action for blocked files |
| `a40099f760296ef699d8e915fd5a585a954dfda2` | Wire Open as text status action to bounded file override |
| `5f3b35b0a69a0c8e2abbded466550caef7286733` | Handle full-width Open as text status button hit area |
| `e7230dbb304e3f29f8487ef06618d8454ac2f353` | Document bounded text reads and explicit binary override |
| `95b5db61bf950ff3fa2d2cdca17d280da8cfc9ec` | Document bounded reads and explicit text override |
| `dbd33d6a210c31adecb54eb7ccb20d06e60272c3` | Document file read size and binary content policy |
| `ccf1f81051accf10d908471ba0a7511c509dbc07` | Declare file listing truncation state used by the workspace UI |
| `a61a4520bdd4748dfdb17abb0d1711e1cf0c0c4c` | Add revision-based dirty tracking to the editor document |
| `017f94d60fef6a4aec262899d61c02d00d51f3d3` | Track editor revision identity across edits, undo and redo |
| `66f6b941207eb6243ce75612c6c0e70ed858b3ea` | Test editor dirty state across save, undo and divergent edits |
| `45cb703c39b0e3b8894008e9233157152b8a9fac` | Add unsaved-editor navigation and close prompt state |
| `cfde6264060f60c7b5e1884d44d036be829a4421` | Guard file navigation against unsaved editor changes |
| `070e17ef20019965dbc5d7ce1a470ff3936ded5e` | Render Save Discard Cancel controls for unsaved editor changes |
| `138f62c747f6f65cf9c09fcf1c73e21da8c9a864` | Wire Save Discard Cancel actions for dirty editor navigation |
| `028338cacee516f6f7798e57f43a3f5fe8fc8291` | Protect window close against unsaved editor changes |
| `e9565970f479374717bcd5b80b053f432733768a` | Record successful bounded file discovery and read CI validation |
| `903c8912ae8e12c11e2affa60879a568c9a76ec6` | Document editor dirty revision tracking and navigation guard |
| `3b4b93a597601b2246ffae03242a485dea488c79` | Document unsaved editor data-loss protection |
| `6f746fb2a24ada1276b0d02541f21114f60cc273` | Add project registry and active project API to ChatStore |
| `4cf11ddaa8cd4738d8c20c5d4de4f6b269d38e13` | Migrate chats and runs to project-scoped persistence schema v5 |
| `73c067af47dc89488a65595ca8599373b0088265` | Register stable project identities and migrate legacy workspace data |
| `a39ccbac488c08ab7b947d956d5cd03755b9f3a3` | Scope chat groups and chats to the active project |
| `d2ea355e3535edbec949e7b89645c46d35d19f3c` | Enforce active project ownership for drafts and messages |
| `596f88e879042da6b5dc9fb0c0c919aedf07110d` | Enforce project ownership for agent runs and run timelines |
| `1e6602aa616869fa05ddf2aee5ecfc40e5fd98d2` | Enforce project ownership for command approvals and execution results |
| `0234b2bf92988dbf0c7c05ab1eeccaae47385964` | Register the canonical project before loading scoped data and recovery |
| `6cd2501a9fe3d83f2c7d4b2251b3a42f0bede218` | Test schema v5 project registry migration from legacy versions |
| `bb38c79000e2b8508a31b7db1ae8d8e985d13523` | Reset active project context when closing ChatStore |
| `e16dd848d71c5a0f351016f8f14fe6a409e73aab` | Test project isolation and migration of legacy chat data |
| `bda0affd2db97800fa79ca77e4ae9ca4010fbb22` | Expect schema v5 after all legacy database migrations |
| `d024b27470a443fb485b2b4d34d043364032dee5` | Document project-scoped chat and run persistence |
| `40e0b56e632f9511e74e1e92ccd598102f8494c2` | Document schema v5 project registry and data scoping |
| `b55e288fa27cb6de8470fa4d6265f29d2c0cb272` | Document project-scoped persistence and isolation checks |
| `feb0a5cc467d2e4bd0f5105a79c7616a5acf3aa2` | Document architecture notes for project-scoped persistence |
| `d60d9e3a160a7ebe0e2ad36ead38a86513da3eff` | Use the active default project in legacy run persistence test |
| `ce8403ee05ff25e217c287e35ab872d61a1438f5` | Assert persisted run project identity matches active default project |
| `5bee132687ffdbaf571a0e02c89f8ad59954f984` | Update handout after project-scoped persistence implementation |
| `677611d86223db4c2327bfc396c0c2665681279d` | Correct exact project milestone commit references in handout |
| `3ab8e7c1951fbb71eb9e9d34b2d13eb02b249d9b` | Record successful schema v5 and project isolation CI validation |
| `2512530ae9096ffeb5006f0b2261898dace0832b` | Record successful CI validation of latest security and execution audit batch |

## 5. Validation state

**Current batch: schema v5 project-scoped persistence CI-validated.**

- GitHub Actions run #239 / ID `53169753525` configured and built successfully, but CTest failed at a legacy fixture that supplied `projectId="project-1"` while the active project was `default`.
- The fixture and persisted-ID expectation were corrected in commits `d60d9e3a160a7ebe0e2ad36ead38a86513da3eff` and `ce8403ee05ff25e217c287e35ab872d61a1438f5`.
- GitHub Actions run #241 / ID `53169954485` passed Configure, Build and Test for `ce8403ee05ff25e217c287e35ab872d61a1438f5`. This validates schema v5 migration, project registration, legacy-data adoption, cross-project chat/run/approval isolation, and all previous tests.
- README and handout documentation updates followed; the current handout/README head is `3ab8e7c1951fbb71eb9e9d34b2d13eb02b249d9b`.
- No local build/test was run.

Continue with the native project picker/recent-project workflow, project relinking, project-scoped app/editor state, project summaries/context, and the remaining roadmap. Preserve the active-project ownership checks and extend tests to every project-bound record before broadening project switching.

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

1. Project picker, recent projects, open/reopen, trust state and overview.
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
- BUG-016: no project-folder picker or project switcher.
- BUG-017: workspace layout and key preferences are not persisted.
- BUG-018: chat/group lifecycle operations are incomplete.
- BUG-019: failed LLM worker startup can leave a saved user message without retry state.
- VERIFY-001/002: Incus preflight, mount identity, remote timeout/cancellation semantics.
- VERIFY-004/005/006: cgroup limits, minimal system mounts, command cancellation.
- VERIFY-008: small-window/HiDPI responsive layout verification.

## 8. Required next engineering sequence

1. Inspect live `main`, latest commits, changed source, docs, tests and CI before editing.
2. Treat the full CMake build and CTest suite as consolidated validation; run focused checks when practical, but do not block safe implementation on unavailable CI.
3. Add a complete historical-v1 database fixture and continue migration rollback/recovery coverage.
4. Add durable run/event/approval persistence APIs and wire them into the command approval lifecycle, with dedicated automated allow/deny/stale-ID/cancellation tests.
5. Add race-stress tests for FileService and complete command risk policy.
6. Continue Phase 0: migrations, project-scoped persistence, editor dirty/recovery state, proposal queue, safe process launch and bounded discovery.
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
Last recorded head: `6f93b944bcb6acdada07b7ad5edc214598929049`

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