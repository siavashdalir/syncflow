#ifdef NDEBUG
#undef NDEBUG
#endif

#include "syncflow/core/chat_store.hpp"
#include "syncflow/core/command_policy.hpp"
#include "syncflow/core/file_service.hpp"
#include "syncflow/core/sandbox.hpp"
#include "syncflow/editor/editor_document.hpp"
#include "syncflow/editor/scanner.hpp"

#include <algorithm>
#include <chrono>
#include <atomic>
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>
#include <sys/stat.h>
#include <unistd.h>

namespace fs = std::filesystem;
using namespace syncflow;

int main() {
    const std::string sample =
        "<main>\n"
        "<?php function render($name) { return $name; } ?>\n"
        "<script>const answer = api.read.file();</script>\n"
        "<style>.item { color: red; }</style>\n"
        "</main>\n";
    const auto scan = editor::Scanner::scan(sample, "html");
    assert(scan.lineCount == 6);
    assert(!scan.tokens.empty());
    assert(!scan.symbols.empty());
    assert(!scan.folds.empty());
    bool sawPhp=false, sawJs=false, sawCss=false, sawFunction=false;
    for (const auto& t : scan.tokens) {
        sawPhp |= t.language == "php";
        sawJs |= t.language == "js";
        sawCss |= t.language == "css";
        sawFunction |= t.type == "function";
    }
    assert(sawPhp && sawJs && sawCss && sawFunction);

    const auto py = editor::Scanner::scan("def hello():\n    return \"world\"\n", "python");
    assert(py.lineCount == 3);
    assert(!py.tokens.empty());
    assert(!py.folds.empty()); // Python block indentation creates a fold.

    const auto regexScan = editor::Scanner::scan(
        "function parse(value) {\n  return /[{}\\/]+/.test(value);\n}\n", "javascript");
    assert(regexScan.folds.size() == 1); // Regex braces must not be treated as code braces.

    const auto jsonScript = editor::Scanner::scan(
        "<script type=\"application/json\">{\"enabled\":true}</script>\n", "html");
    bool sawJsonContext = false;
    for (const auto& token : jsonScript.tokens) sawJsonContext |= token.language == "json";
    assert(sawJsonContext);

    editor::EditorDocument doc;
    doc.setText("int main() {\n  return 0;\n}\n", "cpp");
    assert(!doc.isDirty());
    doc.setCaret(0);
    doc.insert("// start\n");
    assert(doc.isDirty());
    assert(doc.text().find("// start") == 0);
    doc.undo();
    assert(!doc.isDirty());
    assert(doc.text().find("int main") == 0);
    doc.redo();
    assert(doc.isDirty());
    assert(doc.text().find("// start") == 0);
    doc.markSaved();
    assert(!doc.isDirty());
    const auto savedRevision = doc.stateId();
    doc.markDirty();
    assert(doc.isDirty());
    doc.markSaved();
    assert(!doc.isDirty() && doc.stateId() == savedRevision);
    doc.undo();
    assert(doc.isDirty());
    doc.redo();
    assert(!doc.isDirty());
    doc.undo();
    doc.insert("// branch edit\n");
    assert(doc.isDirty());

    const auto temp = fs::temp_directory_path() / ("syncflow-test-" + std::to_string(::getpid()));
    const auto outside = fs::temp_directory_path() / ("syncflow-outside-" + std::to_string(::getpid()));
    const auto outsideDir = fs::temp_directory_path() / ("syncflow-outside-dir-" + std::to_string(::getpid()));
    fs::remove_all(temp);
    fs::remove_all(outsideDir);
    fs::create_directories(temp);
    fs::create_directories(outsideDir);
    { std::ofstream f(temp / "a.txt"); f << "safe"; }
    { std::ofstream f(outside); f << "outside"; }
    { std::ofstream f(outsideDir / "secret.txt"); f << "outside-secret"; }

    SandboxRunner sandbox;
    const auto rejectedPath = sandbox.run(temp.string(), "/usr/bin/echo", {"must-not-run"});
    assert(rejectedPath.exitCode == -1);
    assert(rejectedPath.standardError.find("not a path") != std::string::npos);

    // The trusted launcher receives a strict environment and bubblewrap is
    // explicitly told to clear the guest environment before setting safe values.
    const auto bwrapStub = temp / "bwrap";
    {
        std::ofstream script(bwrapStub);
        script << "#!/bin/sh\n"
                  "secret=clean\n"
                  "[ \"${GEMINI_API_KEY+x}\" = x ] && secret=leaked\n"
                  "display=clean\n"
                  "[ \"${DISPLAY+x}\" = x ] && display=leaked\n"
                  "clearenv=missing\n"
                  "for arg in \"$@\"; do [ \"$arg\" = --clearenv ] && clearenv=present; done\n"
                  "printf '%s %s %s\\n' \"$secret\" \"$display\" \"$clearenv\"\n";
    }
    assert(::chmod(bwrapStub.c_str(), 0755) == 0);
    const char* oldPathValue = std::getenv("PATH");
    const char* oldKeyValue = std::getenv("GEMINI_API_KEY");
    const char* oldDisplayValue = std::getenv("DISPLAY");
    const char* oldSandboxValue = std::getenv("SYNCFLOW_SANDBOX");
    const std::string oldPath = oldPathValue ? oldPathValue : "";
    const std::string oldKey = oldKeyValue ? oldKeyValue : "";
    const std::string oldDisplay = oldDisplayValue ? oldDisplayValue : "";
    const std::string oldSandbox = oldSandboxValue ? oldSandboxValue : "";
    const bool hadPath = oldPathValue != nullptr, hadKey = oldKeyValue != nullptr;
    const bool hadDisplay = oldDisplayValue != nullptr, hadSandbox = oldSandboxValue != nullptr;
    assert(::setenv("PATH", temp.c_str(), 1) == 0);
    assert(::setenv("GEMINI_API_KEY", "syncflow-test-secret", 1) == 0);
    assert(::setenv("DISPLAY", ":test-secret-display", 1) == 0);
    ::unsetenv("SYNCFLOW_SANDBOX");
    const auto environmentResult = sandbox.run(temp.string(), "pwd", {});
    if (hadPath) ::setenv("PATH", oldPath.c_str(), 1); else ::unsetenv("PATH");
    if (hadKey) ::setenv("GEMINI_API_KEY", oldKey.c_str(), 1); else ::unsetenv("GEMINI_API_KEY");
    if (hadDisplay) ::setenv("DISPLAY", oldDisplay.c_str(), 1); else ::unsetenv("DISPLAY");
    if (hadSandbox) ::setenv("SYNCFLOW_SANDBOX", oldSandbox.c_str(), 1); else ::unsetenv("SYNCFLOW_SANDBOX");
    assert(environmentResult.exitCode == 0);
    assert(environmentResult.standardOutput.find("clean clean present") != std::string::npos);

    // Cancellation must terminate the complete sandbox process group, not
    // merely stop waiting for the launcher process.
    {
        std::ofstream script(bwrapStub);
        script << "#!/bin/sh\n"
                  "sleep 10\n"
                  "printf 'should-not-finish\\n'\n";
    }
    assert(::chmod(bwrapStub.c_str(), 0755) == 0);
    assert(::setenv("PATH", temp.c_str(), 1) == 0);
    ::unsetenv("SYNCFLOW_SANDBOX");
    std::atomic<bool> cancelSandbox{false};
    SandboxResult cancelledResult;
    std::thread sandboxThread([&] {
        cancelledResult = sandbox.run(temp.string(), "pwd", {}, 120000, 64 * 1024, &cancelSandbox);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    cancelSandbox = true;
    sandboxThread.join();
    if (hadPath) ::setenv("PATH", oldPath.c_str(), 1); else ::unsetenv("PATH");
    if (hadSandbox) ::setenv("SYNCFLOW_SANDBOX", oldSandbox.c_str(), 1); else ::unsetenv("SYNCFLOW_SANDBOX");
    assert(cancelledResult.cancelled);

    FileService files(temp);
    std::string error;

    const auto listingRoot = temp / "listing";
    fs::create_directories(listingRoot / "build");
    fs::create_directories(listingRoot / "node_modules");
    fs::create_directories(listingRoot / "private");
    fs::create_directories(listingRoot / "sub");
    { std::ofstream f(listingRoot / ".gitignore"); f << "ignored.txt\nbuild/\n!build/keep.cpp\n"; }
    { std::ofstream f(listingRoot / ".syncflowignore"); f << "private/\n*.tmp\n"; }
    { std::ofstream f(listingRoot / "keep.txt"); f << "keep"; }
    { std::ofstream f(listingRoot / "ignored.txt"); f << "ignored"; }
    { std::ofstream f(listingRoot / "build" / "keep.cpp"); f << "keep"; }
    { std::ofstream f(listingRoot / "build" / "ignored.cpp"); f << "ignored"; }
    { std::ofstream f(listingRoot / "node_modules" / "package.js"); f << "ignored"; }
    { std::ofstream f(listingRoot / "private" / "secret.txt"); f << "ignored"; }
    { std::ofstream f(listingRoot / "scratch.tmp"); f << "ignored"; }
    { std::ofstream f(listingRoot / "sub" / "nested.txt"); f << "nested"; }
    FileService listing(listingRoot);
    bool listingTruncated = false;
    const auto listedFiles = listing.listFiles(&error, &listingTruncated);
    auto listed = [&](const std::string& path) {
        return std::find(listedFiles.begin(), listedFiles.end(), path) != listedFiles.end();
    };
    assert(!listingTruncated);
    assert(listed("keep.txt") && listed("sub/nested.txt"));
    assert(listed("build/keep.cpp"));
    assert(!listed("ignored.txt") && !listed("build/ignored.cpp"));
    assert(!listed("node_modules/package.js") && !listed("private/secret.txt"));
    assert(!listed("scratch.tmp"));
    const auto limitedFiles = listing.listFiles(nullptr, &listingTruncated, 1, 32);
    assert(listingTruncated && limitedFiles.size() <= 1);
    const auto shallowFiles = listing.listFiles(nullptr, &listingTruncated, 10000, 0);
    assert(listingTruncated);
    assert(std::find(shallowFiles.begin(), shallowFiles.end(), "sub/nested.txt") == shallowFiles.end());

    auto contents = files.readFile("a.txt", &error);
    assert(contents && *contents == "safe");
    { std::ofstream binary(temp / "binary.dat", std::ios::binary); binary.write("a\0b", 3); }
    auto rejectedBinary = files.readFile("binary.dat", &error);
    assert(!rejectedBinary && error.find("binary data") != std::string::npos);
    FileReadOptions binaryOverride;
    binaryOverride.maxBytes = 16;
    binaryOverride.allowBinary = true;
    auto allowedBinary = files.readFile("binary.dat", &error, binaryOverride);
    assert(allowedBinary && allowedBinary->size() == 3 && (*allowedBinary)[1] == '\0');
    { std::ofstream large(temp / "large.txt"); large << std::string(256, 'x'); }
    FileReadOptions smallLimit;
    smallLimit.maxBytes = 64;
    assert(!files.readFile("large.txt", &error, smallLimit));
    smallLimit.maxBytes = 512;
    auto allowedLarge = files.readFile("large.txt", &error, smallLimit);
    assert(allowedLarge && allowedLarge->size() == 256);
    assert(!files.readFile("../etc/passwd", &error));
    assert(files.writeFile("b.txt", "updated", &error));
    // Existing executable/source permissions survive atomic replacement.
    { std::ofstream f(temp / "tool.sh"); f << "#!/bin/sh\nexit 0\n"; }
    assert(::chmod((temp / "tool.sh").c_str(), 0755) == 0);
    assert(files.writeFile("tool.sh", "#!/bin/sh\nexit 1\n", &error));
    struct stat toolStat{};
    assert(::stat((temp / "tool.sh").c_str(), &toolStat) == 0);
    assert((toolStat.st_mode & 0777) == 0755);
    // New files remain private by default.
    struct stat newFileStat{};
    assert(::stat((temp / "b.txt").c_str(), &newFileStat) == 0);
    assert((newFileStat.st_mode & 0777) == 0600);
    const auto& allowedPrograms = SandboxRunner::defaultAllowedPrograms();
    assert(std::find(allowedPrograms.begin(), allowedPrograms.end(), "bash") == allowedPrograms.end());
    assert(std::find(allowedPrograms.begin(), allowedPrograms.end(), "sh") == allowedPrograms.end());
    auto updated = files.readFile("b.txt", &error);
    assert(updated && *updated == "updated");
    assert(files.writeFileIfUnchanged("b.txt", "compare-and-swap", "updated", true, &error));
    updated = files.readFile("b.txt", &error);
    assert(updated && *updated == "compare-and-swap");
    assert(!files.writeFileIfUnchanged("b.txt", "stale-overwrite", "updated", true, &error));
    assert(error.find("Proposal is stale") != std::string::npos);
    updated = files.readFile("b.txt", &error);
    assert(updated && *updated == "compare-and-swap");
    assert(files.writeFileIfUnchanged("new-proposal.txt", "created", "", false, &error));
    assert(!files.writeFileIfUnchanged("new-proposal.txt", "overwritten", "", false, &error));
    assert(error.find("Proposal is stale") != std::string::npos);
    std::error_code symlinkError;
    fs::create_symlink(outside, temp / "escape.txt", symlinkError);
    if (!symlinkError) assert(!files.readFile("escape.txt", &error));
    // Parent-directory symlinks must be rejected by descriptor-anchored I/O too.
    fs::create_directory_symlink(outsideDir, temp / "linked-dir", symlinkError);
    if (!symlinkError) {
        assert(!files.readFile("linked-dir/secret.txt", &error));
        assert(!files.writeFile("linked-dir/created.txt", "must-not-escape", &error));
        assert(!fs::exists(outsideDir / "created.txt"));
    }

    // Race path resolution against repeated symlink substitution. Operations
    // may fail while the link is present, but must never read/write its target.
    const auto raceDir = temp / "race-dir";
    const auto raceReal = temp / "race-real";
    fs::create_directories(raceDir);
    { std::ofstream f(raceDir / "target.txt"); f << "inside"; }
    { std::ofstream f(outsideDir / "target.txt"); f << "outside"; }
    std::atomic<bool> escapedContent{false};
    std::thread toggler([&] {
        for (int i = 0; i < 300; ++i) {
            std::error_code ec;
            fs::rename(raceDir, raceReal, ec);
            if (ec) continue;
            fs::create_directory_symlink(outsideDir, raceDir, ec);
            if (!ec) {
                std::string localError;
                auto observed = files.readFile("race-dir/target.txt", &localError);
                if (observed && *observed == "outside") escapedContent = true;
                files.writeFile("race-dir/target.txt", "must-not-escape", &localError);
                fs::remove(raceDir, ec);
            }
            fs::rename(raceReal, raceDir, ec);
        }
    });
    std::thread racer([&] {
        for (int i = 0; i < 600; ++i) {
            std::string localError;
            files.writeFile("race-dir/target.txt", "inside-update", &localError);
            auto observed = files.readFile("race-dir/target.txt", &localError);
            if (observed && *observed == "outside") escapedContent = true;
        }
    });
    toggler.join();
    racer.join();
    assert(!escapedContent.load());
    { std::ifstream f(outsideDir / "target.txt"); std::string value; f >> value; assert(value == "outside"); }

    sqlite3* rawDb = nullptr;
    sqlite3_stmt* schemaVersion = nullptr;
    ChatStore store;
    const auto dbPath = (temp / "history.sqlite").string();
    fs::remove(dbPath);
    fs::remove(dbPath + "-wal");
    fs::remove(dbPath + "-shm");
    if (!store.open(dbPath, &error)) { std::cerr << "ChatStore open failed: " << error << "\\n"; assert(false); }
    // Fresh databases are migrated through the ordered v1 and v2 migrations.
    assert(sqlite3_open(dbPath.c_str(), &rawDb) == SQLITE_OK);
    assert(sqlite3_prepare_v2(rawDb, "PRAGMA user_version", -1, &schemaVersion, nullptr) == SQLITE_OK);
    assert(sqlite3_step(schemaVersion) == SQLITE_ROW);
    assert(sqlite3_column_int(schemaVersion, 0) == 10);
    sqlite3_finalize(schemaVersion);
    const char* durableTables[] = {"agent_runs", "run_events", "command_approvals"};
    for (const char* table : durableTables) {
        sqlite3_stmt* tableQuery = nullptr;
        assert(sqlite3_prepare_v2(rawDb,
            "SELECT count(*) FROM sqlite_master WHERE type='table' AND name=?",
            -1, &tableQuery, nullptr) == SQLITE_OK);
        assert(sqlite3_bind_text(tableQuery, 1, table, -1, SQLITE_STATIC) == SQLITE_OK);
        assert(sqlite3_step(tableQuery) == SQLITE_ROW);
        assert(sqlite3_column_int(tableQuery, 0) == 1);
        sqlite3_finalize(tableQuery);
    }
    sqlite3_close(rawDb);
    rawDb = nullptr;

    ChatGroup group;
    group.id = "g1";
    group.name = "Test group";
    group.expanded = true;
    Chat chat;
    chat.id = "c1";
    chat.groupId = group.id;
    chat.title = "Test chat";
    chat.draft = "unfinished prompt";
    chat.attachedFiles = {"a.txt", "b.txt"};
    group.chats.push_back(chat);
    assert(store.saveGroup(group, &error));
    assert(store.saveChat(chat, &error));
    ChatMessage message;
    message.role = "user";
    message.text = "inspect this file";
    message.attachedFiles = {"a.txt"};
    message.createdAt = 1;
    assert(store.appendMessage(chat.id, message, &error));
    auto groups = store.loadGroups(&error);
    assert(groups.size() == 1);
    assert(groups.front().chats.size() == 1);
    assert(groups.front().chats.front().draft == "unfinished prompt");
    assert(groups.front().chats.front().attachedFiles.size() == 2);
    assert(groups.front().chats.front().messages.size() == 1);
    assert(groups.front().chats.front().messages.front().text == "inspect this file");

    AgentRunRecord run;
    run.id = "run-1";
    run.chatId = chat.id;
    run.projectId = "default";
    run.modelAlias = "hydrogen";
    run.startedAt = 100;
    assert(store.createRun(run, &error));
    RunEventRecord event;
    event.runId = run.id;
    event.sequence = 0;
    event.eventType = "run_started";
    event.payload = "{}";
    event.createdAt = 100;
    assert(store.appendRunEvent(event, &error));
    event.sequence = 1;
    event.eventType = "assistant_progress";
    event.payload = "Working";
    event.createdAt = 101;
    assert(store.appendRunEvent(event, &error));
    assert(!store.appendRunEvent(event, &error)); // Events must append at the next sequence.
    auto events = store.loadRunEvents(run.id, &error);
    assert(events.size() == 2);
    assert(events[0].sequence == 0 && events[0].eventType == "run_started");
    assert(events[1].sequence == 1 && events[1].payload == "Working");

    CommandApprovalRecord approval;
    approval.id = "approval-1";
    approval.runId = run.id;
    approval.commandId = 7;
    approval.program = "cmake";
    approval.argumentsJson = "[\"--build\",\"build\"]";
    approval.workingDirectory = "/workspace";
    approval.sandboxProfile = "build-test";
    approval.requestedAt = 102;
    approval.riskLevel = "critical";
    approval.riskReasons = "May discard local changes\\nMay access remote repository";
    approval.destructive = true;
    approval.networkCapable = true;
    assert(store.createCommandApproval(approval, &error));
    auto approvals = store.loadCommandApprovals(run.id, &error);
    assert(approvals.size() == 1);
    assert(approvals.front().decision == "pending");
    assert(approvals.front().program == "cmake");
    assert(approvals.front().riskLevel == "critical");
    assert(approvals.front().destructive && approvals.front().networkCapable);
    assert(approvals.front().riskReasons.find("remote repository") != std::string::npos);
    assert(approvals.front().argumentsJson == "[\"--build\",\"build\"]");
    assert(store.resolveCommandApproval(approval.id, "allowed", 103, &error));
    assert(!store.resolveCommandApproval(approval.id, "denied", 104, &error));
    approvals = store.loadCommandApprovals(run.id, &error);
    assert(approvals.size() == 1 && approvals.front().decision == "allowed");
    assert(approvals.front().executionStatus == "running");
    assert(approvals.front().decidedAt == 103);
    assert(store.completeCommandExecution(approval.id, 0, false, false, "build complete", "warning",
                                          105, &error));
    assert(!store.completeCommandExecution(approval.id, 1, false, false, "duplicate", "", 106, &error));
    approvals = store.loadCommandApprovals(run.id, &error);
    assert(approvals.size() == 1 && approvals.front().executionStatus == "completed");
    assert(approvals.front().exitCode == 0 && !approvals.front().timedOut);
    assert(approvals.front().standardOutput == "build complete");
    assert(approvals.front().standardError == "warning");
    assert(approvals.front().completedAt == 105);

    CommandApprovalRecord deniedApproval;
    deniedApproval.id = "approval-denied";
    deniedApproval.runId = run.id;
    deniedApproval.commandId = 8;
    deniedApproval.program = "rm";
    deniedApproval.requestedAt = 106;
    assert(store.createCommandApproval(deniedApproval, &error));
    assert(store.resolveCommandApproval(deniedApproval.id, "denied", 107, &error));
    approvals = store.loadCommandApprovals(run.id, &error);
    assert(approvals.size() == 2);
    assert(approvals[1].executionStatus == "denied");
    CommandApprovalRecord timedApproval;
    timedApproval.id = "approval-timeout";
    timedApproval.runId = run.id;
    timedApproval.commandId = 9;
    timedApproval.program = "ctest";
    timedApproval.requestedAt = 108;
    assert(store.createCommandApproval(timedApproval, &error));
    assert(store.resolveCommandApproval(timedApproval.id, "allowed", 109, &error));
    assert(store.completeCommandExecution(timedApproval.id, 137, true, false, "partial output",
                                          "time limit reached", 110, &error));
    approvals = store.loadCommandApprovals(run.id, &error);
    assert(approvals.size() == 3);
    assert(approvals[2].executionStatus == "timed_out" && approvals[2].timedOut);
    assert(approvals[2].standardOutput == "partial output");
    CommandApprovalRecord cancelledApproval;
    cancelledApproval.id = "approval-cancelled";
    cancelledApproval.runId = run.id;
    cancelledApproval.commandId = 10;
    cancelledApproval.program = "make";
    cancelledApproval.requestedAt = 111;
    assert(store.createCommandApproval(cancelledApproval, &error));
    assert(store.resolveCommandApproval(cancelledApproval.id, "allowed", 112, &error));
    assert(store.completeCommandExecution(cancelledApproval.id, -1, false, true, "partial",
                                          "cancelled by user", 113, &error));
    approvals = store.loadCommandApprovals(run.id, &error);
    assert(approvals.size() == 4);
    assert(approvals[3].executionStatus == "cancelled");
    assert(store.updateRun(run.id, "running", 103, "", &error));
    assert(store.updateRun(run.id, "completed", 104, "", &error));
    assert(!store.updateRun(run.id, "running", 105, "", &error)); // Terminal runs cannot restart.
    assert(!store.updateRun(run.id, "unknown", 105, "", &error));
    auto savedRun = store.loadRun(run.id, &error);
    assert(savedRun && savedRun->status == "completed");
    assert(savedRun->chatId == chat.id && savedRun->projectId == "default");
    assert(savedRun->finishedAt == 104);
    assert(!store.loadRun("missing-run", &error));

    AgentRunRecord interruptedRun;
    interruptedRun.id = "run-interrupted";
    interruptedRun.chatId = chat.id;
    interruptedRun.startedAt = 200;
    assert(store.createRun(interruptedRun, &error));
    RunEventRecord interruptedStart;
    interruptedStart.runId = interruptedRun.id;
    interruptedStart.sequence = 0;
    interruptedStart.eventType = "run_started";
    interruptedStart.payload = "{}";
    interruptedStart.createdAt = 200;
    assert(store.appendRunEvent(interruptedStart, &error));
    assert(store.updateRun(interruptedRun.id, "running", 0, "", &error));

    CommandApprovalRecord pendingRecovery;
    pendingRecovery.id = "approval-pending-recovery";
    pendingRecovery.runId = interruptedRun.id;
    pendingRecovery.commandId = 11;
    pendingRecovery.program = "cmake";
    pendingRecovery.requestedAt = 201;
    assert(store.createCommandApproval(pendingRecovery, &error));

    CommandApprovalRecord runningRecovery;
    runningRecovery.id = "approval-running-recovery";
    runningRecovery.runId = interruptedRun.id;
    runningRecovery.commandId = 12;
    runningRecovery.program = "make";
    runningRecovery.requestedAt = 202;
    assert(store.createCommandApproval(runningRecovery, &error));
    assert(store.resolveCommandApproval(runningRecovery.id, "allowed", 203, &error));

    RecoverySummary recovery;
    assert(store.recoverInterruptedState(&recovery, &error));
    assert(recovery.interruptedRuns == 1);
    assert(recovery.cancelledApprovals == 1);
    assert(recovery.unknownCommandResults == 1);
    savedRun = store.loadRun(interruptedRun.id, &error);
    assert(savedRun && savedRun->status == "failed");
    auto recoveredApprovals = store.loadCommandApprovals(interruptedRun.id, &error);
    assert(recoveredApprovals.size() == 2);
    assert(recoveredApprovals[0].decision == "cancelled");
    assert(recoveredApprovals[0].executionStatus == "cancelled");
    assert(recoveredApprovals[1].decision == "allowed");
    assert(recoveredApprovals[1].executionStatus == "unknown");
    assert(recoveredApprovals[1].standardError.find("unavailable") != std::string::npos);
    auto recoveryEvents = store.loadRunEvents(interruptedRun.id, &error);
    assert(recoveryEvents.size() == 4);
    assert(recoveryEvents.back().eventType == "run_interrupted_on_recovery");
    RecoverySummary secondRecovery;
    assert(store.recoverInterruptedState(&secondRecovery, &error));
    assert(secondRecovery.interruptedRuns == 0);
    assert(secondRecovery.cancelledApprovals == 0);
    assert(secondRecovery.unknownCommandResults == 0);
    store.close();

    // Force attachment writes to fail and verify that the parent row changes roll back.
    assert(sqlite3_open(dbPath.c_str(), &rawDb) == SQLITE_OK);
    assert(sqlite3_exec(rawDb,
        "CREATE TRIGGER reject_chat_file BEFORE INSERT ON chat_files "
        "BEGIN SELECT RAISE(ABORT,'forced attachment failure'); END;",
        nullptr, nullptr, nullptr) == SQLITE_OK);
    assert(sqlite3_exec(rawDb,
        "CREATE TRIGGER reject_tool_call BEFORE INSERT ON message_tool_calls "
        "BEGIN SELECT RAISE(ABORT,'forced tool-call failure'); END;",
        nullptr, nullptr, nullptr) == SQLITE_OK);
    sqlite3_close(rawDb);

    assert(store.open(dbPath, &error));
    Chat changedChat = chat;
    changedChat.title = "must roll back";
    changedChat.attachedFiles = {"forced.txt"};
    assert(!store.saveChat(changedChat, &error));
    groups = store.loadGroups(&error);
    assert(groups.size() == 1 && groups.front().chats.size() == 1);
    assert(groups.front().chats.front().title == "Test chat");
    assert(groups.front().chats.front().attachedFiles.size() == 2);

    ChatMessage rejectedMessage;
    rejectedMessage.role = "assistant";
    rejectedMessage.text = "must roll back";
    rejectedMessage.toolCalls = {"run_command"};
    assert(!store.appendMessage(chat.id, rejectedMessage, &error));
    groups = store.loadGroups(&error);
    assert(groups.size() == 1 && groups.front().chats.front().messages.size() == 1);
    store.close();

    assert(sqlite3_open(dbPath.c_str(), &rawDb) == SQLITE_OK);
    assert(sqlite3_exec(rawDb, "DROP TRIGGER reject_chat_file; DROP TRIGGER reject_tool_call;",
                        nullptr, nullptr, nullptr) == SQLITE_OK);
    sqlite3_close(rawDb);

    fs::remove_all(temp);
    fs::remove_all(outsideDir);
    fs::remove(outside);

    // Chats, runs and command approvals are isolated by stable project identity.
    const auto projectDbPath = (fs::temp_directory_path() /
        ("syncflow-projects-" + std::to_string(::getpid()) + ".sqlite")).string();
    fs::remove(projectDbPath);
    const auto freshTrustDbPath = (fs::temp_directory_path() /
        ("syncflow-fresh-trust-" + std::to_string(::getpid()) + ".sqlite")).string();
    fs::remove(freshTrustDbPath);
    ChatStore freshTrustStore;
    assert(freshTrustStore.open(freshTrustDbPath, &error));
    std::string freshProjectId;
    assert(freshTrustStore.ensureProject("/workspace/fresh-project", &freshProjectId, &error));
    assert(!freshTrustStore.activeProjectTrusted());
    freshTrustStore.close();
    fs::remove(freshTrustDbPath);

    ChatStore projectStore;
    assert(projectStore.open(projectDbPath, &error));
    assert(projectStore.activeProjectTrusted());
    ChatGroup legacyGroup;
    legacyGroup.id = "legacy-group";
    legacyGroup.name = "Legacy workspace";
    Chat legacyChat;
    legacyChat.id = "legacy-chat";
    legacyChat.groupId = legacyGroup.id;
    legacyChat.title = "Legacy chat";
    legacyGroup.chats.push_back(legacyChat);
    assert(projectStore.saveGroup(legacyGroup, &error));
    ProjectEditorState legacyDefaultEditor;
    legacyDefaultEditor.activeFile = "legacy.cpp";
    legacyDefaultEditor.caretOffset = 42;
    assert(projectStore.saveEditorState(legacyDefaultEditor, &error));

    std::string alphaProject, betaProject;
    assert(projectStore.ensureProject("/workspace/project-alpha", &alphaProject, &error));
    assert(alphaProject != "default");
    assert(!projectStore.activeProjectTrusted());
    auto adoptedLegacyEditorState = projectStore.loadEditorState(&error);
    assert(adoptedLegacyEditorState && adoptedLegacyEditorState->activeFile == "legacy.cpp" &&
           adoptedLegacyEditorState->caretOffset == 42);
    assert(projectStore.setActiveProjectTrusted(true, &error));
    assert(projectStore.activeProjectTrusted());
    auto recentProjects = projectStore.listProjects(&error);
    assert(recentProjects.size() == 1);
    assert(recentProjects.front().second == "/workspace/project-alpha");
    auto alphaGroups = projectStore.loadGroups(&error);
    assert(alphaGroups.size() == 1 && alphaGroups[0].chats.size() == 1);
    ProjectEditorState alphaEditorState;
    alphaEditorState.activeFile = "src/main.cpp";
    alphaEditorState.caretOffset = 123;
    alphaEditorState.scrollLine = 7;
    assert(projectStore.saveEditorState(alphaEditorState, &error));
    auto loadedAlphaEditorState = projectStore.loadEditorState(&error);
    assert(loadedAlphaEditorState && loadedAlphaEditorState->activeFile == "src/main.cpp" &&
           loadedAlphaEditorState->caretOffset == 123 && loadedAlphaEditorState->scrollLine == 7);
    ProjectSettings alphaSettings;
    alphaSettings.modelAlias = "carbon";
    alphaSettings.thinkLevel = "high";
    assert(projectStore.saveProjectSettings(alphaSettings, &error));
    auto loadedAlphaSettings = projectStore.loadProjectSettings(&error);
    assert(loadedAlphaSettings && loadedAlphaSettings->modelAlias == "carbon" &&
           loadedAlphaSettings->thinkLevel == "high");
    assert(projectStore.saveEditorRecovery("src/main.cpp", "int main(){return 1;}\\n",
                                           "int main(){return 0;}\\n", true, &error));
    auto alphaRecovery = projectStore.loadEditorRecovery(&error);
    assert(alphaRecovery && alphaRecovery->filePath == "src/main.cpp");
    assert(alphaRecovery->bufferContent == "int main(){return 1;}\\n");
    assert(alphaRecovery->baseContent == "int main(){return 0;}\\n");
    assert(alphaRecovery->baseExisted);

    AgentRunRecord alphaRun;
    alphaRun.id = "run-alpha";
    alphaRun.chatId = "legacy-chat";
    alphaRun.modelAlias = "hydrogen";
    alphaRun.status = "running";
    assert(projectStore.createRun(alphaRun, &error));
    RunEventRecord alphaEvent;
    alphaEvent.runId = alphaRun.id;
    alphaEvent.sequence = 0;
    alphaEvent.eventType = "run_started";
    alphaEvent.payload = "alpha";
    assert(projectStore.appendRunEvent(alphaEvent, &error));
    CommandApprovalRecord alphaApproval;
    alphaApproval.id = "approval-alpha";
    alphaApproval.runId = alphaRun.id;
    alphaApproval.commandId = 0;
    alphaApproval.program = "make";
    assert(projectStore.createCommandApproval(alphaApproval, &error));
    WriteProposalRecord alphaProposal;
    alphaProposal.id = "proposal-alpha";
    alphaProposal.runId = "run-alpha";
    alphaProposal.chatId = "legacy-chat";
    alphaProposal.filePath = "src/main.cpp";
    alphaProposal.proposedContent = "int main(){return 1;}\\n";
    alphaProposal.baseContent = "int main(){return 0;}\\n";
    alphaProposal.baseExisted = true;
    alphaProposal.reason = "Fix return value";
    assert(projectStore.createWriteProposal(alphaProposal, &error));
    auto alphaProposals = projectStore.loadPendingWriteProposals(&error);
    assert(alphaProposals.size() == 1 && alphaProposals[0].id == "proposal-alpha");

    assert(projectStore.ensureProject("/workspace/project-beta", &betaProject, &error));
    assert(betaProject != alphaProject);
    assert(!projectStore.activeProjectTrusted());
    assert(!projectStore.loadEditorState(&error));
    assert(!projectStore.loadProjectSettings(&error));
    ProjectSettings betaSettings;
    betaSettings.modelAlias = "neon";
    betaSettings.thinkLevel = "low";
    assert(projectStore.saveProjectSettings(betaSettings, &error));
    ProjectEditorState betaEditorState;
    betaEditorState.activeFile = "notes.txt";
    betaEditorState.caretOffset = 4;
    assert(projectStore.saveEditorState(betaEditorState, &error));
    recentProjects = projectStore.listProjects(&error);
    assert(recentProjects.size() == 2);
    assert(recentProjects.front().second == "/workspace/project-beta");
    assert(projectStore.loadGroups(&error).empty());
    assert(!projectStore.loadEditorRecovery(&error));
    assert(projectStore.saveEditorRecovery("notes.txt", "recovered", "", false, &error));
    auto betaRecovery = projectStore.loadEditorRecovery(&error);
    assert(betaRecovery && !betaRecovery->baseExisted && betaRecovery->bufferContent == "recovered");
    assert(!projectStore.loadRun("run-alpha", &error));
    assert(projectStore.loadRunEvents("run-alpha", &error).empty());
    assert(projectStore.loadCommandApprovals("run-alpha", &error).empty());
    assert(projectStore.loadPendingWriteProposals(&error).empty());
    assert(!projectStore.resolveWriteProposal("proposal-alpha", "approved", &error));
    assert(!projectStore.resolveCommandApproval("approval-alpha", "allowed", 300, &error));
    assert(!projectStore.saveDraft("legacy-chat", "cross-project", {}, &error));
    ChatMessage crossProjectMessage;
    crossProjectMessage.role = "user";
    crossProjectMessage.text = "must not cross projects";
    assert(!projectStore.appendMessage("legacy-chat", crossProjectMessage, &error));

    ChatGroup betaGroup;
    betaGroup.id = "beta-group";
    betaGroup.name = "Beta workspace";
    Chat betaChat;
    betaChat.id = "beta-chat";
    betaChat.groupId = betaGroup.id;
    betaChat.title = "Beta chat";
    betaGroup.chats.push_back(betaChat);
    assert(projectStore.saveGroup(betaGroup, &error));
    AgentRunRecord betaRun;
    betaRun.id = "run-beta";
    betaRun.chatId = "beta-chat";
    betaRun.modelAlias = "hydrogen";
    assert(projectStore.createRun(betaRun, &error));
    assert(projectStore.loadRun("run-beta", &error));
    WriteProposalRecord betaProposal;
    betaProposal.id = "proposal-beta";
    betaProposal.runId = "run-beta";
    betaProposal.chatId = "beta-chat";
    betaProposal.filePath = "notes.txt";
    betaProposal.proposedContent = "new";
    betaProposal.baseContent = "";
    betaProposal.baseExisted = false;
    assert(projectStore.createWriteProposal(betaProposal, &error));
    assert(projectStore.loadPendingWriteProposals(&error).size() == 1);
    assert(projectStore.resolveWriteProposal("proposal-beta", "rejected", &error));
    assert(projectStore.loadPendingWriteProposals(&error).empty());

    std::string alphaAgain;
    assert(projectStore.ensureProject("/workspace/project-alpha", &alphaAgain, &error));
    assert(alphaAgain == alphaProject);
    assert(projectStore.activeProjectTrusted());
    loadedAlphaEditorState = projectStore.loadEditorState(&error);
    assert(loadedAlphaEditorState && loadedAlphaEditorState->activeFile == "src/main.cpp" &&
           loadedAlphaEditorState->caretOffset == 123);
    loadedAlphaSettings = projectStore.loadProjectSettings(&error);
    assert(loadedAlphaSettings && loadedAlphaSettings->modelAlias == "carbon" &&
           loadedAlphaSettings->thinkLevel == "high");
    recentProjects = projectStore.listProjects(&error);
    assert(recentProjects.size() == 2);
    assert(recentProjects.front().second == "/workspace/project-alpha");
    alphaGroups = projectStore.loadGroups(&error);
    assert(alphaGroups.size() == 1 && alphaGroups[0].id == "legacy-group");
    assert(projectStore.loadRun("run-alpha", &error));
    alphaRecovery = projectStore.loadEditorRecovery(&error);
    assert(alphaRecovery && alphaRecovery->filePath == "src/main.cpp");
    assert(projectStore.clearEditorRecovery(&error));
    assert(!projectStore.loadEditorRecovery(&error));
    const std::string oversizedRecovery(16 * 1024 * 1024 + 1, 'x');
    assert(!projectStore.saveEditorRecovery("large.txt", oversizedRecovery, "", true, &error));
    assert(error.find("16 MiB") != std::string::npos);
    assert(projectStore.loadRunEvents("run-alpha", &error).size() == 1);
    assert(projectStore.loadCommandApprovals("run-alpha", &error).size() == 1);
    alphaProposals = projectStore.loadPendingWriteProposals(&error);
    assert(alphaProposals.size() == 1 && alphaProposals[0].id == "proposal-alpha");
    assert(projectStore.resolveWriteProposal("proposal-alpha", "approved", &error));
    assert(projectStore.resolveWriteProposal("proposal-alpha", "applied", &error));
    assert(projectStore.loadPendingWriteProposals(&error).empty());
    assert(projectStore.relinkProject("/workspace/project-alpha", "/workspace/project-alpha-moved", &error));
    std::string movedProjectId;
    assert(projectStore.ensureProject("/workspace/project-alpha-moved", &movedProjectId, &error));
    assert(movedProjectId == alphaProject);
    assert(projectStore.activeProjectTrusted());
    assert(projectStore.loadGroups(&error).size() == 1);
    std::string emptyDestinationId;
    assert(projectStore.ensureProject("/workspace/project-alpha-destination", &emptyDestinationId, &error));
    assert(!projectStore.activeProjectTrusted());
    ProjectSettings defaultDestinationSettings;
    assert(projectStore.saveProjectSettings(defaultDestinationSettings, &error));
    assert(projectStore.relinkProject("/workspace/project-alpha-moved", "/workspace/project-alpha-destination", &error));
    assert(projectStore.ensureProject("/workspace/project-alpha-destination", &movedProjectId, &error));
    assert(movedProjectId == alphaProject);
    assert(projectStore.activeProjectTrusted());
    assert(projectStore.loadGroups(&error).size() == 1);
    loadedAlphaEditorState = projectStore.loadEditorState(&error);
    assert(loadedAlphaEditorState && loadedAlphaEditorState->activeFile == "src/main.cpp");
    loadedAlphaSettings = projectStore.loadProjectSettings(&error);
    assert(loadedAlphaSettings && loadedAlphaSettings->modelAlias == "carbon");
    assert(!projectStore.relinkProject("/workspace/project-alpha-destination", "/workspace/project-beta", &error));
    std::string customDestinationId;
    assert(projectStore.ensureProject("/workspace/project-custom-settings", &customDestinationId, &error));
    ProjectSettings customDestinationSettings;
    customDestinationSettings.modelAlias = "carbon";
    customDestinationSettings.thinkLevel = "high";
    assert(projectStore.saveProjectSettings(customDestinationSettings, &error));
    assert(!projectStore.relinkProject("/workspace/project-alpha-destination", "/workspace/project-custom-settings", &error));
    assert(projectStore.ensureProject("/workspace/project-alpha-destination", &alphaAgain, &error));
    assert(alphaAgain == alphaProject);
    WriteProposalRecord interruptedProposal;
    interruptedProposal.id = "proposal-interrupted";
    interruptedProposal.runId = "run-alpha";
    interruptedProposal.chatId = "legacy-chat";
    interruptedProposal.filePath = "src/other.cpp";
    interruptedProposal.proposedContent = "new";
    interruptedProposal.baseContent = "old";
    assert(projectStore.createWriteProposal(interruptedProposal, &error));
    assert(projectStore.resolveWriteProposal("proposal-interrupted", "approved", &error));
    RecoverySummary proposalRecovery;
    assert(projectStore.recoverInterruptedState(&proposalRecovery, &error));
    assert(proposalRecovery.unknownWriteProposals == 1);
    assert(projectStore.loadPendingWriteProposals(&error).empty());
    projectStore.close();
    fs::remove(projectDbPath);

    // A database already at v1 must be upgraded through all ordered migrations.
    const auto v1Path = (fs::temp_directory_path() /
        ("syncflow-v1-" + std::to_string(::getpid()) + ".sqlite")).string();
    fs::remove(v1Path);
    assert(sqlite3_open(v1Path.c_str(), &rawDb) == SQLITE_OK);
    assert(sqlite3_exec(rawDb,
        "CREATE TABLE chat_groups(id TEXT PRIMARY KEY,name TEXT NOT NULL,is_expanded INTEGER NOT NULL DEFAULT 0,created_at INTEGER NOT NULL);"
        "CREATE TABLE chats(id TEXT PRIMARY KEY,group_id TEXT NOT NULL,title TEXT NOT NULL,draft TEXT NOT NULL DEFAULT '',updated_at INTEGER NOT NULL);"
        "CREATE TABLE editor_state(file_path TEXT PRIMARY KEY,caret_start INTEGER NOT NULL DEFAULT 0,caret_end INTEGER NOT NULL DEFAULT 0,folds TEXT NOT NULL DEFAULT '',updated_at INTEGER NOT NULL);"
        "INSERT INTO editor_state(file_path,caret_start,caret_end,folds,updated_at) VALUES('legacy.cpp',1,42,'',100);"
        "PRAGMA user_version=1;",
        nullptr, nullptr, nullptr) == SQLITE_OK);
    sqlite3_close(rawDb);
    rawDb = nullptr;
    ChatStore migrated;
    assert(migrated.open(v1Path, &error));
    auto migratedEditorState = migrated.loadEditorState(&error);
    assert(migratedEditorState && migratedEditorState->activeFile == "legacy.cpp" &&
           migratedEditorState->caretOffset == 42);
    migrated.close();
    assert(sqlite3_open(v1Path.c_str(), &rawDb) == SQLITE_OK);
    assert(sqlite3_prepare_v2(rawDb, "PRAGMA user_version", -1, &schemaVersion, nullptr) == SQLITE_OK);
    assert(sqlite3_step(schemaVersion) == SQLITE_ROW);
    assert(sqlite3_column_int(schemaVersion, 0) == 10);
    sqlite3_finalize(schemaVersion);
    sqlite3_close(rawDb);
    rawDb = nullptr;
    fs::remove(v1Path);

    // A v2 database receives risk metadata and execution-result migrations.
    const auto v2Path = (fs::temp_directory_path() /
        ("syncflow-v2-" + std::to_string(::getpid()) + ".sqlite")).string();
    fs::remove(v2Path);
    assert(sqlite3_open(v2Path.c_str(), &rawDb) == SQLITE_OK);
    assert(sqlite3_exec(rawDb,
        "CREATE TABLE chat_groups(id TEXT PRIMARY KEY,name TEXT NOT NULL,is_expanded INTEGER NOT NULL DEFAULT 0,created_at INTEGER NOT NULL);"
        "CREATE TABLE chats(id TEXT PRIMARY KEY,group_id TEXT NOT NULL,title TEXT NOT NULL,draft TEXT NOT NULL DEFAULT '',updated_at INTEGER NOT NULL);"
        "CREATE TABLE agent_runs(id TEXT PRIMARY KEY,project_id TEXT NOT NULL DEFAULT '',started_at INTEGER NOT NULL);"
        "CREATE TABLE command_approvals(id TEXT PRIMARY KEY,decision TEXT NOT NULL DEFAULT 'pending');"
        "PRAGMA user_version=2;",
        nullptr, nullptr, nullptr) == SQLITE_OK);
    sqlite3_close(rawDb);
    rawDb = nullptr;
    ChatStore upgradedV2;
    assert(upgradedV2.open(v2Path, &error));
    upgradedV2.close();
    assert(sqlite3_open(v2Path.c_str(), &rawDb) == SQLITE_OK);
    assert(sqlite3_prepare_v2(rawDb, "PRAGMA user_version", -1, &schemaVersion, nullptr) == SQLITE_OK);
    assert(sqlite3_step(schemaVersion) == SQLITE_ROW);
    assert(sqlite3_column_int(schemaVersion, 0) == 10);
    sqlite3_finalize(schemaVersion);
    sqlite3_stmt* riskColumn = nullptr;
    assert(sqlite3_prepare_v2(rawDb,
        "SELECT count(*) FROM pragma_table_info('command_approvals') WHERE name='risk_level'",
        -1, &riskColumn, nullptr) == SQLITE_OK);
    assert(sqlite3_step(riskColumn) == SQLITE_ROW);
    assert(sqlite3_column_int(riskColumn, 0) == 1);
    sqlite3_finalize(riskColumn);
    sqlite3_close(rawDb);
    rawDb = nullptr;
    fs::remove(v2Path);

    // A v3 database receives execution outcome columns without losing prior decisions.
    const auto v3Path = (fs::temp_directory_path() /
        ("syncflow-v3-" + std::to_string(::getpid()) + ".sqlite")).string();
    fs::remove(v3Path);
    assert(sqlite3_open(v3Path.c_str(), &rawDb) == SQLITE_OK);
    assert(sqlite3_exec(rawDb,
        "CREATE TABLE chat_groups(id TEXT PRIMARY KEY,name TEXT NOT NULL,is_expanded INTEGER NOT NULL DEFAULT 0,created_at INTEGER NOT NULL);"
        "CREATE TABLE chats(id TEXT PRIMARY KEY,group_id TEXT NOT NULL,title TEXT NOT NULL,draft TEXT NOT NULL DEFAULT '',updated_at INTEGER NOT NULL);"
        "CREATE TABLE agent_runs(id TEXT PRIMARY KEY,project_id TEXT NOT NULL DEFAULT '',started_at INTEGER NOT NULL);"
        "CREATE TABLE command_approvals(id TEXT PRIMARY KEY,decision TEXT NOT NULL);"
        "PRAGMA user_version=3;",
        nullptr, nullptr, nullptr) == SQLITE_OK);
    sqlite3_close(rawDb);
    rawDb = nullptr;
    ChatStore upgradedV3;
    assert(upgradedV3.open(v3Path, &error));
    upgradedV3.close();
    assert(sqlite3_open(v3Path.c_str(), &rawDb) == SQLITE_OK);
    assert(sqlite3_prepare_v2(rawDb, "PRAGMA user_version", -1, &schemaVersion, nullptr) == SQLITE_OK);
    assert(sqlite3_step(schemaVersion) == SQLITE_ROW);
    assert(sqlite3_column_int(schemaVersion, 0) == 10);
    sqlite3_finalize(schemaVersion);
    sqlite3_stmt* executionColumn = nullptr;
    assert(sqlite3_prepare_v2(rawDb,
        "SELECT count(*) FROM pragma_table_info('command_approvals') WHERE name='execution_status'",
        -1, &executionColumn, nullptr) == SQLITE_OK);
    assert(sqlite3_step(executionColumn) == SQLITE_ROW);
    assert(sqlite3_column_int(executionColumn, 0) == 1);
    sqlite3_finalize(executionColumn);
    sqlite3_stmt* projectTable = nullptr;
    assert(sqlite3_prepare_v2(rawDb,
        "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='projects'",
        -1, &projectTable, nullptr) == SQLITE_OK);
    assert(sqlite3_step(projectTable) == SQLITE_ROW);
    assert(sqlite3_column_int(projectTable, 0) == 1);
    sqlite3_finalize(projectTable);
    sqlite3_stmt* recoveryTable = nullptr;
    assert(sqlite3_prepare_v2(rawDb,
        "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='editor_recovery'",
        -1, &recoveryTable, nullptr) == SQLITE_OK);
    assert(sqlite3_step(recoveryTable) == SQLITE_ROW);
    assert(sqlite3_column_int(recoveryTable, 0) == 1);
    sqlite3_finalize(recoveryTable);
    sqlite3_stmt* proposalTable = nullptr;
    assert(sqlite3_prepare_v2(rawDb,
        "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='write_proposals'",
        -1, &proposalTable, nullptr) == SQLITE_OK);
    assert(sqlite3_step(proposalTable) == SQLITE_ROW);
    assert(sqlite3_column_int(proposalTable, 0) == 1);
    sqlite3_finalize(proposalTable);
    sqlite3_stmt* editorStateTable = nullptr;
    assert(sqlite3_prepare_v2(rawDb,
        "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='project_editor_state'",
        -1, &editorStateTable, nullptr) == SQLITE_OK);
    assert(sqlite3_step(editorStateTable) == SQLITE_ROW);
    assert(sqlite3_column_int(editorStateTable, 0) == 1);
    sqlite3_finalize(editorStateTable);
    sqlite3_stmt* projectSettingsTable = nullptr;
    assert(sqlite3_prepare_v2(rawDb,
        "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='project_settings'",
        -1, &projectSettingsTable, nullptr) == SQLITE_OK);
    assert(sqlite3_step(projectSettingsTable) == SQLITE_ROW);
    assert(sqlite3_column_int(projectSettingsTable, 0) == 1);
    sqlite3_finalize(projectSettingsTable);
    sqlite3_close(rawDb);
    rawDb = nullptr;
    fs::remove(v3Path);

    // A failed v2 migration must roll back its version bump and partial DDL.
    const auto brokenPath = (fs::temp_directory_path() /
        ("syncflow-broken-migration-" + std::to_string(::getpid()) + ".sqlite")).string();
    fs::remove(brokenPath);
    assert(sqlite3_open(brokenPath.c_str(), &rawDb) == SQLITE_OK);
    assert(sqlite3_exec(rawDb,
        "CREATE TABLE chats(id TEXT PRIMARY KEY);"
        "CREATE TABLE agent_runs(id TEXT PRIMARY KEY);"
        "PRAGMA user_version=1;",
        nullptr, nullptr, nullptr) == SQLITE_OK);
    sqlite3_close(rawDb);
    rawDb = nullptr;
    ChatStore broken;
    assert(!broken.open(brokenPath, &error));
    broken.close();
    assert(sqlite3_open(brokenPath.c_str(), &rawDb) == SQLITE_OK);
    assert(sqlite3_prepare_v2(rawDb, "PRAGMA user_version", -1, &schemaVersion, nullptr) == SQLITE_OK);
    assert(sqlite3_step(schemaVersion) == SQLITE_ROW);
    assert(sqlite3_column_int(schemaVersion, 0) == 1);
    sqlite3_finalize(schemaVersion);
    sqlite3_stmt* partialTable = nullptr;
    assert(sqlite3_prepare_v2(rawDb,
        "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='run_events'",
        -1, &partialTable, nullptr) == SQLITE_OK);
    assert(sqlite3_step(partialTable) == SQLITE_ROW);
    assert(sqlite3_column_int(partialTable, 0) == 0);
    sqlite3_finalize(partialTable);
    sqlite3_close(rawDb);
    rawDb = nullptr;
    fs::remove(brokenPath);

    // Never downgrade or mutate a database from a newer application version.
    const auto futurePath = (fs::temp_directory_path() /
        ("syncflow-future-" + std::to_string(::getpid()) + ".sqlite")).string();
    fs::remove(futurePath);
    assert(sqlite3_open(futurePath.c_str(), &rawDb) == SQLITE_OK);
    assert(sqlite3_exec(rawDb, "PRAGMA user_version=99;", nullptr, nullptr, nullptr) == SQLITE_OK);
    sqlite3_close(rawDb);
    rawDb = nullptr;
    ChatStore future;
    assert(!future.open(futurePath, &error));
    assert(error.find("newer than this SyncFlow build supports") != std::string::npos);
    future.close();
    fs::remove(futurePath);

    const auto destructive = classifyCommand("rm", {"-rf", "build"}, "bubblewrap");
    assert(destructive.destructive && destructive.riskLevel == "high");
    const auto remoteRewrite = classifyCommand("git", {"push", "--force", "origin", "main"}, "Incus");
    assert(remoteRewrite.destructive && remoteRewrite.networkCapable);
    assert(remoteRewrite.riskLevel == "critical");
    const auto secretRead = classifyCommand("cat", {".env.production"}, "bubblewrap");
    assert(secretRead.credentialSensitive && secretRead.riskLevel == "high");
    const auto build = classifyCommand("cmake", {"--build", "."}, "bubblewrap");
    assert(build.longRunning && build.riskLevel == "medium");
    const auto interpreter = classifyCommand("python3", {"build.py"}, "bubblewrap");
    assert(interpreter.riskLevel == "high");
    assert(!interpreter.networkCapable); // Bubblewrap still denies network access.
    const auto safeRead = classifyCommand("cat", {"README.md"}, "bubblewrap");
    assert(safeRead.riskLevel == "low");

    std::cout << "SyncFlow core tests passed\n";
    return 0;
}
