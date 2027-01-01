#include "syncflow/core/chat_store.hpp"
#include <ctime>
#include <cstdint>
#include <iomanip>
#include <sstream>
#include <set>

namespace syncflow {
namespace {
void err(std::string* out, sqlite3* db, const char* prefix) {
    if (out) *out = std::string(prefix) + (db ? sqlite3_errmsg(db) : "database unavailable");
}
std::string projectIdForPath(const std::string& path) {
    std::uint64_t first = 1469598103934665603ULL;
    std::uint64_t second = 1099511628211ULL;
    for (unsigned char ch : path) {
        first = (first ^ ch) * 1099511628211ULL;
        second = (second ^ static_cast<std::uint64_t>(ch + 37U)) * 14029467366897019727ULL;
    }
    std::ostringstream id;
    id << "project-" << std::hex << std::setfill('0') << std::setw(16) << first
       << std::setw(16) << second;
    return id.str();
}
bool exec(sqlite3* db, const char* sql, std::string* error, const char* prefix) {
    char* message = nullptr;
    const int rc = sqlite3_exec(db, sql, nullptr, nullptr, &message);
    if (rc == SQLITE_OK) return true;
    if (error) *error = std::string(prefix) + (message ? message : sqlite3_errmsg(db));
    sqlite3_free(message);
    return false;
}
struct Statement {
    sqlite3_stmt* p = nullptr;
    int prepareResult = SQLITE_ERROR;
    Statement(sqlite3* db, const char* sql) {
        prepareResult = sqlite3_prepare_v2(db, sql, -1, &p, nullptr);
    }
    ~Statement() { if (p) sqlite3_finalize(p); }
    bool ok() const { return prepareResult == SQLITE_OK && p != nullptr; }
    bool text(int n, const std::string& s) {
        return sqlite3_bind_text(p, n, s.c_str(), static_cast<int>(s.size()), SQLITE_TRANSIENT) == SQLITE_OK;
    }
};
struct Transaction {
    sqlite3* db;
    bool active = false;
    explicit Transaction(sqlite3* handle) : db(handle) {
        active = sqlite3_exec(db, "BEGIN IMMEDIATE", nullptr, nullptr, nullptr) == SQLITE_OK;
    }
    bool commit() {
        if (!active) return false;
        if (sqlite3_exec(db, "COMMIT", nullptr, nullptr, nullptr) != SQLITE_OK) return false;
        active = false;
        return true;
    }
    ~Transaction() {
        if (active) sqlite3_exec(db, "ROLLBACK", nullptr, nullptr, nullptr);
    }
};
std::string col(sqlite3_stmt* s, int i) {
    const auto* p = sqlite3_column_text(s, i);
    return p ? reinterpret_cast<const char*>(p) : "";
}
std::int64_t now() { return static_cast<std::int64_t>(std::time(nullptr)); }

bool saveList(sqlite3* db, const char* table, const char* fk, std::int64_t id,
              const std::vector<std::string>& values, std::string* error) {
    const std::string del = "DELETE FROM " + std::string(table) + " WHERE " + fk + "=?";
    Statement d(db, del.c_str());
    if (!d.ok()) { err(error, db, "SQLite prepare failed: "); return false; }
    if (sqlite3_bind_int64(d.p, 1, id) != SQLITE_OK || sqlite3_step(d.p) != SQLITE_DONE) {
        err(error, db, "SQLite list delete failed: "); return false;
    }
    const std::string ins = "INSERT INTO " + std::string(table) + "(" + fk + ",value,position) VALUES(?,?,?)";
    Statement q(db, ins.c_str());
    if (!q.ok()) { err(error, db, "SQLite prepare failed: "); return false; }
    for (std::size_t i = 0; i < values.size(); ++i) {
        sqlite3_reset(q.p);
        sqlite3_clear_bindings(q.p);
        if (sqlite3_bind_int64(q.p, 1, id) != SQLITE_OK || !q.text(2, values[i]) ||
            sqlite3_bind_int(q.p, 3, static_cast<int>(i)) != SQLITE_OK ||
            sqlite3_step(q.p) != SQLITE_DONE) {
            err(error, db, "SQLite list insert failed: "); return false;
        }
    }
    return true;
}
std::vector<std::string> loadList(sqlite3* db, const char* table, const char* fk,
                                  std::int64_t id, std::string* error) {
    std::vector<std::string> result;
    const std::string sql = "SELECT value FROM " + std::string(table) + " WHERE " + fk + "=? ORDER BY position";
    Statement q(db, sql.c_str());
    if (!q.ok()) { err(error, db, "SQLite prepare failed: "); return result; }
    if (sqlite3_bind_int64(q.p, 1, id) != SQLITE_OK) { err(error, db, "SQLite bind failed: "); return result; }
    int rc;
    while ((rc = sqlite3_step(q.p)) == SQLITE_ROW) result.push_back(col(q.p, 0));
    if (rc != SQLITE_DONE) err(error, db, "SQLite list query failed: ");
    return result;
}
bool saveChatInTransaction(sqlite3* db, const Chat& chat, const std::string& projectId,
                            std::string* error) {
    Statement group(db, "SELECT 1 FROM chat_groups WHERE id=? AND project_id=?");
    if (!group.ok() || !group.text(1, chat.groupId) || !group.text(2, projectId) ||
        sqlite3_step(group.p) != SQLITE_ROW) {
        if (error) *error = "Chat group does not belong to the active project.";
        return false;
    }
    Statement q(db, "INSERT INTO chats(id,group_id,title,draft,updated_at,project_id) VALUES(?,?,?,?,?,?) "
                    "ON CONFLICT(id) DO UPDATE SET group_id=excluded.group_id,title=excluded.title,"
                    "draft=excluded.draft,updated_at=excluded.updated_at "
                    "WHERE chats.project_id=excluded.project_id");
    if (!q.ok()) { err(error, db, "SQLite prepare failed: "); return false; }
    if (!q.text(1, chat.id) || !q.text(2, chat.groupId) || !q.text(3, chat.title) ||
        !q.text(4, chat.draft) || sqlite3_bind_int64(q.p, 5, now()) != SQLITE_OK ||
        !q.text(6, projectId) || sqlite3_step(q.p) != SQLITE_DONE) {
        err(error, db, "Save chat failed: "); return false;
    }
    if (sqlite3_changes(db) != 1) { if (error) *error = "Chat ID belongs to another project."; return false; }
    Statement del(db, "DELETE FROM chat_files WHERE chat_id=?");
    if (!del.ok()) { err(error, db, "SQLite prepare failed: "); return false; }
    if (!del.text(1, chat.id) || sqlite3_step(del.p) != SQLITE_DONE) {
        err(error, db, "Delete chat attachments failed: "); return false;
    }
    Statement insert(db, "INSERT INTO chat_files(chat_id,path,position) VALUES(?,?,?)");
    if (!insert.ok()) { err(error, db, "SQLite prepare failed: "); return false; }
    for (std::size_t i = 0; i < chat.attachedFiles.size(); ++i) {
        sqlite3_reset(insert.p);
        sqlite3_clear_bindings(insert.p);
        if (!insert.text(1, chat.id) || !insert.text(2, chat.attachedFiles[i]) ||
            sqlite3_bind_int(insert.p, 3, static_cast<int>(i)) != SQLITE_OK ||
            sqlite3_step(insert.p) != SQLITE_DONE) {
            err(error, db, "Save chat attachments failed: "); return false;
        }
    }
    return true;
}
}
ChatStore::~ChatStore() { close(); }
bool ChatStore::open(const std::string& path, std::string* error) {
    close();
    path_ = path;
    if (sqlite3_open_v2(path.c_str(), &db_, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX, nullptr) != SQLITE_OK) {
        err(error, db_, "SQLite open failed: "); close(); return false;
    }
    sqlite3_busy_timeout(db_, 5000);
    if (!exec(db_, "PRAGMA foreign_keys=ON", error, "SQLite foreign-key setup failed: ") ||
        !exec(db_, "PRAGMA journal_mode=WAL", error, "SQLite WAL setup failed: ") ||
        !exec(db_, "PRAGMA synchronous=NORMAL", error, "SQLite synchronous setup failed: ")) {
        close();
        return false;
    }
    if (!ensureSchema(error)) {
        close();
        return false;
    }
    return true;
}
void ChatStore::close() {
    if (db_) { sqlite3_close(db_); db_ = nullptr; }
    activeProjectId_ = "default";
}
bool ChatStore::ensureSchema(std::string* error) {
    if (!db_) { if (error) *error = "Database is not open."; return false; }
    int currentVersion = 0;
    {
        Statement version(db_, "PRAGMA user_version");
        if (!version.ok() || sqlite3_step(version.p) != SQLITE_ROW) {
            err(error, db_, "SQLite schema version read failed: "); return false;
        }
        currentVersion = sqlite3_column_int(version.p, 0);
    }
    constexpr int latestVersion = 10;
    if (currentVersion > latestVersion) {
        if (error) *error = "Database schema is newer than this SyncFlow build supports.";
        return false;
    }
    Transaction transaction(db_);
    if (!transaction.active) { err(error, db_, "SQLite schema transaction failed: "); return false; }

    // Version 1 is the original chat/editor schema. Keep each migration ordered
    // and inside the same transaction so a failed upgrade leaves the old version intact.
    if (currentVersion < 1) {
        const char* ddl = R"SQL(
 CREATE TABLE IF NOT EXISTS chat_groups(id TEXT PRIMARY KEY,name TEXT NOT NULL,is_expanded INTEGER NOT NULL DEFAULT 0,created_at INTEGER NOT NULL);
 CREATE TABLE IF NOT EXISTS chats(id TEXT PRIMARY KEY,group_id TEXT NOT NULL REFERENCES chat_groups(id) ON DELETE CASCADE,title TEXT NOT NULL,draft TEXT NOT NULL DEFAULT '',updated_at INTEGER NOT NULL);
 CREATE TABLE IF NOT EXISTS messages(id INTEGER PRIMARY KEY AUTOINCREMENT,chat_id TEXT NOT NULL REFERENCES chats(id) ON DELETE CASCADE,role TEXT NOT NULL,text TEXT NOT NULL,created_at INTEGER NOT NULL);
 CREATE TABLE IF NOT EXISTS chat_files(chat_id TEXT NOT NULL REFERENCES chats(id) ON DELETE CASCADE,path TEXT NOT NULL,position INTEGER NOT NULL,PRIMARY KEY(chat_id,path));
 CREATE TABLE IF NOT EXISTS message_files(message_id INTEGER NOT NULL REFERENCES messages(id) ON DELETE CASCADE,value TEXT NOT NULL,position INTEGER NOT NULL);
 CREATE TABLE IF NOT EXISTS message_tool_calls(message_id INTEGER NOT NULL REFERENCES messages(id) ON DELETE CASCADE,value TEXT NOT NULL,position INTEGER NOT NULL);
 CREATE TABLE IF NOT EXISTS message_changed_files(message_id INTEGER NOT NULL REFERENCES messages(id) ON DELETE CASCADE,value TEXT NOT NULL,position INTEGER NOT NULL);
 CREATE TABLE IF NOT EXISTS app_state(key TEXT PRIMARY KEY,value TEXT NOT NULL,updated_at INTEGER NOT NULL);
 CREATE TABLE IF NOT EXISTS editor_state(file_path TEXT PRIMARY KEY,caret_start INTEGER NOT NULL DEFAULT 0,caret_end INTEGER NOT NULL DEFAULT 0,folds TEXT NOT NULL DEFAULT '',updated_at INTEGER NOT NULL);
 )SQL";
        if (!exec(db_, ddl, error, "SQLite schema v1 migration failed: ") ||
            !exec(db_, "PRAGMA user_version=1", error, "SQLite schema v1 version update failed: ")) return false;
        currentVersion = 1;
    }

    // Version 2 introduces durable run/event/command-approval storage.
    if (currentVersion < 2) {
        const char* ddl = R"SQL(
 CREATE TABLE agent_runs(
   id TEXT PRIMARY KEY,
   chat_id TEXT REFERENCES chats(id) ON DELETE SET NULL,
   project_id TEXT NOT NULL DEFAULT '',
   model_alias TEXT NOT NULL DEFAULT '',
   status TEXT NOT NULL CHECK(status IN ('queued','running','completed','failed','cancelled')),
   started_at INTEGER NOT NULL,
   finished_at INTEGER,
   error TEXT NOT NULL DEFAULT ''
 );
 CREATE INDEX idx_agent_runs_chat_started ON agent_runs(chat_id,started_at);
 CREATE TABLE run_events(
   id INTEGER PRIMARY KEY AUTOINCREMENT,
   run_id TEXT NOT NULL REFERENCES agent_runs(id) ON DELETE CASCADE,
   sequence INTEGER NOT NULL CHECK(sequence >= 0),
   event_type TEXT NOT NULL,
   payload TEXT NOT NULL DEFAULT '',
   created_at INTEGER NOT NULL,
   UNIQUE(run_id,sequence)
 );
 CREATE INDEX idx_run_events_run_sequence ON run_events(run_id,sequence);
 CREATE TABLE command_approvals(
   id TEXT PRIMARY KEY,
   run_id TEXT NOT NULL REFERENCES agent_runs(id) ON DELETE CASCADE,
   command_id INTEGER NOT NULL,
   program TEXT NOT NULL,
   arguments_json TEXT NOT NULL DEFAULT '[]',
   working_directory TEXT NOT NULL DEFAULT '',
   sandbox_profile TEXT NOT NULL DEFAULT '',
   decision TEXT NOT NULL CHECK(decision IN ('pending','allowed','denied','cancelled')),
   requested_at INTEGER NOT NULL,
   decided_at INTEGER,
   UNIQUE(run_id,command_id)
 );
 CREATE INDEX idx_command_approvals_run_requested ON command_approvals(run_id,requested_at);
 )SQL";
        if (!exec(db_, ddl, error, "SQLite schema v2 migration failed: ") ||
            !exec(db_, "PRAGMA user_version=2", error, "SQLite schema v2 version update failed: ")) return false;
        currentVersion = 2;
    }

    // Version 3 stores the risk classification that was shown when the user
    // approved or denied a command. Defaults preserve existing v2 records.
    if (currentVersion < 3) {
        const char* ddl = R"SQL(
 ALTER TABLE command_approvals ADD COLUMN risk_level TEXT NOT NULL DEFAULT 'medium'
   CHECK(risk_level IN ('low','medium','high','critical'));
 ALTER TABLE command_approvals ADD COLUMN risk_reasons TEXT NOT NULL DEFAULT '';
 ALTER TABLE command_approvals ADD COLUMN destructive INTEGER NOT NULL DEFAULT 0 CHECK(destructive IN (0,1));
 ALTER TABLE command_approvals ADD COLUMN network_capable INTEGER NOT NULL DEFAULT 0 CHECK(network_capable IN (0,1));
 ALTER TABLE command_approvals ADD COLUMN credential_sensitive INTEGER NOT NULL DEFAULT 0 CHECK(credential_sensitive IN (0,1));
 ALTER TABLE command_approvals ADD COLUMN long_running INTEGER NOT NULL DEFAULT 0 CHECK(long_running IN (0,1));
 )SQL";
        if (!exec(db_, ddl, error, "SQLite schema v3 migration failed: ") ||
            !exec(db_, "PRAGMA user_version=3", error, "SQLite schema v3 version update failed: ")) return false;
        currentVersion = 3;
    }

    // Version 4 records the actual outcome and bounded output of an approved command.
    if (currentVersion < 4) {
        const char* ddl = R"SQL(
 ALTER TABLE command_approvals ADD COLUMN execution_status TEXT NOT NULL DEFAULT 'not_started'
   CHECK(execution_status IN ('not_started','running','completed','failed','timed_out','denied','cancelled','unknown'));
 ALTER TABLE command_approvals ADD COLUMN exit_code INTEGER;
 ALTER TABLE command_approvals ADD COLUMN timed_out INTEGER NOT NULL DEFAULT 0 CHECK(timed_out IN (0,1));
 ALTER TABLE command_approvals ADD COLUMN stdout TEXT NOT NULL DEFAULT '';
 ALTER TABLE command_approvals ADD COLUMN stderr TEXT NOT NULL DEFAULT '';
 ALTER TABLE command_approvals ADD COLUMN completed_at INTEGER;
 UPDATE command_approvals SET execution_status=CASE decision
   WHEN 'allowed' THEN 'unknown' WHEN 'denied' THEN 'denied'
   WHEN 'cancelled' THEN 'cancelled' ELSE 'not_started' END;
 )SQL";
        if (!exec(db_, ddl, error, "SQLite schema v4 migration failed: ") ||
            !exec(db_, "PRAGMA user_version=4", error, "SQLite schema v4 version update failed: ")) return false;
    }

    // Version 5 assigns chats, groups and agent runs to a stable project identity.
    if (currentVersion < 5) {
        const char* ddl = R"SQL(
 CREATE TABLE projects(
   id TEXT PRIMARY KEY,
   root_path TEXT NOT NULL UNIQUE,
   display_name TEXT NOT NULL,
   created_at INTEGER NOT NULL,
   last_opened_at INTEGER NOT NULL
 );
 INSERT INTO projects(id,root_path,display_name,created_at,last_opened_at)
   VALUES('default','','Default Project',strftime('%s','now'),strftime('%s','now'));
 ALTER TABLE chat_groups ADD COLUMN project_id TEXT NOT NULL DEFAULT 'default';
 ALTER TABLE chats ADD COLUMN project_id TEXT NOT NULL DEFAULT 'default';
 UPDATE agent_runs SET project_id='default' WHERE project_id='';
 CREATE INDEX idx_chat_groups_project_created ON chat_groups(project_id,created_at);
 CREATE INDEX idx_chats_project_group_updated ON chats(project_id,group_id,updated_at);
 CREATE INDEX idx_agent_runs_project_started ON agent_runs(project_id,started_at);
 CREATE TRIGGER chat_groups_project_insert BEFORE INSERT ON chat_groups
   WHEN NOT EXISTS(SELECT 1 FROM projects WHERE id=NEW.project_id)
   BEGIN SELECT RAISE(ABORT,'unknown project'); END;
 CREATE TRIGGER chat_groups_project_update BEFORE UPDATE OF project_id ON chat_groups
   WHEN NOT EXISTS(SELECT 1 FROM projects WHERE id=NEW.project_id)
   BEGIN SELECT RAISE(ABORT,'unknown project'); END;
 CREATE TRIGGER chats_project_insert BEFORE INSERT ON chats
   WHEN NOT EXISTS(SELECT 1 FROM projects WHERE id=NEW.project_id)
   BEGIN SELECT RAISE(ABORT,'unknown project'); END;
 CREATE TRIGGER chats_project_update BEFORE UPDATE OF project_id ON chats
   WHEN NOT EXISTS(SELECT 1 FROM projects WHERE id=NEW.project_id)
   BEGIN SELECT RAISE(ABORT,'unknown project'); END;
 CREATE TRIGGER agent_runs_project_insert BEFORE INSERT ON agent_runs
   WHEN NOT EXISTS(SELECT 1 FROM projects WHERE id=NEW.project_id)
   BEGIN SELECT RAISE(ABORT,'unknown project'); END;
 CREATE TRIGGER agent_runs_project_update BEFORE UPDATE OF project_id ON agent_runs
   WHEN NOT EXISTS(SELECT 1 FROM projects WHERE id=NEW.project_id)
   BEGIN SELECT RAISE(ABORT,'unknown project'); END;
 )SQL";
        if (!exec(db_, ddl, error, "SQLite schema v5 migration failed: ") ||
            !exec(db_, "PRAGMA user_version=5", error, "SQLite schema v5 version update failed: ")) return false;
    }

    // Version 6 stores one crash-recovery editor snapshot per project.
    if (currentVersion < 6) {
        const char* ddl = R"SQL(
 CREATE TABLE editor_recovery(
   project_id TEXT PRIMARY KEY REFERENCES projects(id) ON DELETE CASCADE,
   file_path TEXT NOT NULL,
   buffer_content TEXT NOT NULL,
   base_content TEXT NOT NULL,
   base_existed INTEGER NOT NULL DEFAULT 1 CHECK(base_existed IN (0,1)),
   updated_at INTEGER NOT NULL
 );
 )SQL";
        if (!exec(db_, ddl, error, "SQLite schema v6 migration failed: ") ||
            !exec(db_, "PRAGMA user_version=6", error, "SQLite schema v6 version update failed: ")) return false;
    }

    // Version 7 stores durable, project-scoped file write proposals.
    if (currentVersion < 7) {
        const char* ddl = R"SQL(
 CREATE TABLE write_proposals(
   id TEXT PRIMARY KEY,
   project_id TEXT NOT NULL REFERENCES projects(id) ON DELETE CASCADE,
   run_id TEXT NOT NULL REFERENCES agent_runs(id) ON DELETE CASCADE,
   chat_id TEXT REFERENCES chats(id) ON DELETE SET NULL,
   file_path TEXT NOT NULL,
   proposed_content TEXT NOT NULL,
   base_content TEXT NOT NULL,
   base_existed INTEGER NOT NULL DEFAULT 1 CHECK(base_existed IN (0,1)),
   reason TEXT NOT NULL DEFAULT '',
   status TEXT NOT NULL DEFAULT 'pending'
     CHECK(status IN ('pending','approved','applied','rejected','stale','failed','unknown')),
   created_at INTEGER NOT NULL,
   resolved_at INTEGER
 );
 CREATE INDEX idx_write_proposals_project_status_created
   ON write_proposals(project_id,status,created_at);
 )SQL";
        if (!exec(db_, ddl, error, "SQLite schema v7 migration failed: ") ||
            !exec(db_, "PRAGMA user_version=7", error, "SQLite schema v7 version update failed: ")) return false;
    }

    // Version 8 records explicit trust for each project root.
    if (currentVersion < 8) {
        if (!exec(db_, "ALTER TABLE projects ADD COLUMN trust_state TEXT NOT NULL DEFAULT 'trusted' "
                       "CHECK(trust_state IN ('trusted','untrusted'))",
                  error, "SQLite schema v8 migration failed: ") ||
            !exec(db_, "PRAGMA user_version=8", error, "SQLite schema v8 version update failed: ")) return false;
    }

    // Version 9 persists the last editor location independently for each project.
    if (currentVersion < 9) {
        const char* ddl = R"SQL(
 CREATE TABLE project_editor_state(
   project_id TEXT PRIMARY KEY REFERENCES projects(id) ON DELETE CASCADE,
   active_file TEXT NOT NULL DEFAULT '',
   caret_offset INTEGER NOT NULL DEFAULT 0,
   scroll_line INTEGER NOT NULL DEFAULT 0,
   updated_at INTEGER NOT NULL
 );
 )SQL";
        if (!exec(db_, ddl, error, "SQLite schema v9 migration failed: ")) return false;
        bool hasLegacyEditorState = false;
        {
            Statement legacy(db_, "SELECT 1 FROM sqlite_master WHERE type='table' AND name='editor_state'");
            if (!legacy.ok()) { err(error, db_, "Inspect legacy editor state failed: "); return false; }
            const int legacyRc = sqlite3_step(legacy.p);
            if (legacyRc == SQLITE_ROW) hasLegacyEditorState = true;
            else if (legacyRc != SQLITE_DONE) { err(error, db_, "Read legacy editor state schema failed: "); return false; }
        }
        if (hasLegacyEditorState &&
            !exec(db_, "INSERT INTO project_editor_state(project_id,active_file,caret_offset,scroll_line,updated_at) "
                       "SELECT 'default',file_path,caret_end,0,updated_at FROM editor_state "
                       "ORDER BY updated_at DESC LIMIT 1",
                  error, "Migrate legacy editor location failed: ")) return false;
        if (!exec(db_, "PRAGMA user_version=9", error, "SQLite schema v9 version update failed: ")) return false;
    }

    // Version 10 stores model and reasoning preferences independently per project.
    if (currentVersion < 10) {
        const char* ddl = R"SQL(
 CREATE TABLE project_settings(
   project_id TEXT PRIMARY KEY REFERENCES projects(id) ON DELETE CASCADE,
   model_alias TEXT NOT NULL DEFAULT 'hydrogen',
   think_level TEXT NOT NULL DEFAULT 'medium',
   updated_at INTEGER NOT NULL
 );
 )SQL";
        if (!exec(db_, ddl, error, "SQLite schema v10 migration failed: ") ||
            !exec(db_, "PRAGMA user_version=10", error, "SQLite schema v10 version update failed: ")) return false;
    }

    if (!transaction.commit()) { err(error, db_, "SQLite schema commit failed: "); return false; }
    return true;
}
bool ChatStore::activeProjectTrusted(std::string* error) const {
    if (!db_) { if (error) *error = "Database is not open."; return false; }
    Statement q(db_, "SELECT trust_state FROM projects WHERE id=?");
    if (!q.ok() || !q.text(1, activeProjectId_)) {
        err(error, db_, "Read active project trust state failed: "); return false;
    }
    const int rc = sqlite3_step(q.p);
    if (rc != SQLITE_ROW) {
        if (error) *error = "Active project is not registered.";
        return false;
    }
    return col(q.p, 0) == "trusted";
}

bool ChatStore::setActiveProjectTrusted(bool trusted, std::string* error) {
    if (!db_) { if (error) *error = "Database is not open."; return false; }
    Statement q(db_, "UPDATE projects SET trust_state=? WHERE id=?");
    if (!q.ok() || !q.text(1, trusted ? "trusted" : "untrusted") ||
        !q.text(2, activeProjectId_) || sqlite3_step(q.p) != SQLITE_DONE) {
        err(error, db_, "Update active project trust state failed: "); return false;
    }
    if (sqlite3_changes(db_) != 1) {
        if (error) *error = "Active project is not registered.";
        return false;
    }
    return true;
}

bool ChatStore::saveProjectSettings(const ProjectSettings& settings, std::string* error) {
    if (!db_) { if (error) *error = "Database is not open."; return false; }
    static const std::set<std::string> models{"hydrogen", "carbon", "neon", "argon"};
    static const std::set<std::string> levels{"low", "medium", "high", "ultra"};
    if (!models.count(settings.modelAlias) || !levels.count(settings.thinkLevel)) {
        if (error) *error = "Unsupported project model or thinking preference.";
        return false;
    }
    Statement q(db_, "INSERT INTO project_settings(project_id,model_alias,think_level,updated_at) "
                     "VALUES(?,?,?,?) ON CONFLICT(project_id) DO UPDATE SET "
                     "model_alias=excluded.model_alias,think_level=excluded.think_level,updated_at=excluded.updated_at");
    if (!q.ok() || !q.text(1, activeProjectId_) || !q.text(2, settings.modelAlias) ||
        !q.text(3, settings.thinkLevel) ||
        sqlite3_bind_int64(q.p, 4, settings.updatedAt ? settings.updatedAt : now()) != SQLITE_OK ||
        sqlite3_step(q.p) != SQLITE_DONE) {
        err(error, db_, "Save project settings failed: "); return false;
    }
    return true;
}

std::optional<ProjectSettings> ChatStore::loadProjectSettings(std::string* error) const {
    if (!db_) { if (error) *error = "Database is not open."; return std::nullopt; }
    Statement q(db_, "SELECT model_alias,think_level,updated_at FROM project_settings WHERE project_id=?");
    if (!q.ok() || !q.text(1, activeProjectId_)) {
        err(error, db_, "Prepare project settings query failed: "); return std::nullopt;
    }
    const int rc = sqlite3_step(q.p);
    if (rc == SQLITE_DONE) return std::nullopt;
    if (rc != SQLITE_ROW) { err(error, db_, "Load project settings failed: "); return std::nullopt; }
    ProjectSettings settings;
    settings.modelAlias = col(q.p, 0);
    settings.thinkLevel = col(q.p, 1);
    settings.updatedAt = sqlite3_column_int64(q.p, 2);
    return settings;
}

bool ChatStore::saveEditorState(const ProjectEditorState& state, std::string* error) {
    if (!db_) { if (error) *error = "Database is not open."; return false; }
    if (state.caretOffset < 0 || state.scrollLine < 0) {
        if (error) *error = "Editor caret and scroll positions must be non-negative.";
        return false;
    }
    Statement q(db_, "INSERT INTO project_editor_state(project_id,active_file,caret_offset,scroll_line,updated_at) "
                     "VALUES(?,?,?,?,?) ON CONFLICT(project_id) DO UPDATE SET "
                     "active_file=excluded.active_file,caret_offset=excluded.caret_offset,"
                     "scroll_line=excluded.scroll_line,updated_at=excluded.updated_at");
    if (!q.ok() || !q.text(1, activeProjectId_) || !q.text(2, state.activeFile) ||
        sqlite3_bind_int64(q.p, 3, state.caretOffset) != SQLITE_OK ||
        sqlite3_bind_int64(q.p, 4, state.scrollLine) != SQLITE_OK ||
        sqlite3_bind_int64(q.p, 5, state.updatedAt ? state.updatedAt : now()) != SQLITE_OK ||
        sqlite3_step(q.p) != SQLITE_DONE) {
        err(error, db_, "Save project editor state failed: "); return false;
    }
    return true;
}

std::optional<ProjectEditorState> ChatStore::loadEditorState(std::string* error) const {
    if (!db_) { if (error) *error = "Database is not open."; return std::nullopt; }
    Statement q(db_, "SELECT active_file,caret_offset,scroll_line,updated_at FROM project_editor_state WHERE project_id=?");
    if (!q.ok() || !q.text(1, activeProjectId_)) {
        err(error, db_, "Prepare project editor state query failed: "); return std::nullopt;
    }
    const int rc = sqlite3_step(q.p);
    if (rc == SQLITE_DONE) return std::nullopt;
    if (rc != SQLITE_ROW) { err(error, db_, "Load project editor state failed: "); return std::nullopt; }
    ProjectEditorState state;
    state.activeFile = col(q.p, 0);
    state.caretOffset = sqlite3_column_int64(q.p, 1);
    state.scrollLine = sqlite3_column_int64(q.p, 2);
    state.updatedAt = sqlite3_column_int64(q.p, 3);
    return state;
}

bool ChatStore::relinkProject(const std::string& oldCanonicalRoot,
                             const std::string& newCanonicalRoot, std::string* error) {
    if (!db_) { if (error) *error = "Database is not open."; return false; }
    if (oldCanonicalRoot.empty() || newCanonicalRoot.empty()) {
        if (error) *error = "Both old and new project roots are required.";
        return false;
    }
    if (oldCanonicalRoot == newCanonicalRoot) return true;
    Transaction transaction(db_);
    if (!transaction.active) { err(error, db_, "Project relink transaction failed: "); return false; }
    std::string projectId;
    {
        Statement q(db_, "SELECT id FROM projects WHERE root_path=?");
        if (!q.ok() || !q.text(1, oldCanonicalRoot)) {
            err(error, db_, "Find project to relink failed: "); return false;
        }
        const int rc = sqlite3_step(q.p);
        if (rc != SQLITE_ROW) {
            if (error) *error = "The old project root is not registered.";
            return false;
        }
        projectId = col(q.p, 0);
    }
    std::string targetProjectId;
    {
        Statement q(db_, "SELECT id FROM projects WHERE root_path=?");
        if (!q.ok() || !q.text(1, newCanonicalRoot)) {
            err(error, db_, "Check new project root failed: "); return false;
        }
        const int rc = sqlite3_step(q.p);
        if (rc == SQLITE_ROW) targetProjectId = col(q.p, 0);
        else if (rc != SQLITE_DONE) { err(error, db_, "Read new project root failed: "); return false; }
    }
    if (!targetProjectId.empty() && targetProjectId != projectId) {
        if (targetProjectId == "default") {
            if (error) *error = "The destination is the protected default project root and cannot be merged.";
            return false;
        }
        for (const char* table : {"chat_groups", "chats", "agent_runs", "write_proposals", "editor_recovery", "project_editor_state"}) {
            const std::string sql = std::string("SELECT COUNT(*) FROM ") + table + " WHERE project_id=?";
            Statement count(db_, sql.c_str());
            if (!count.ok() || !count.text(1, targetProjectId) || sqlite3_step(count.p) != SQLITE_ROW) {
                err(error, db_, "Check destination project data before relinking failed: "); return false;
            }
            if (sqlite3_column_int64(count.p, 0) != 0) {
                if (error) *error = "The destination path belongs to another project that already contains data; relinking would be ambiguous.";
                return false;
            }
        }
        {
            Statement settings(db_, "SELECT model_alias,think_level FROM project_settings WHERE project_id=?");
            if (!settings.ok() || !settings.text(1, targetProjectId)) {
                err(error, db_, "Check destination project preferences failed: "); return false;
            }
            const int rc = sqlite3_step(settings.p);
            if (rc == SQLITE_ROW &&
                (col(settings.p, 0) != "hydrogen" || col(settings.p, 1) != "medium")) {
                if (error) *error = "The destination project has custom model preferences; relinking would discard them.";
                return false;
            }
            if (rc != SQLITE_ROW && rc != SQLITE_DONE) {
                err(error, db_, "Read destination project preferences failed: "); return false;
            }
        }
        Statement remove(db_, "DELETE FROM projects WHERE id=?");
        if (!remove.ok() || !remove.text(1, targetProjectId) || sqlite3_step(remove.p) != SQLITE_DONE ||
            sqlite3_changes(db_) != 1) {
            err(error, db_, "Remove empty destination project registration failed: "); return false;
        }
    }
    Statement update(db_, "UPDATE projects SET root_path=?,display_name=?,last_opened_at=? WHERE id=? AND root_path=?");
    if (!update.ok() || !update.text(1, newCanonicalRoot) || !update.text(2, newCanonicalRoot) ||
        sqlite3_bind_int64(update.p, 3, now()) != SQLITE_OK || !update.text(4, projectId) ||
        !update.text(5, oldCanonicalRoot) || sqlite3_step(update.p) != SQLITE_DONE) {
        err(error, db_, "Relink project root failed: "); return false;
    }
    if (sqlite3_changes(db_) != 1) {
        if (error) *error = "Project root changed while relinking; retry after refreshing the project list.";
        return false;
    }
    if (!transaction.commit()) { err(error, db_, "Project relink commit failed: "); return false; }
    if (activeProjectId_ == targetProjectId) activeProjectId_ = projectId;
    return true;
}

bool ChatStore::ensureProject(const std::string& canonicalRoot, std::string* projectId,
                              std::string* error) {
    if (!db_) { if (error) *error = "Database is not open."; return false; }
    if (canonicalRoot.empty()) { if (error) *error = "Project root path must not be empty."; return false; }
    Transaction transaction(db_);
    if (!transaction.active) { err(error, db_, "Project registry transaction failed: "); return false; }

    std::string id;
    {
        Statement q(db_, "SELECT id FROM projects WHERE root_path=?");
        if (!q.ok() || !q.text(1, canonicalRoot)) {
            err(error, db_, "Find project by root path failed: "); return false;
        }
        const int rc = sqlite3_step(q.p);
        if (rc == SQLITE_ROW) id = col(q.p, 0);
        else if (rc != SQLITE_DONE) { err(error, db_, "Read project registry failed: "); return false; }
    }

    const std::int64_t timestamp = now();
    if (!id.empty()) {
        Statement update(db_, "UPDATE projects SET last_opened_at=MAX(?,"
                                  "COALESCE((SELECT MAX(last_opened_at)+1 FROM projects),?)) WHERE id=?");
        if (!update.ok() || sqlite3_bind_int64(update.p, 1, timestamp) != SQLITE_OK ||
            sqlite3_bind_int64(update.p, 2, timestamp) != SQLITE_OK ||
            !update.text(3, id) || sqlite3_step(update.p) != SQLITE_DONE) {
            err(error, db_, "Update project last-opened time failed: "); return false;
        }
    } else {
        auto scalarCount = [&](const char* sql, std::int64_t* count) -> bool {
            Statement q(db_, sql);
            if (!q.ok() || sqlite3_step(q.p) != SQLITE_ROW) return false;
            *count = sqlite3_column_int64(q.p, 0);
            return true;
        };
        std::int64_t otherProjects = 0, legacyGroups = 0, legacyChats = 0, legacyEditorState = 0;
        if (!scalarCount("SELECT COUNT(*) FROM projects WHERE id<>'default'", &otherProjects) ||
            !scalarCount("SELECT COUNT(*) FROM chat_groups WHERE project_id='default'", &legacyGroups) ||
            !scalarCount("SELECT COUNT(*) FROM chats WHERE project_id='default'", &legacyChats) ||
            !scalarCount("SELECT COUNT(*) FROM project_editor_state WHERE project_id='default'", &legacyEditorState)) {
            err(error, db_, "Inspect legacy project data failed: "); return false;
        }
        const bool migrateLegacy = otherProjects == 0 && (legacyGroups != 0 || legacyChats != 0 || legacyEditorState != 0);
        if (otherProjects == 0 && !migrateLegacy) {
            id = "default";
            Statement update(db_, "UPDATE projects SET root_path=?,display_name=?,last_opened_at=?,trust_state=CASE WHEN root_path='' THEN 'untrusted' ELSE trust_state END WHERE id='default'");
            if (!update.ok() || !update.text(1, canonicalRoot) || !update.text(2, canonicalRoot) ||
                sqlite3_bind_int64(update.p, 3, timestamp) != SQLITE_OK || sqlite3_step(update.p) != SQLITE_DONE) {
                err(error, db_, "Assign legacy default project root failed: "); return false;
            }
        } else {
            id = projectIdForPath(canonicalRoot);
            for (int suffix = 1;; ++suffix) {
                Statement collision(db_, "SELECT root_path FROM projects WHERE id=?");
                if (!collision.ok() || !collision.text(1, id)) {
                    err(error, db_, "Check project ID collision failed: "); return false;
                }
                const int rc = sqlite3_step(collision.p);
                if (rc == SQLITE_DONE) break;
                if (rc != SQLITE_ROW) { err(error, db_, "Read project ID collision failed: "); return false; }
                if (col(collision.p, 0) == canonicalRoot) break;
                id = projectIdForPath(canonicalRoot) + "-" + std::to_string(suffix);
            }
            Statement insert(db_, "INSERT INTO projects(id,root_path,display_name,created_at,last_opened_at,trust_state) "
                                  "VALUES(?,?,?,?,MAX(?,COALESCE((SELECT MAX(last_opened_at)+1 FROM projects),?)),'untrusted')");
            if (!insert.ok() || !insert.text(1, id) || !insert.text(2, canonicalRoot) ||
                !insert.text(3, canonicalRoot) || sqlite3_bind_int64(insert.p, 4, timestamp) != SQLITE_OK ||
                sqlite3_bind_int64(insert.p, 5, timestamp) != SQLITE_OK ||
                sqlite3_bind_int64(insert.p, 6, timestamp) != SQLITE_OK ||
                sqlite3_step(insert.p) != SQLITE_DONE) {
                err(error, db_, "Create project registry entry failed: "); return false;
            }
            if (migrateLegacy) {
                for (const char* table : {"chat_groups", "chats", "agent_runs", "project_editor_state"}) {
                    const std::string sql = std::string("UPDATE ") + table + " SET project_id=? WHERE project_id='default'";
                    Statement move(db_, sql.c_str());
                    if (!move.ok() || !move.text(1, id) || sqlite3_step(move.p) != SQLITE_DONE) {
                        err(error, db_, "Move legacy data into first project failed: "); return false;
                    }
                }
            }
        }
    }

    if (!transaction.commit()) { err(error, db_, "Project registry commit failed: "); return false; }
    activeProjectId_ = id;
    if (projectId) *projectId = id;
    return true;
}

std::vector<std::pair<std::string, std::string>> ChatStore::listProjects(std::string* error) const {
    std::vector<std::pair<std::string, std::string>> projects;
    if (!db_) { if (error) *error = "Database is not open."; return projects; }
    Statement q(db_, "SELECT display_name,root_path FROM projects WHERE root_path<>'' "
                     "ORDER BY last_opened_at DESC,created_at DESC,id");
    if (!q.ok()) { err(error, db_, "List projects failed: "); return projects; }
    for (;;) {
        const int rc = sqlite3_step(q.p);
        if (rc == SQLITE_DONE) break;
        if (rc != SQLITE_ROW) { err(error, db_, "Read project list failed: "); projects.clear(); return projects; }
        projects.emplace_back(col(q.p, 0), col(q.p, 1));
    }
    return projects;
}

std::vector<ChatGroup> ChatStore::loadGroups(std::string* error) const {
    std::vector<ChatGroup> groups;
    if (!db_) { if (error) *error = "Database is not open."; return groups; }
    Statement g(db_, "SELECT id,name,is_expanded FROM chat_groups WHERE project_id=? ORDER BY created_at");
    if (!g.ok() || !g.text(1, activeProjectId_)) { err(error, db_, "SQLite query prepare failed: "); return groups; }
    int groupRc;
    while ((groupRc = sqlite3_step(g.p)) == SQLITE_ROW) {
        ChatGroup group;
        group.id = col(g.p, 0); group.name = col(g.p, 1); group.expanded = sqlite3_column_int(g.p, 2) != 0;
        Statement c(db_, "SELECT id,title,draft FROM chats WHERE group_id=? AND project_id=? ORDER BY updated_at DESC");
        if (!c.ok() || !c.text(1, group.id) || !c.text(2, activeProjectId_)) { err(error, db_, "SQLite chat query prepare/bind failed: "); return {}; }
        int chatRc;
        while ((chatRc = sqlite3_step(c.p)) == SQLITE_ROW) {
            Chat chat;
            chat.id = col(c.p, 0); chat.groupId = group.id; chat.title = col(c.p, 1); chat.draft = col(c.p, 2);
            Statement files(db_, "SELECT path FROM chat_files WHERE chat_id=? ORDER BY position");
            if (!files.ok() || !files.text(1, chat.id)) { err(error, db_, "SQLite attachment query failed: "); return {}; }
            int fileRc;
            while ((fileRc = sqlite3_step(files.p)) == SQLITE_ROW) chat.attachedFiles.push_back(col(files.p, 0));
            if (fileRc != SQLITE_DONE) { err(error, db_, "SQLite attachment query failed: "); return {}; }
            Statement messages(db_, "SELECT id,role,text,created_at FROM messages WHERE chat_id=? ORDER BY id");
            if (!messages.ok() || !messages.text(1, chat.id)) { err(error, db_, "SQLite message query failed: "); return {}; }
            int messageRc;
            while ((messageRc = sqlite3_step(messages.p)) == SQLITE_ROW) {
                ChatMessage message;
                message.id = sqlite3_column_int64(messages.p, 0);
                message.role = col(messages.p, 1); message.text = col(messages.p, 2);
                message.createdAt = sqlite3_column_int64(messages.p, 3);
                std::string listError;
                message.attachedFiles = loadList(db_, "message_files", "message_id", message.id, &listError);
                if (!listError.empty()) { if (error) *error = listError; return {}; }
                message.toolCalls = loadList(db_, "message_tool_calls", "message_id", message.id, &listError);
                if (!listError.empty()) { if (error) *error = listError; return {}; }
                message.changedFiles = loadList(db_, "message_changed_files", "message_id", message.id, &listError);
                if (!listError.empty()) { if (error) *error = listError; return {}; }
                chat.messages.push_back(std::move(message));
            }
            if (messageRc != SQLITE_DONE) { err(error, db_, "SQLite message query failed: "); return {}; }
            group.chats.push_back(std::move(chat));
        }
        if (chatRc != SQLITE_DONE) { err(error, db_, "SQLite chat query failed: "); return {}; }
        groups.push_back(std::move(group));
    }
    if (groupRc != SQLITE_DONE) { err(error, db_, "SQLite group query failed: "); return {}; }
    return groups;
}
bool ChatStore::saveGroup(const ChatGroup& group, std::string* error) {
    if (!db_) { if (error) *error = "Database is not open."; return false; }
    Transaction transaction(db_);
    if (!transaction.active) { err(error, db_, "SQLite transaction failed: "); return false; }
    Statement q(db_, "INSERT INTO chat_groups(id,name,is_expanded,created_at,project_id) VALUES(?,?,?,?,?) "
                     "ON CONFLICT(id) DO UPDATE SET name=excluded.name,is_expanded=excluded.is_expanded "
                     "WHERE chat_groups.project_id=excluded.project_id");
    if (!q.ok() || !q.text(1, group.id) || !q.text(2, group.name) ||
        sqlite3_bind_int(q.p, 3, group.expanded ? 1 : 0) != SQLITE_OK ||
        sqlite3_bind_int64(q.p, 4, now()) != SQLITE_OK || !q.text(5, activeProjectId_) ||
        sqlite3_step(q.p) != SQLITE_DONE) {
        err(error, db_, "Save group failed: "); return false;
    }
    if (sqlite3_changes(db_) != 1) { if (error) *error = "Group ID belongs to another project."; return false; }
    for (const auto& chat : group.chats) if (!saveChatInTransaction(db_, chat, activeProjectId_, error)) return false;
    if (!transaction.commit()) { err(error, db_, "Save group commit failed: "); return false; }
    return true;
}
bool ChatStore::saveChat(const Chat& chat, std::string* error) {
    if (!db_) { if (error) *error = "Database is not open."; return false; }
    Transaction transaction(db_);
    if (!transaction.active) { err(error, db_, "SQLite transaction failed: "); return false; }
    if (!saveChatInTransaction(db_, chat, activeProjectId_, error)) return false;
    if (!transaction.commit()) { err(error, db_, "Save chat commit failed: "); return false; }
    return true;
}
bool ChatStore::saveDraft(const std::string& id, const std::string& draft,
                          const std::vector<std::string>& files, std::string* error) {
    if (!db_) { if (error) *error = "Database is not open."; return false; }
    Transaction transaction(db_);
    if (!transaction.active) { err(error, db_, "SQLite transaction failed: "); return false; }
    Statement q(db_, "UPDATE chats SET draft=?,updated_at=? WHERE id=? AND project_id=?");
    if (!q.ok() || !q.text(1, draft) || sqlite3_bind_int64(q.p, 2, now()) != SQLITE_OK ||
        !q.text(3, id) || !q.text(4, activeProjectId_) || sqlite3_step(q.p) != SQLITE_DONE) {
        err(error, db_, "Save draft failed: "); return false;
    }
    if (sqlite3_changes(db_) != 1) { if (error) *error = "Chat does not exist in the active project."; return false; }
    Statement del(db_, "DELETE FROM chat_files WHERE chat_id=?");
    if (!del.ok() || !del.text(1, id) || sqlite3_step(del.p) != SQLITE_DONE) {
        err(error, db_, "Delete draft attachments failed: "); return false;
    }
    Statement insert(db_, "INSERT OR IGNORE INTO chat_files(chat_id,path,position) VALUES(?,?,?)");
    if (!insert.ok()) { err(error, db_, "SQLite prepare failed: "); return false; }
    for (std::size_t i = 0; i < files.size(); ++i) {
        sqlite3_reset(insert.p); sqlite3_clear_bindings(insert.p);
        if (!insert.text(1, id) || !insert.text(2, files[i]) ||
            sqlite3_bind_int(insert.p, 3, static_cast<int>(i)) != SQLITE_OK ||
            sqlite3_step(insert.p) != SQLITE_DONE) {
            err(error, db_, "Save draft attachments failed: "); return false;
        }
    }
    if (!transaction.commit()) { err(error, db_, "Save draft commit failed: "); return false; }
    return true;
}
bool ChatStore::appendMessage(const std::string& chatId, const ChatMessage& message, std::string* error) {
    if (!db_) { if (error) *error = "Database is not open."; return false; }
    Transaction transaction(db_);
    if (!transaction.active) { err(error, db_, "SQLite transaction failed: "); return false; }
    Statement owner(db_, "SELECT 1 FROM chats WHERE id=? AND project_id=?");
    if (!owner.ok() || !owner.text(1, chatId) || !owner.text(2, activeProjectId_) ||
        sqlite3_step(owner.p) != SQLITE_ROW) {
        if (error) *error = "Chat does not exist in the active project.";
        return false;
    }
    Statement q(db_, "INSERT INTO messages(chat_id,role,text,created_at) VALUES(?,?,?,?)");
    if (!q.ok() || !q.text(1, chatId) || !q.text(2, message.role) || !q.text(3, message.text) ||
        sqlite3_bind_int64(q.p, 4, message.createdAt ? message.createdAt : now()) != SQLITE_OK ||
        sqlite3_step(q.p) != SQLITE_DONE) {
        err(error, db_, "Append message failed: "); return false;
    }
    const auto id = sqlite3_last_insert_rowid(db_);
    if (!saveList(db_, "message_files", "message_id", id, message.attachedFiles, error) ||
        !saveList(db_, "message_tool_calls", "message_id", id, message.toolCalls, error) ||
        !saveList(db_, "message_changed_files", "message_id", id, message.changedFiles, error)) return false;
    if (!transaction.commit()) { err(error, db_, "Append message commit failed: "); return false; }
    return true;
}
bool ChatStore::createRun(const AgentRunRecord& run, std::string* error) {
    if (!db_) { if (error) *error = "Database is not open."; return false; }
    if (run.id.empty()) { if (error) *error = "Run ID must not be empty."; return false; }
    const std::string projectId = run.projectId.empty() ? activeProjectId_ : run.projectId;
    if (projectId != activeProjectId_) {
        if (error) *error = "Cannot create a run for a different project.";
        return false;
    }
    if (!run.chatId.empty()) {
        Statement owner(db_, "SELECT 1 FROM chats WHERE id=? AND project_id=?");
        if (!owner.ok() || !owner.text(1, run.chatId) || !owner.text(2, activeProjectId_) ||
            sqlite3_step(owner.p) != SQLITE_ROW) {
            if (error) *error = "Run chat does not belong to the active project.";
            return false;
        }
    }
    Statement q(db_, "INSERT INTO agent_runs(id,chat_id,project_id,model_alias,status,started_at,finished_at,error) "
                     "VALUES(?,?,?,?,?,?,?,?)");
    if (!q.ok() || !q.text(1, run.id) ||
        (run.chatId.empty() ? sqlite3_bind_null(q.p, 2) : !q.text(2, run.chatId)) ||
        !q.text(3, projectId) || !q.text(4, run.modelAlias) || !q.text(5, run.status) ||
        sqlite3_bind_int64(q.p, 6, run.startedAt ? run.startedAt : now()) != SQLITE_OK ||
        (run.finishedAt ? sqlite3_bind_int64(q.p, 7, run.finishedAt) : sqlite3_bind_null(q.p, 7)) != SQLITE_OK ||
        !q.text(8, run.error) || sqlite3_step(q.p) != SQLITE_DONE) {
        err(error, db_, "Create agent run failed: "); return false;
    }
    return true;
}
bool ChatStore::updateRun(const std::string& runId, const std::string& status,
                          std::int64_t finishedAt, const std::string& errorText,
                          std::string* error) {
    if (!db_) { if (error) *error = "Database is not open."; return false; }
    if (status != "queued" && status != "running" && status != "completed" &&
        status != "failed" && status != "cancelled") {
        if (error) *error = "Invalid agent run status.";
        return false;
    }
    const bool terminal = status == "completed" || status == "failed" || status == "cancelled";
    const std::int64_t completionTime = terminal ? (finishedAt ? finishedAt : now()) : 0;
    Statement q(db_, "UPDATE agent_runs SET status=?,finished_at=?,error=? WHERE id=? AND project_id=? AND "
                     "(status=? OR (status='queued' AND ? IN ('running','failed','cancelled')) OR "
                     "(status='running' AND ? IN ('completed','failed','cancelled')))");
    if (!q.ok() || !q.text(1, status) ||
        (completionTime ? sqlite3_bind_int64(q.p, 2, completionTime) : sqlite3_bind_null(q.p, 2)) != SQLITE_OK ||
        !q.text(3, errorText) || !q.text(4, runId) || !q.text(5, activeProjectId_) || !q.text(6, status) ||
        !q.text(7, status) || !q.text(8, status) || sqlite3_step(q.p) != SQLITE_DONE) {
        err(error, db_, "Update agent run failed: "); return false;
    }
    if (sqlite3_changes(db_) != 1) {
        if (error) *error = "Agent run does not exist or its lifecycle transition is invalid.";
        return false;
    }
    return true;
}
std::optional<AgentRunRecord> ChatStore::loadRun(const std::string& runId,
                                                           std::string* error) const {
    if (!db_) { if (error) *error = "Database is not open."; return std::nullopt; }
    Statement q(db_, "SELECT id,chat_id,project_id,model_alias,status,started_at,finished_at,error "
                     "FROM agent_runs WHERE id=? AND project_id=?");
    if (!q.ok() || !q.text(1, runId) || !q.text(2, activeProjectId_)) {
        err(error, db_, "Load agent run failed: "); return std::nullopt;
    }
    const int rc = sqlite3_step(q.p);
    if (rc == SQLITE_DONE) return std::nullopt;
    if (rc != SQLITE_ROW) { err(error, db_, "Load agent run failed: "); return std::nullopt; }
    AgentRunRecord run;
    run.id = col(q.p, 0);
    run.chatId = col(q.p, 1);
    run.projectId = col(q.p, 2);
    run.modelAlias = col(q.p, 3);
    run.status = col(q.p, 4);
    run.startedAt = sqlite3_column_int64(q.p, 5);
    run.finishedAt = sqlite3_column_type(q.p, 6) == SQLITE_NULL ? 0 : sqlite3_column_int64(q.p, 6);
    run.error = col(q.p, 7);
    return run;
}
bool ChatStore::appendRunEvent(const RunEventRecord& event, std::string* error) {
    if (!db_) { if (error) *error = "Database is not open."; return false; }
    if (event.runId.empty() || event.eventType.empty() || event.sequence < 0) {
        if (error) *error = "Run event requires a run ID, event type and non-negative sequence.";
        return false;
    }
    Transaction transaction(db_);
    if (!transaction.active) { err(error, db_, "Append run event transaction failed: "); return false; }
    {
        Statement owner(db_, "SELECT 1 FROM agent_runs WHERE id=? AND project_id=?");
        if (!owner.ok() || !owner.text(1, event.runId) || !owner.text(2, activeProjectId_) ||
            sqlite3_step(owner.p) != SQLITE_ROW) {
            if (error) *error = "Run does not belong to the active project.";
            return false;
        }
    }
    std::int64_t expectedSequence = 0;
    {
        Statement last(db_, "SELECT COALESCE(MAX(sequence),-1) FROM run_events WHERE run_id=?");
        if (!last.ok() || !last.text(1, event.runId) || sqlite3_step(last.p) != SQLITE_ROW) {
            err(error, db_, "Read run event sequence failed: "); return false;
        }
        expectedSequence = sqlite3_column_int64(last.p, 0) + 1;
    }
    if (event.sequence != expectedSequence) {
        if (error) *error = "Run event sequence must append at the next expected position.";
        return false;
    }
    Statement q(db_, "INSERT INTO run_events(run_id,sequence,event_type,payload,created_at) VALUES(?,?,?,?,?)");
    if (!q.ok() || !q.text(1, event.runId) ||
        sqlite3_bind_int64(q.p, 2, event.sequence) != SQLITE_OK ||
        !q.text(3, event.eventType) || !q.text(4, event.payload) ||
        sqlite3_bind_int64(q.p, 5, event.createdAt ? event.createdAt : now()) != SQLITE_OK ||
        sqlite3_step(q.p) != SQLITE_DONE) {
        err(error, db_, "Append run event failed: "); return false;
    }
    if (!transaction.commit()) { err(error, db_, "Append run event commit failed: "); return false; }
    return true;
}
std::vector<RunEventRecord> ChatStore::loadRunEvents(const std::string& runId,
                                                      std::string* error) const {
    std::vector<RunEventRecord> events;
    if (!db_) { if (error) *error = "Database is not open."; return events; }
    Statement q(db_, "SELECT e.id,e.run_id,e.sequence,e.event_type,e.payload,e.created_at "
                     "FROM run_events e JOIN agent_runs r ON r.id=e.run_id WHERE e.run_id=? AND r.project_id=? ORDER BY e.sequence");
    if (!q.ok() || !q.text(1, runId) || !q.text(2, activeProjectId_)) { err(error, db_, "Load run events failed: "); return events; }
    int rc;
    while ((rc = sqlite3_step(q.p)) == SQLITE_ROW) {
        RunEventRecord event;
        event.id = sqlite3_column_int64(q.p, 0);
        event.runId = col(q.p, 1);
        event.sequence = sqlite3_column_int64(q.p, 2);
        event.eventType = col(q.p, 3);
        event.payload = col(q.p, 4);
        event.createdAt = sqlite3_column_int64(q.p, 5);
        events.push_back(std::move(event));
    }
    if (rc != SQLITE_DONE) err(error, db_, "Load run events failed: ");
    return events;
}
bool ChatStore::createCommandApproval(const CommandApprovalRecord& approval, std::string* error) {
    if (!db_) { if (error) *error = "Database is not open."; return false; }
    if (approval.id.empty() || approval.runId.empty() || approval.commandId < 0 ||
        approval.program.empty() || approval.decision != "pending") {
        if (error) *error = "A new command approval requires IDs, a program and pending decision.";
        return false;
    }
    {
        Statement owner(db_, "SELECT 1 FROM agent_runs WHERE id=? AND project_id=?");
        if (!owner.ok() || !owner.text(1, approval.runId) || !owner.text(2, activeProjectId_) ||
            sqlite3_step(owner.p) != SQLITE_ROW) {
            if (error) *error = "Command approval run does not belong to the active project.";
            return false;
        }
    }
    Statement q(db_, "INSERT INTO command_approvals(id,run_id,command_id,program,arguments_json,"
                     "working_directory,sandbox_profile,decision,requested_at,decided_at,risk_level,"
                     "risk_reasons,destructive,network_capable,credential_sensitive,long_running) "
                     "VALUES(?,?,?,?,?,?,?,?,?,NULL,?,?,?,?,?,?)");
    if (!q.ok() || !q.text(1, approval.id) || !q.text(2, approval.runId) ||
        sqlite3_bind_int(q.p, 3, approval.commandId) != SQLITE_OK ||
        !q.text(4, approval.program) || !q.text(5, approval.argumentsJson) ||
        !q.text(6, approval.workingDirectory) || !q.text(7, approval.sandboxProfile) ||
        !q.text(8, approval.decision) ||
        sqlite3_bind_int64(q.p, 9, approval.requestedAt ? approval.requestedAt : now()) != SQLITE_OK ||
        !q.text(10, approval.riskLevel) || !q.text(11, approval.riskReasons) ||
        sqlite3_bind_int(q.p, 12, approval.destructive ? 1 : 0) != SQLITE_OK ||
        sqlite3_bind_int(q.p, 13, approval.networkCapable ? 1 : 0) != SQLITE_OK ||
        sqlite3_bind_int(q.p, 14, approval.credentialSensitive ? 1 : 0) != SQLITE_OK ||
        sqlite3_bind_int(q.p, 15, approval.longRunning ? 1 : 0) != SQLITE_OK ||
        sqlite3_step(q.p) != SQLITE_DONE) {
        err(error, db_, "Create command approval failed: "); return false;
    }
    return true;
}
bool ChatStore::resolveCommandApproval(const std::string& approvalId, const std::string& decision,
                                       std::int64_t decidedAt, std::string* error) {
    if (!db_) { if (error) *error = "Database is not open."; return false; }
    if (decision != "allowed" && decision != "denied" && decision != "cancelled") {
        if (error) *error = "Command approval decision must be allowed, denied or cancelled.";
        return false;
    }
    Statement q(db_, "UPDATE command_approvals SET decision=?,decided_at=?,"
                     "execution_status=CASE ? WHEN 'allowed' THEN 'running' "
                     "WHEN 'denied' THEN 'denied' ELSE 'cancelled' END "
                     "WHERE id=? AND decision='pending' AND EXISTS "
                     "(SELECT 1 FROM agent_runs r WHERE r.id=command_approvals.run_id AND r.project_id=?)");
    if (!q.ok() || !q.text(1, decision) ||
        sqlite3_bind_int64(q.p, 2, decidedAt ? decidedAt : now()) != SQLITE_OK ||
        !q.text(3, decision) || !q.text(4, approvalId) || !q.text(5, activeProjectId_) ||
        sqlite3_step(q.p) != SQLITE_DONE) {
        err(error, db_, "Resolve command approval failed: "); return false;
    }
    if (sqlite3_changes(db_) != 1) {
        if (error) *error = "Command approval does not exist or is no longer pending.";
        return false;
    }
    return true;
}
bool ChatStore::completeCommandExecution(const std::string& approvalId, int exitCode, bool timedOut, bool cancelled,
                                               const std::string& standardOutput,
                                               const std::string& standardError,
                                               std::int64_t completedAt, std::string* error) {
    if (!db_) { if (error) *error = "Database is not open."; return false; }
    const std::string executionStatus = cancelled ? "cancelled" : (timedOut ? "timed_out" : (exitCode == 0 ? "completed" : "failed"));
    constexpr std::size_t maxCapturedBytes = 64 * 1024;
    const std::string boundedOutput = standardOutput.substr(0, maxCapturedBytes);
    const std::string boundedError = standardError.substr(0, maxCapturedBytes);
    Statement q(db_, "UPDATE command_approvals SET execution_status=?,exit_code=?,timed_out=?,"
                     "stdout=?,stderr=?,completed_at=? "
                     "WHERE id=? AND decision='allowed' AND execution_status='running' AND EXISTS "
                     "(SELECT 1 FROM agent_runs r WHERE r.id=command_approvals.run_id AND r.project_id=?)");
    if (!q.ok() || !q.text(1, executionStatus) ||
        sqlite3_bind_int(q.p, 2, exitCode) != SQLITE_OK ||
        sqlite3_bind_int(q.p, 3, timedOut ? 1 : 0) != SQLITE_OK ||
        !q.text(4, boundedOutput) || !q.text(5, boundedError) ||
        sqlite3_bind_int64(q.p, 6, completedAt ? completedAt : now()) != SQLITE_OK ||
        !q.text(7, approvalId) || !q.text(8, activeProjectId_) || sqlite3_step(q.p) != SQLITE_DONE) {
        err(error, db_, "Persist command execution result failed: "); return false;
    }
    if (sqlite3_changes(db_) != 1) {
        if (error) *error = "Command approval is not an executing, allowed invocation.";
        return false;
    }
    return true;
}
bool ChatStore::recoverInterruptedState(RecoverySummary* summary, std::string* error) {
    if (!db_) { if (error) *error = "Database is not open."; return false; }
    RecoverySummary recovered;
    struct InterruptedApproval {
        std::string id;
        std::string runId;
        std::string decision;
        std::string executionStatus;
    };
    std::vector<InterruptedApproval> approvals;
    std::vector<std::string> runs;
    {
        Statement q(db_, "SELECT id,run_id,decision,execution_status FROM command_approvals "
                         "WHERE decision='pending' OR (decision='allowed' AND execution_status='running')");
        if (!q.ok()) { err(error, db_, "Find interrupted approvals failed: "); return false; }
        int rc;
        while ((rc = sqlite3_step(q.p)) == SQLITE_ROW) {
            approvals.push_back({col(q.p, 0), col(q.p, 1), col(q.p, 2), col(q.p, 3)});
        }
        if (rc != SQLITE_DONE) { err(error, db_, "Read interrupted approvals failed: "); return false; }
    }
    {
        Statement q(db_, "SELECT id FROM agent_runs WHERE status IN ('queued','running')");
        if (!q.ok()) { err(error, db_, "Find interrupted runs failed: "); return false; }
        int rc;
        while ((rc = sqlite3_step(q.p)) == SQLITE_ROW) runs.push_back(col(q.p, 0));
        if (rc != SQLITE_DONE) { err(error, db_, "Read interrupted runs failed: "); return false; }
    }

    const std::int64_t recoveredAt = now();
    Transaction transaction(db_);
    if (!transaction.active) { err(error, db_, "Begin interrupted-state recovery failed: "); return false; }
    auto appendRecoveryEvent = [&](const std::string& runId, const std::string& type,
                                   const std::string& payload) -> bool {
        Statement q(db_, "INSERT INTO run_events(run_id,sequence,event_type,payload,created_at) "
                         "VALUES(?,COALESCE((SELECT MAX(sequence)+1 FROM run_events WHERE run_id=?),0),?,?,?)");
        return q.ok() && q.text(1, runId) && q.text(2, runId) && q.text(3, type) &&
               q.text(4, payload) && sqlite3_bind_int64(q.p, 5, recoveredAt) == SQLITE_OK &&
               sqlite3_step(q.p) == SQLITE_DONE;
    };

    for (const auto& approval : approvals) {
        if (approval.decision == "pending") {
            Statement q(db_, "UPDATE command_approvals SET decision='cancelled',execution_status='cancelled',"
                             "decided_at=?,completed_at=? WHERE id=? AND decision='pending'");
            if (!q.ok() || sqlite3_bind_int64(q.p, 1, recoveredAt) != SQLITE_OK ||
                sqlite3_bind_int64(q.p, 2, recoveredAt) != SQLITE_OK || !q.text(3, approval.id) ||
                sqlite3_step(q.p) != SQLITE_DONE) {
                err(error, db_, "Cancel stale command approval failed: "); return false;
            }
            if (sqlite3_changes(db_) == 1) {
                ++recovered.cancelledApprovals;
                if (!appendRecoveryEvent(approval.runId, "command_approval_cancelled_on_recovery", approval.id)) {
                    err(error, db_, "Record stale approval recovery event failed: "); return false;
                }
            }
        } else if (approval.decision == "allowed" && approval.executionStatus == "running") {
            const std::string note = "Execution result unavailable: application stopped before the result was persisted.";
            Statement q(db_, "UPDATE command_approvals SET execution_status='unknown',"
                             "stderr=CASE WHEN stderr='' THEN ? ELSE stderr || char(10) || ? END,"
                             "completed_at=? WHERE id=? AND decision='allowed' AND execution_status='running'");
            if (!q.ok() || !q.text(1, note) || !q.text(2, note) ||
                sqlite3_bind_int64(q.p, 3, recoveredAt) != SQLITE_OK || !q.text(4, approval.id) ||
                sqlite3_step(q.p) != SQLITE_DONE) {
                err(error, db_, "Mark interrupted command result unknown failed: "); return false;
            }
            if (sqlite3_changes(db_) == 1) {
                ++recovered.unknownCommandResults;
                if (!appendRecoveryEvent(approval.runId, "command_execution_unknown_on_recovery", approval.id)) {
                    err(error, db_, "Record interrupted command event failed: "); return false;
                }
            }
        }
    }

    {
        Statement q(db_, "UPDATE write_proposals SET status='unknown',resolved_at=? WHERE status='approved'");
        if (!q.ok() || sqlite3_bind_int64(q.p, 1, recoveredAt) != SQLITE_OK ||
            sqlite3_step(q.p) != SQLITE_DONE) {
            err(error, db_, "Mark interrupted write proposals unknown failed: "); return false;
        }
        recovered.unknownWriteProposals = static_cast<std::size_t>(sqlite3_changes(db_));
    }

    for (const auto& runId : runs) {
        const std::string note = "Run interrupted because the application stopped before completion.";
        Statement q(db_, "UPDATE agent_runs SET status='failed',finished_at=?,"
                         "error=CASE WHEN error='' THEN ? ELSE error || char(10) || ? END "
                         "WHERE id=? AND status IN ('queued','running')");
        if (!q.ok() || sqlite3_bind_int64(q.p, 1, recoveredAt) != SQLITE_OK ||
            !q.text(2, note) || !q.text(3, note) || !q.text(4, runId) ||
            sqlite3_step(q.p) != SQLITE_DONE) {
            err(error, db_, "Mark interrupted agent run failed: "); return false;
        }
        if (sqlite3_changes(db_) == 1) {
            ++recovered.interruptedRuns;
            if (!appendRecoveryEvent(runId, "run_interrupted_on_recovery", note)) {
                err(error, db_, "Record interrupted run event failed: "); return false;
            }
        }
    }

    if (!transaction.commit()) { err(error, db_, "Commit interrupted-state recovery failed: "); return false; }
    if (summary) *summary = recovered;
    return true;
}
std::vector<CommandApprovalRecord> ChatStore::loadCommandApprovals(const std::string& runId,
                                                                    std::string* error) const {
    std::vector<CommandApprovalRecord> approvals;
    if (!db_) { if (error) *error = "Database is not open."; return approvals; }
    Statement q(db_, "SELECT id,run_id,command_id,program,arguments_json,working_directory,"
                     "sandbox_profile,decision,requested_at,decided_at,risk_level,risk_reasons,"
                     "destructive,network_capable,credential_sensitive,long_running,execution_status,"
                     "exit_code,timed_out,stdout,stderr,completed_at "
                     "FROM command_approvals WHERE run_id=? AND EXISTS "
                     "(SELECT 1 FROM agent_runs r WHERE r.id=command_approvals.run_id AND r.project_id=?) "
                     "ORDER BY requested_at,id");
    if (!q.ok() || !q.text(1, runId) || !q.text(2, activeProjectId_)) { err(error, db_, "Load command approvals failed: "); return approvals; }
    int rc;
    while ((rc = sqlite3_step(q.p)) == SQLITE_ROW) {
        CommandApprovalRecord approval;
        approval.id = col(q.p, 0);
        approval.runId = col(q.p, 1);
        approval.commandId = sqlite3_column_int(q.p, 2);
        approval.program = col(q.p, 3);
        approval.argumentsJson = col(q.p, 4);
        approval.workingDirectory = col(q.p, 5);
        approval.sandboxProfile = col(q.p, 6);
        approval.decision = col(q.p, 7);
        approval.requestedAt = sqlite3_column_int64(q.p, 8);
        approval.decidedAt = sqlite3_column_type(q.p, 9) == SQLITE_NULL ? 0 : sqlite3_column_int64(q.p, 9);
        approval.riskLevel = col(q.p, 10);
        approval.riskReasons = col(q.p, 11);
        approval.destructive = sqlite3_column_int(q.p, 12) != 0;
        approval.networkCapable = sqlite3_column_int(q.p, 13) != 0;
        approval.credentialSensitive = sqlite3_column_int(q.p, 14) != 0;
        approval.longRunning = sqlite3_column_int(q.p, 15) != 0;
        approval.executionStatus = col(q.p, 16);
        approval.exitCode = sqlite3_column_type(q.p, 17) == SQLITE_NULL ? -1 : sqlite3_column_int(q.p, 17);
        approval.timedOut = sqlite3_column_int(q.p, 18) != 0;
        approval.standardOutput = col(q.p, 19);
        approval.standardError = col(q.p, 20);
        approval.completedAt = sqlite3_column_type(q.p, 21) == SQLITE_NULL ? 0 : sqlite3_column_int64(q.p, 21);
        approvals.push_back(std::move(approval));
    }
    if (rc != SQLITE_DONE) err(error, db_, "Load command approvals failed: ");
    return approvals;
}
bool ChatStore::createWriteProposal(const WriteProposalRecord& proposal, std::string* error) {
    if (!db_) { if (error) *error = "Database is not open."; return false; }
    if (proposal.id.empty() || proposal.runId.empty() || proposal.filePath.empty()) {
        if (error) *error = "Write proposal requires an ID, run ID and file path.";
        return false;
    }
    constexpr std::size_t maxProposalBytes = 16 * 1024 * 1024;
    if (proposal.proposedContent.size() > maxProposalBytes || proposal.baseContent.size() > maxProposalBytes) {
        if (error) *error = "Write proposal exceeds the 16 MiB content safety limit.";
        return false;
    }
    Statement count(db_, "SELECT COUNT(*) FROM write_proposals WHERE project_id=? AND status='pending'");
    if (!count.ok() || !count.text(1, activeProjectId_) || sqlite3_step(count.p) != SQLITE_ROW) {
        err(error, db_, "Count pending write proposals failed: "); return false;
    }
    if (sqlite3_column_int(count.p, 0) >= 8) {
        if (error) *error = "The project already has 8 pending write proposals; review them before adding more.";
        return false;
    }
    Statement owner(db_, "SELECT 1 FROM agent_runs WHERE id=? AND project_id=?");
    if (!owner.ok() || !owner.text(1, proposal.runId) || !owner.text(2, activeProjectId_) ||
        sqlite3_step(owner.p) != SQLITE_ROW) {
        if (error) *error = "Write proposal run does not belong to the active project.";
        return false;
    }
    if (!proposal.chatId.empty()) {
        Statement chat(db_, "SELECT 1 FROM chats WHERE id=? AND project_id=?");
        if (!chat.ok() || !chat.text(1, proposal.chatId) || !chat.text(2, activeProjectId_) ||
            sqlite3_step(chat.p) != SQLITE_ROW) {
            if (error) *error = "Write proposal chat does not belong to the active project.";
            return false;
        }
    }
    Statement q(db_, "INSERT INTO write_proposals(id,project_id,run_id,chat_id,file_path,proposed_content,"
                     "base_content,base_existed,reason,status,created_at) VALUES(?,?,?,?,?,?,?,?,?,'pending',?)");
    if (!q.ok() || !q.text(1, proposal.id) || !q.text(2, activeProjectId_) ||
        !q.text(3, proposal.runId) ||
        (proposal.chatId.empty() ? sqlite3_bind_null(q.p, 4) : !q.text(4, proposal.chatId)) ||
        !q.text(5, proposal.filePath) || !q.text(6, proposal.proposedContent) ||
        !q.text(7, proposal.baseContent) ||
        sqlite3_bind_int(q.p, 8, proposal.baseExisted ? 1 : 0) != SQLITE_OK ||
        !q.text(9, proposal.reason) ||
        sqlite3_bind_int64(q.p, 10, proposal.createdAt ? proposal.createdAt : now()) != SQLITE_OK ||
        sqlite3_step(q.p) != SQLITE_DONE) {
        err(error, db_, "Create write proposal failed: "); return false;
    }
    return true;
}

bool ChatStore::resolveWriteProposal(const std::string& proposalId, const std::string& status,
                                     std::string* error) {
    if (!db_) { if (error) *error = "Database is not open."; return false; }
    if (status != "approved" && status != "applied" && status != "rejected" &&
        status != "stale" && status != "failed" && status != "unknown") {
        if (error) *error = "Invalid write proposal status.";
        return false;
    }
    Statement q(db_, "UPDATE write_proposals SET status=?,resolved_at=? WHERE id=? AND project_id=? "
                     "AND status IN ('pending','approved')");
    if (!q.ok() || !q.text(1, status) ||
        sqlite3_bind_int64(q.p, 2, now()) != SQLITE_OK ||
        !q.text(3, proposalId) || !q.text(4, activeProjectId_) ||
        sqlite3_step(q.p) != SQLITE_DONE) {
        err(error, db_, "Resolve write proposal failed: "); return false;
    }
    if (sqlite3_changes(db_) != 1) {
        if (error) *error = "Write proposal is no longer pending in the active project.";
        return false;
    }
    return true;
}

std::vector<WriteProposalRecord> ChatStore::loadPendingWriteProposals(std::string* error) const {
    std::vector<WriteProposalRecord> proposals;
    if (!db_) { if (error) *error = "Database is not open."; return proposals; }
    Statement q(db_, "SELECT id,run_id,COALESCE(chat_id,''),file_path,proposed_content,base_content,"
                     "reason,status,base_existed,created_at,COALESCE(resolved_at,0) "
                     "FROM write_proposals WHERE project_id=? AND status='pending' ORDER BY created_at,id");
    if (!q.ok() || !q.text(1, activeProjectId_)) {
        err(error, db_, "Prepare pending write proposal query failed: "); return proposals;
    }
    for (;;) {
        const int rc = sqlite3_step(q.p);
        if (rc == SQLITE_DONE) break;
        if (rc != SQLITE_ROW) { err(error, db_, "Load pending write proposals failed: "); proposals.clear(); return proposals; }
        WriteProposalRecord proposal;
        proposal.id = col(q.p, 0);
        proposal.runId = col(q.p, 1);
        proposal.chatId = col(q.p, 2);
        proposal.filePath = col(q.p, 3);
        proposal.proposedContent = col(q.p, 4);
        proposal.baseContent = col(q.p, 5);
        proposal.reason = col(q.p, 6);
        proposal.status = col(q.p, 7);
        proposal.baseExisted = sqlite3_column_int(q.p, 8) != 0;
        proposal.createdAt = sqlite3_column_int64(q.p, 9);
        proposal.resolvedAt = sqlite3_column_int64(q.p, 10);
        proposals.push_back(std::move(proposal));
    }
    return proposals;
}

bool ChatStore::saveAppState(const std::string& key, const std::string& value, std::string* error) {
    if (!db_) { if (error) *error = "Database is not open."; return false; }
    Statement q(db_, "INSERT INTO app_state(key,value,updated_at) VALUES(?,?,?) "
                     "ON CONFLICT(key) DO UPDATE SET value=excluded.value,updated_at=excluded.updated_at");
    if (!q.ok() || !q.text(1, key) || !q.text(2, value) ||
        sqlite3_bind_int64(q.p, 3, now()) != SQLITE_OK || sqlite3_step(q.p) != SQLITE_DONE) {
        err(error, db_, "Save app state failed: "); return false;
    }
    return true;
}
bool ChatStore::saveEditorRecovery(const std::string& filePath, const std::string& bufferContent,
                                    const std::string& baseContent, bool baseExisted,
                                    std::string* error) {
    if (!db_) { if (error) *error = "Database is not open."; return false; }
    if (filePath.empty()) { if (error) *error = "Editor recovery requires a project-relative file path."; return false; }
    constexpr std::size_t maxRecoveryBytes = 16 * 1024 * 1024;
    if (bufferContent.size() > maxRecoveryBytes || baseContent.size() > maxRecoveryBytes) {
        if (error) *error = "Editor recovery snapshot exceeds the 16 MiB safety limit.";
        return false;
    }
    Statement q(db_, "INSERT INTO editor_recovery(project_id,file_path,buffer_content,base_content,base_existed,updated_at) "
                     "VALUES(?,?,?,?,?,?) ON CONFLICT(project_id) DO UPDATE SET "
                     "file_path=excluded.file_path,buffer_content=excluded.buffer_content,"
                     "base_content=excluded.base_content,base_existed=excluded.base_existed,updated_at=excluded.updated_at");
    if (!q.ok() || !q.text(1, activeProjectId_) || !q.text(2, filePath) ||
        !q.text(3, bufferContent) || !q.text(4, baseContent) ||
        sqlite3_bind_int(q.p, 5, baseExisted ? 1 : 0) != SQLITE_OK ||
        sqlite3_bind_int64(q.p, 6, now()) != SQLITE_OK || sqlite3_step(q.p) != SQLITE_DONE) {
        err(error, db_, "Save editor recovery snapshot failed: "); return false;
    }
    return true;
}

std::optional<EditorRecoveryRecord> ChatStore::loadEditorRecovery(std::string* error) const {
    if (!db_) { if (error) *error = "Database is not open."; return std::nullopt; }
    Statement q(db_, "SELECT file_path,buffer_content,base_content,base_existed,updated_at "
                     "FROM editor_recovery WHERE project_id=?");
    if (!q.ok() || !q.text(1, activeProjectId_)) {
        err(error, db_, "Prepare editor recovery lookup failed: "); return std::nullopt;
    }
    const int rc = sqlite3_step(q.p);
    if (rc == SQLITE_DONE) return std::nullopt;
    if (rc != SQLITE_ROW) { err(error, db_, "Load editor recovery snapshot failed: "); return std::nullopt; }
    EditorRecoveryRecord record;
    record.filePath = col(q.p, 0);
    record.bufferContent = col(q.p, 1);
    record.baseContent = col(q.p, 2);
    record.baseExisted = sqlite3_column_int(q.p, 3) != 0;
    record.updatedAt = sqlite3_column_int64(q.p, 4);
    return record;
}

bool ChatStore::clearEditorRecovery(std::string* error) {
    if (!db_) { if (error) *error = "Database is not open."; return false; }
    Statement q(db_, "DELETE FROM editor_recovery WHERE project_id=?");
    if (!q.ok() || !q.text(1, activeProjectId_) || sqlite3_step(q.p) != SQLITE_DONE) {
        err(error, db_, "Clear editor recovery snapshot failed: "); return false;
    }
    return true;
}

std::string ChatStore::loadAppState(const std::string& key, std::string* error) const {
    if (!db_) { if (error) *error = "Database is not open."; return {}; }
    Statement q(db_, "SELECT value FROM app_state WHERE key=?");
    if (!q.ok() || !q.text(1, key)) { err(error, db_, "Load app state prepare/bind failed: "); return {}; }
    const int rc = sqlite3_step(q.p);
    if (rc == SQLITE_ROW) return col(q.p, 0);
    if (rc != SQLITE_DONE) err(error, db_, "Load app state failed: ");
    return {};
}
}
