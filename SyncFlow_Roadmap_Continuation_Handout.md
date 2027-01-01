# SyncFlow Roadmap Continuation Handout

**Prepared:** 2027-01-01  
**Repository:** https://github.com/siavashdalir/syncflow  
**Branch:** `main`  
**Latest repository head inspected:** `6100a7034eecc1d83426082783be10d6ac9b4540`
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
- Latest commit at handoff: `6100a7034eecc1d83426082783be10d6ac9b4540`.
- All work in this batch was committed directly to `main`.
- Previous baseline CI run #19 (`53162545413`) passed Build and Test for commit `2bc5afa02a9cd812aaec170e0cc8dff0a04ce92c`.
- A new workflow run for the latest head was not returned by GitHub Actions lookup. Combined commit status was empty. **The current batch is not CI-validated.**
- No local checkout/build environment was available in this execution session. Do not claim local compilation or tests passed.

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
- `docs/SECURITY.md`, `docs/ARCHITECTURE.md`, `README.md`
  - Updated file-service security design and validation status.

Remaining verification:
- Add concurrent race/stress tests that repeatedly swap parent paths/symlinks during read and write attempts.
- Verify `openat2` and fallback behavior on supported kernels.
- Review metadata behavior: ownership, ACLs, xattrs, timestamps and read-only destination semantics.
- `listFiles()` still uses filesystem traversal by path; actual file opens/writes are descriptor-anchored, but lazy bounded discovery and ignore rules remain outstanding.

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

## 5. Validation state

**Current batch: pending.**

- Previous baseline CI run #19 / ID `53162545413` passed for commit `2bc5afa02a9cd812aaec170e0cc8dff0a04ce92c`.
- GitHub Actions lookup for current head `6100a7034eecc1d83426082783be10d6ac9b4540` returned no push workflow runs.
- Combined commit status for current head returned no statuses.
- No local build/test was run in this session.

The next validation should run the complete configured CMake build and CTest suite on the current `main` head, then fix any compile/test failures before expanding the implementation. In particular, verify the Xlive UI build, `openat2` include/API compatibility, command approval wait/notify lifecycle, and the new parent-symlink tests.

## 6. Remaining roadmap — completed items removed

### Phase 0 — correctness, security and data integrity

1. **Complete command approval broker (BUG-001, partial)**
   - Add command risk classification and policy decisions.
   - Persist approval requests and run/action state.
   - Scope remembered approvals by project and policy.
   - Add dedicated tests for allow, deny, stale IDs, cancellation, multiple tool calls, and no-execution-before-approval.
   - Record exact tool invocation, working directory, sandbox profile, mount/network policy and outcome.
2. **Complete race-resistant FileService verification (BUG-003, partial)**
   - Add race-oriented stress tests for symlink and parent replacement.
   - Validate openat2 and fallback behavior.
   - Define ACL/xattr/ownership and read-only-file behavior.
3. **Database migrations and failure coverage (BUG-005, partial)**
   - Add ordered migrations beyond `user_version=1`.
   - Test migration from version 0 and unsupported future versions.
   - Test rollback for group, draft and all child-row failure paths.
   - Add backup/restore after migration model stabilizes.
4. **Project-scoped persistence (BUG-006)**
   - Stable project IDs and project registry.
   - Scope chats, tasks, attachments, settings, context and runs to project identity.
   - Migrate existing global chat data safely.
   - Add cross-project isolation tests.
5. **Unsaved editor protection (BUG-007)**
   - Dirty state and saved revision tracking.
   - Save/discard/cancel guards on open/switch/close.
   - Crash recovery and restore tests.
6. **Durable multi-proposal review queue (BUG-008)**
   - Unique proposal IDs and originating run identity.
   - Base file revision/hash and stale approval checks.
   - Diff preview, conflicts, multiple pending proposals.
7. **Safe process launch (VERIFY-003)**
   - Replace unsafe post-fork C++ allocation with `posix_spawnp` or equivalent.
   - Preserve process-group cancellation, timeouts, limits and output capture.
   - Add multithreaded stress tests.
8. **Command cancellation and run lifecycle**
   - User-facing cancellation of active command processes.
   - Propagate cancellation to process groups and Incus.
   - Queued/running/cancelled/failed/completed states.
9. **Bounded file reads and discovery (VERIFY-007 / BUG-020)**
   - File-size/binary policy and explicit text override.
   - `.gitignore` and configurable ignore rules.
   - Lazy tree loading and traversal/file-count bounds.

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

1. Durable run records and append-only event timeline.
2. Tool request/approval queue integrated with the Phase 0 broker.
3. Per-run budgets, timeouts and cancellation.
4. Diff-based write proposals.
5. Change sets with file-level review and conflict detection.
6. Agent profiles and permission presets.
7. Read-only, build/test and disposable sandbox profiles.
8. Audit-friendly command output and artifact capture.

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
2. Run the full CMake build and CTest suite for `6100a7034eecc1d83426082783be10d6ac9b4540`; do not assume it passes.
3. Fix compilation and regression failures before adding more features.
4. Add dedicated automated command-approval lifecycle tests and race-stress tests for FileService.
5. Complete command risk policy and durable approval/run records.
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
Last recorded head: `6100a7034eecc1d83426082783be10d6ac9b4540`

**Execution directive from the user:**

> Do not wait for a perfect testing environment or stop after planning. Use your best engineering judgment, make reasonable and well-grounded assumptions where necessary, and keep implementing the roadmap until all roadmap items have been addressed. We will run the comprehensive test and validation effort together once the implementation is substantially complete. Add and maintain focused tests as part of the work, but do not let unavailable runners or inability to execute the complete suite block continued implementation. Be transparent about assumptions, risks and anything not yet verified; never claim tests or CI passed unless they actually ran and passed.

Start by inspecting the live `main` branch, current head, recent commits, README, `docs/ARCHITECTURE.md`, `docs/SECURITY.md`, relevant source/header files, tests and available CI state. Treat the live repository as authoritative; the handout is a continuity aid, not a substitute for inspecting current code. Preserve the native C++17/Xlive/X11/Cairo/PangoCairo architecture and existing project decisions.

The last recorded batch implemented:
- A per-invocation command approval gate: the Gemini worker waits for an explicit native UI Allow/Deny decision before invoking the sandbox; cancellation wakes the wait.
- A command review overlay showing executable, arguments, working directory and backend context.
- Descriptor-anchored FileService reads and writes using `openat2` with a no-symlink `openat` fallback, plus parent-symlink regression coverage.
- Updated README, architecture and security documentation.

These changes were not validated by a new CI run or local build in the last recorded session. Approval is not yet durable; command risk classification, project-scoped remembered policies, approval/run audit records, dedicated approval lifecycle tests and FileService race-stress tests remain outstanding. Verify the current code and repository state rather than assuming the handout is still current.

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