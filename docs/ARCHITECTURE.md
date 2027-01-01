# SyncFlow architecture

## Platform

SyncFlow reuses the retained-mode native UI framework maintained in `siavashdalir/xlive`, pinned as the `third_party/xlive` Git submodule. The UI is C++17 + Xlib + Cairo + PangoCairo. `ui::Canvas` owns retained `ui::Widget` instances, paints dirty rectangles into a backing Pixmap and blits them to X11. PangoCairo supplies UTF-8 shaping, bidirectional text layout and system font fallback. `fw::InputBox` supplies the native input and clipboard behavior. `theme::active_tokens()` supplies the semantic colors.

The SyncFlow event loop follows Xlive's idle-friendly event model: process pending X events, run the animation scheduler, flush dirty canvases, and block in `poll()` on the X connection and the LLM worker's wake pipe. It does not introduce a second GUI event loop or embed a browser.

## Layers

- `src/ui`: Xlib window, XIM input context, retained Xlive canvas surface, initial 70/30 workspace, splitters, Files, Chat History, Code Mapper, composer, and editor rendering.
- `src/editor`: independent source scanner and editable document model. Token/fold/symbol offsets are byte offsets into UTF-8 source; visual text layout is handled through PangoCairo.
- `src/core/file_service.cpp`: project-root directory descriptor, Linux `openat2`/safe `openat` fallback, no-symlink file reads, descriptor-relative temporary writes and atomic `renameat` replacement. File discovery is bounded by entry count and depth, skips common generated/dependency directories, and applies root `.gitignore` plus `.syncflowignore` patterns. File reads default to a 1 MiB cap and reject NUL-containing content unless the caller supplies an explicit binary/text override; the UI override is capped at 16 MiB.
- `src/core/chat_store.cpp`: SQLite storage for groups, chats, messages, drafts, attachments, tool calls and app/editor state.
- `src/core/llm_client.cpp`: Gemini REST client, function declarations, tool execution and an event queue signaled to the UI through a non-blocking pipe.
- `src/core/sandbox.cpp`: bubblewrap / optional Incus command execution boundary, argument-vector launch, output capture and resource limits. The launcher resolves its executable and prepares argv/environment in the parent; the post-fork child performs only descriptor/process setup and `execve`, closes inherited host descriptors, and fails closed if resource limits cannot be applied. The launcher receives a small environment allowlist, and bubblewrap uses `--clearenv` before setting the guest HOME/PATH/locale.

## Workspace model

The initial layout is 70% Code Editor on the left and 30% on the right. The right column is stacked into Files / Context, Chat History and Code Mapper. Splitter proportions are maintained in the surface; module selection is independent for each of the three right-hand panes. The first milestone does not yet persist a recursive arbitrary split tree or support user-defined modules.

The floating chat composer can be dragged, expanded to a full-screen chat view or undocked into a full-width bottom panel. Draft changes are debounced and stored against the active chat. A chat carries its own attached-file list.

## Editor and scanner

The browser `codePad` DOM, synthetic caret, invisible textarea and event listener registry were not translated literally. SyncFlow uses a C++ `EditorDocument` as the source of truth for text, selection, caret, undo/redo and fold state; the retained Xlive canvas renders visible lines with syntax colors and line numbers. The scanner produces token spans, line starts, delimiter pairs, fold ranges, symbol records, searchables and basic diagnostics.

The scanner recognizes common constructs for JavaScript/TypeScript, PHP, CSS, HTML/XML/SVG, JSON, Python, C, C++, Markdown and YAML. It is intentionally fault-tolerant for incomplete edits, but it is not equivalent to Tree-sitter or compiler semantic analysis. Full language grammars, incremental parse updates, reliable nested folds, scope resolution, autocomplete ranking and compare mode remain planned work.

## AI tool boundary

The initial Gemini adapter uses one normalized internal tool loop:

1. `read_file(path)` reads a project-relative text file through `FileService`.
2. `propose_write_file(path, content, reason)` validates a project-relative destination and presents a proposal. Only an explicit user approval calls `FileService::writeFile`.
3. `run_command(program, arguments)` creates a command-approval event and blocks the LLM worker on a condition variable. The UI displays the exact executable and argument vector and must explicitly Allow or Deny the pending request. Only an allowed request reaches `SandboxRunner`; denial and cancellation return a tool error to the model. Arguments are passed individually; SyncFlow does not concatenate an agent-supplied shell string.

The Gemini API key is read from the environment. Model aliases are mapped to configured model IDs. A long-running network request is cancellable via libcurl's transfer-progress callback.

## Persistence

SQLite tables include `chat_groups`, `chats`, `messages`, `app_state` and `editor_state`. SQLite foreign keys are enabled and WAL mode is requested. The database records its schema version with `PRAGMA user_version` (currently version 4), and upgrades are applied in ordered transactions; databases with a future schema version are rejected without downgrade. Version 2 adds `agent_runs`, append-ordered `run_events`, and `command_approvals` with constrained lifecycle/decision values and uniqueness constraints for event sequence and command identity. Version 3 adds persisted command risk level, reasons and capability flags. Version 4 adds execution status, exit code, timeout state, bounded stdout/stderr capture and completion time for each approved command. `ChatStore` now exposes create/update/load operations for runs, append/load operations for ordered events, and create/resolve/load operations for command approvals. Event appends require the next sequence number, run transitions cannot move backward from terminal states, and approval resolution is a one-time update from `pending`. The native workspace now creates a durable run before starting the model worker, records progress/proposal/approval/response lifecycle events, and stores each command approval with its exact argument vector, workspace directory, sandbox backend and risk classification. The status bar exposes Cancel while a run is active; cancellation propagates to the sandbox launcher, which sends SIGTERM and then SIGKILL to the local process group if necessary. A command policy classifier flags destructive operations, network-capable tools, credential-sensitive arguments and potentially long-running commands before the approval prompt is shown. The approval decision is committed to SQLite before the LLM worker is released to execute or deny the command. If decision persistence fails, the UI releases the worker with a denial. After sandbox completion, the worker emits a result event and the UI stores exit status, timeout state and bounded stdout/stderr against the same approval record. Crash-recovery UI and cancellation of an already-running process remain outstanding. Group/chat/draft/message mutations use checked SQL statements and transactions so related attachment and tool-call rows roll back together. Chat drafts and attachments are restored when a chat is selected. The editor document tracks unique edit-state identities across edits, undo and redo, so returning to the saved state clears the dirty indicator. The native UI marks the current revision saved after a successful write and prompts Save/Discard/Cancel before replacing a dirty file or closing the window. Crash recovery and Save As for an untitled dirty document remain outstanding.\n\nAt startup, the native application takes an exclusive advisory lock next to the database before recovering interrupted work. Stale pending approvals are marked cancelled; approvals whose commands were running without a persisted result become `unknown`; queued/running agent runs become failed with recovery events. The lock prevents a second SyncFlow process from misclassifying a live run as interrupted.
