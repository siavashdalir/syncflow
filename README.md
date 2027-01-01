# SyncFlow

SyncFlow is a native Linux C++ AI workspace that combines the modular RefactorAI workspace concept with a lightweight code editor and an isolated command runner.

**UI platform:** SyncFlow uses the same retained-mode framework as Xlive: C++17, Xlib, Cairo and PangoCairo, with Xlive's `ui::Canvas`, `ui::Widget`, `fw::Cairo`, `fw::InputBox` and semantic theme registry. It does not use Qt, GTK, Electron, a browser, HTML or JavaScript.

The Xlive framework is pinned as a Git submodule at `third_party/xlive`. Its UI source is maintained in [siavashdalir/xlive](https://github.com/siavashdalir/xlive).

## Current implementation

- **Workspace:** a 70% editor area with a 30% right column split into Files, Chat History and Code Mapper. The main vertical splitter and right-column horizontal splitters are resizable. Each right pane has a module selector.
- **Files:** bounded project discovery (10,000 entries / 32 directory levels by default), root `.gitignore` and `.syncflowignore` rules, common build/dependency-directory exclusions, path filtering, per-chat attachment selection, file open and save. Reads default to 1 MiB and reject NUL-containing binary data; the UI offers an explicit text override capped at 16 MiB. The UI reports when discovery is truncated. Actual reads and writes are anchored to an open project-root descriptor and reject symlink components, including parent-directory symlinks. The workspace root is selected using `SYNCFLOW_WORKSPACE` (defaults to the current directory).
- **Chat:** grouped conversations stored in SQLite with a project registry; groups, chats, drafts, messages, agent runs, timelines and command approvals are scoped to the canonical project root. Legacy global chat data migrates to the first registered project. Chat can be displayed as a floating composer, a full-screen conversation or a full-width bottom panel.
- **Models:** Hydrogen, Carbon, Neon and Argon aliases with Low, Medium, High and Ultra reasoning levels. Model IDs are configuration, not hard-coded assumptions about provider model names.
- **AI tools:** Gemini `generateContent` integration with `read_file`, `propose_write_file` and `run_command` tools. File writes are proposals; the user must approve a proposal before the project file is changed. Each command request pauses the model worker until the user explicitly Allows or Denies that exact invocation in the status bar; the review shows a risk classification for destructive operations, network capability, credential-sensitive arguments and long-running work. The approval record also captures the command exit status, timeout state and bounded stdout/stderr after execution. Unapproved commands are never passed to the sandbox.
- **Editor:** native editing, UTF-8 cursor movement, selection, insert/delete, undo/redo, file save, line navigation, bracket matching metadata, syntax coloring, basic folding, and a standalone scanner/index layer.
- **Scanner languages:** JavaScript/TypeScript, PHP, CSS, HTML/XML/SVG, JSON, Python, C, C++, Markdown and YAML. The scanner recognizes common comments, strings, brackets, basic symbols, HTML embedded scripts/styles, PHP blocks, JSON script elements, Python indentation blocks and C/C++ preprocessor groups. It is a fault-tolerant lexer, not a compiler or full AST implementation.
- **Sandbox:** bubblewrap is the default command backend. It uses private namespaces, drops Linux capabilities, keeps system directories read-only, disables networking, applies process limits and mounts only the selected project writable at `/workspace`. Commands are argument arrays, never shell-interpolated by the SyncFlow launcher. `bash` and `sh` are excluded from the default executable allowlist; an explicit approved shell-script capability is not implemented yet. There is no unsandboxed fallback. An optional Incus backend can be selected for a preconfigured instance.

## Not complete yet

This is a first native milestone, not a full Monaco-equivalent editor or a complete agent platform. Remaining work includes incremental Tree-sitter parsing, robust language-specific folds and semantic scopes, scope-aware autocomplete, full compare/diff mode, richer find/replace and selection editing, configurable shortcut/theme/language JSON editors, group rename/compaction/deletion UX, dynamic arbitrary split-tree management, module import/export, cross-file frontend/backend call-graph mapping, project-folder picker, provider abstraction beyond Gemini, per-invocation command approval, Incus instance lifecycle management, and a permission broker for host Git remote operations.

The native UI has not been compiled in this build environment because the Xlive submodule and Cairo/PangoCairo development headers are not available here. The dependency-independent core and regression tests have been compiled and run separately; see **Validation** below.

## Debian / Ubuntu dependencies

```bash
sudo ./scripts/install-debian.sh
```

The script installs the compiler, CMake, Ninja, X11, Cairo, PangoCairo, SQLite, libcurl, json-c, Git and bubblewrap, then initializes the Xlive submodule.

Equivalent apt packages:

```bash
sudo apt update
sudo apt install -y build-essential cmake ninja-build pkg-config git \
  libx11-dev libcairo2-dev libpango1.0-dev libsqlite3-dev \
  libcurl4-openssl-dev libjson-c-dev bubblewrap

git submodule update --init --recursive
```

## Build and test

```bash
cmake --preset linux-release
cmake --build --preset linux-release --parallel
ctest --preset linux-release
```

Run from an X11 session:

```bash
SYNCFLOW_WORKSPACE="$HOME/src/my-project" ./build/release/syncflow
```

The Xlive UI currently uses X11. A Wayland-native frontend is not included in this version.

## LLM configuration

Set the API key in the environment. Do not put it in source files or the SQLite database.

```bash
export GEMINI_API_KEY='your-key'
export SYNCFLOW_MODEL_HYDROGEN='gemini-2.5-flash'
export SYNCFLOW_MODEL_CARBON='gemini-2.5-pro'
export SYNCFLOW_MODEL_NEON='your-supported-model-id'
export SYNCFLOW_MODEL_ARGON='your-supported-model-id'
SYNCFLOW_WORKSPACE="$HOME/src/my-project" ./build/release/syncflow
```

Hydrogen, Carbon, Neon and Argon are workspace aliases from the source design. The first two have default Gemini model IDs; Neon and Argon require explicit model IDs. Provider availability and reasoning configuration depend on the model ID and API account.

## Sandbox configuration

Bubblewrap is the default and fails closed when unavailable or when namespace creation fails. Sandboxed commands receive a cleared, minimal environment; the host launcher does not pass the Gemini API key, display variables or SSH agent socket, and inherited host file descriptors are closed before execution. The status bar provides a Cancel control for active model/sandbox work; cancellation terminates the local sandbox process group with a grace period before SIGKILL. To use an already configured Incus instance instead:

```bash
export SYNCFLOW_SANDBOX=incus
export SYNCFLOW_INCUS_INSTANCE=syncflow-agent
```

The Incus instance must already mount the selected project at `/workspace` and contain the requested tools. SyncFlow does not create, configure or destroy Incus instances yet. Do not expose `/var/lib/incus/unix.socket` or another Incus daemon socket to the LLM process.

## Storage

- SQLite: `${XDG_DATA_HOME:-$HOME/.local/share}/syncflow/syncflow.sqlite` (ordered schema migrations through version 10; durable run/event/command-approval records; stable project registry and project-scoped conversations, messages, runs, timelines, approvals, editor recovery snapshots, durable write proposals and last-opened editor path/caret/scroll state and per-project model/thinking preferences).
- Project files: beneath the selected `SYNCFLOW_WORKSPACE` root. The global-bar project label opens a recent-project dropdown with **Enter path** and **Browse folders** actions; `SYNCFLOW_WORKSPACE` remains available for startup selection.
- Project overview: the recent-project dropdown shows the active root, chat count, project-entry count, agent-tool trust state and active model/thinking preferences.
- Project relinking: if a recent project root no longer exists, choose its moved folder through the directory browser; project identity and trust are preserved, and a populated destination project is never merged.
- Editor conflict protection: normal saves compare the current disk file with the content captured on open; external changes block silent overwrite and offer Reload, explicit Overwrite or Later.
- Project trust: newly registered project roots start untrusted; chat remains available, but LLM file and command tools stay disabled until the user explicitly trusts the project; trust can be revoked from the recent-project menu. Previously registered legacy project roots migrate as trusted for compatibility; the first root assigned to the empty default placeholder and all newly registered roots start untrusted.
- Editor recovery: dirty editor buffers are debounced into project-scoped SQLite snapshots; startup restores a snapshot only when the on-disk base still matches, and retains conflicting snapshots until explicitly discarded.
- API key: process environment only.
- Startup: an exclusive database-adjacent lock prevents concurrent SyncFlow instances from racing recovery. On restart, stale pending approvals are cancelled, in-flight command outcomes become `unknown`, and interrupted runs are marked failed with timeline events.

## Validation status

The initial security and persistence baseline passed GitHub Actions run #19 (run ID `53162545413`, commit `2bc5afa02a9cd812aaec170e0cc8dff0a04ce92c`). GitHub Actions run ID `53170111663` passed Configure, Build and Test for commit `a173372c585d175daee7077cef6f5d5043bee655`, validating schema v5 project registration, legacy-data migration, cross-project isolation, startup recovery, bounded file discovery/reads, editor dirty-state tracking and the earlier sandbox/security work. GitHub Actions run ID `53170983806` also passed Configure, Build and Test for commit `0eaffafe97039ecc6a0c33bbae8fd9a90f483db7`, validating the native recent-project dropdown, project switching guards, draft-save failure handling, project recency ordering and associated tests. Documentation-only corrections followed that green code head. GitHub Actions run ID `53172002002` passed Configure, Build and Test for commit `8dbbd2f6e2b8d4dbf82a9817df0d34b14d088292`, validating schema v6 editor recovery persistence, project isolation, dirty-buffer restoration/conflict handling, and the 16 MiB recovery limit. GitHub Actions run ID `53172637496` passed Configure, Build and Test for schema v7 durable write proposal persistence, project isolation and interrupted-approval recovery tests. GitHub Actions run ID `53172752708` passed Configure, Build and Test for the integrated multi-proposal UI, stale-base checks, review preview and run-timeline updates. GitHub Actions run ID `53172876045` passed Configure, Build and Test for the empty-existing-file versus new-file preview refinement. GitHub Actions run ID `53173099445` passed Configure, Build and Test for descriptor-anchored compare-before-write and its existing/new-file stale-write regression tests. GitHub Actions run ID `53173607398` passed Configure, Build and Test for the graphical project directory browser, including non-symlink directory enumeration and wheel navigation. GitHub Actions run ID `53174474436` passed Configure, Build and Test for schema v8 project trust defaults, explicit trust persistence and LLM tool gating. GitHub Actions run ID `53175151164` passed Configure, Build and Test for the integrated moved-project relink flow. GitHub Actions run ID `53178283546` passed Configure, Build and Test for empty-destination relinking with default preference placeholders and rejection of custom destination settings. GitHub Actions run ID `53175410023` passed Configure, Build and Test for the project trust/revocation menu controls. GitHub Actions run ID `53175614301` passed Configure, Build and Test for the active project overview dropdown layout. GitHub Actions run ID `53176739399` passed Configure, Build and Test for schema v9 project-scoped editor position persistence, legacy editor-location migration and project isolation. GitHub Actions run ID `53177150392` passed Configure, Build and Test for schema v10 per-project model/thinking preferences and project isolation. GitHub Actions run ID `53177674903` passed Configure, Build and Test for external editor-change detection and Reload/Overwrite/Later resolution. GitHub Actions run ID `53177934411` passed Configure, Build and Test for the expanded project overview including model/thinking preferences. GitHub Actions run ID `53178416525` passed Configure, Build and Test for the fail-closed LlmClient project-tool default. Regression assertions remain enabled in Release configurations. No local build was run. Interactive X11 behavior, Incus cancellation, the configured Incus security profile, workspace relinking and the opened-directory relocation race still require runtime validation.
