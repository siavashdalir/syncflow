# Security boundaries

1. **Project-root file service.** File I/O is anchored to an opened project-root directory descriptor. Linux `openat2` uses `RESOLVE_BENEATH`, `RESOLVE_NO_SYMLINKS` and `RESOLVE_NO_MAGICLINKS`; the fallback walks parent components with `openat(O_DIRECTORY|O_NOFOLLOW)` and opens the final file with `O_NOFOLLOW`. Writes create a private temporary file relative to the verified parent descriptor and replace the destination with `renameat`, so parent-path replacement cannot redirect the write outside the project. Absolute paths, parent traversal and symlink components are rejected.
2. **Sensitive file filters for LLM file tools.** The LLM `read_file` and `propose_write_file` tools refuse common credential/configuration paths such as `.env*`, `.git`, `.ssh`, `.aws`, `.gnupg`, `.azure`, `.kube`, private key files and certificate containers. These filters do not replace a project-level secret-management policy.
3. **Human approval for AI writes.** The model can propose a replacement but cannot directly write a file. SyncFlow only performs the write after the user approves it in the UI.
4. **Argument-vector process launch.** `run_command` accepts an executable name and a string array. SyncFlow does not interpolate the model's arguments into a shell command string.
5. **Sandbox fail-closed behavior.** Bubblewrap is the default. It creates private namespaces, disables networking, drops capabilities, keeps system directories read-only, places `/tmp` in a tmpfs and mounts the selected workspace writable at `/workspace`. If bubblewrap is missing or namespace setup fails, there is no unsandboxed command fallback.
6. **Resource limits.** The child process has a CPU time limit, file-descriptor limit, file-size limit, core dumps disabled, bounded captured output and an outer wall-clock timeout.
7. **Incus separation.** The optional Incus backend assumes an instance created and configured separately. SyncFlow does not expose the Incus daemon socket to the LLM worker. Access to that socket is powerful host-level control and must remain outside the model process.
8. **Credentials.** The Gemini key is read from `GEMINI_API_KEY` and is not stored in SQLite or repository files.

## Important limitations

This is a local developer tool, not a hardened multi-tenant execution service. The bubblewrap namespace is not a substitute for a separate unprivileged account, strict seccomp/AppArmor policy, filesystem quotas, a permission broker and hostile-code review. The project workspace is intentionally writable inside the sandbox so build tools and Git can work against the checked-out repository; code running in the sandbox can therefore alter or delete project files. Use a clean Git working tree and retain backups before enabling agent execution against important work.

Local Git operations can use the mounted repository, including `.git`. Host SSH private keys and the host SSH agent socket are not mounted into bubblewrap. Remote pushes should be performed by the user or by a future narrowly scoped host-side Git broker; never mount an unrestricted host credential socket into the LLM sandbox.

In Incus mode, the configured instance must have the project mounted at `/workspace`. SyncFlow does not yet create instances, apply profiles, enforce image policy or provide instance lifecycle controls. Validate the instance's own security profile before use.


## Current hardening notes

- Atomic project-file replacement preserves the existing regular file's permission bits. New files retain the private `0600` mode used by descriptor-relative temporary creation. Ownership, ACLs and extended attributes are not currently preserved.
- Chat/group/draft/message persistence uses checked statements and transactions. The SQLite schema version is recorded in `PRAGMA user_version`; ordered transactional migrations now support schema version 2 and refuse a database with a higher version. Version 2 creates durable `agent_runs`, `run_events` and `command_approvals` tables with constrained status/decision values and unique per-run event sequences/command IDs. `ChatStore` provides persistence operations for these records: run transitions are monotonic, event appends must use the next sequence, and an approval can transition out of `pending` only once. The current in-memory LLM approval path is not yet connected to these APIs, so they must not be treated as an active audit log until that integration and its failure tests are implemented.
- Shell executables are excluded from the default command allowlist. Every `run_command` request now pauses the model tool loop and requires an explicit per-invocation Allow/Deny decision in the native UI. Denied or cancelled requests do not reach `SandboxRunner`. Approval is not remembered across invocations.
