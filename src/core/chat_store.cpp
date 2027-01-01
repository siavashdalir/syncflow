#include "syncflow/core/chat_store.hpp"
#include <ctime>
#include <sstream>

namespace syncflow {
namespace {
void err(std::string* out, sqlite3* db, const char* prefix) { if (out) *out = std::string(prefix) + (db ? sqlite3_errmsg(db) : "database unavailable"); }
struct Statement {
    sqlite3_stmt* p = nullptr;
    Statement(sqlite3* db, const char* sql) { sqlite3_prepare_v2(db, sql, -1, &p, nullptr); }
    ~Statement() { if (p) sqlite3_finalize(p); }
    bool ok() const { return p != nullptr; }
    void text(int n, const std::string& s) { sqlite3_bind_text(p,n,s.c_str(),(int)s.size(),SQLITE_TRANSIENT); }
};
std::string col(sqlite3_stmt* s, int i) { const auto* p=sqlite3_column_text(s,i); return p?reinterpret_cast<const char*>(p):""; }
std::int64_t now() { return (std::int64_t)std::time(nullptr); }
void saveList(sqlite3* db, const char* table, const char* fk, std::int64_t id, const std::vector<std::string>& values) {
    std::string del="DELETE FROM "+std::string(table)+" WHERE "+fk+"=?"; Statement d(db,del.c_str()); sqlite3_bind_int64(d.p,1,id); sqlite3_step(d.p);
    std::string ins="INSERT INTO "+std::string(table)+"("+fk+",value,position) VALUES(?,?,?)";
    for(size_t i=0;i<values.size();++i){Statement q(db,ins.c_str());sqlite3_bind_int64(q.p,1,id);q.text(2,values[i]);sqlite3_bind_int(q.p,3,(int)i);sqlite3_step(q.p);}
}
std::vector<std::string> loadList(sqlite3* db,const char* table,const char* fk,std::int64_t id){
    std::vector<std::string> r;std::string sql="SELECT value FROM "+std::string(table)+" WHERE "+fk+"=? ORDER BY position";Statement q(db,sql.c_str());sqlite3_bind_int64(q.p,1,id);while(sqlite3_step(q.p)==SQLITE_ROW)r.push_back(col(q.p,0));return r;
}
}
ChatStore::~ChatStore(){close();}
bool ChatStore::open(const std::string& path,std::string* error){close();path_=path;if(sqlite3_open_v2(path.c_str(),&db_,SQLITE_OPEN_READWRITE|SQLITE_OPEN_CREATE|SQLITE_OPEN_FULLMUTEX,nullptr)!=SQLITE_OK){err(error,db_,"SQLite open failed: ");close();return false;}sqlite3_busy_timeout(db_,5000);sqlite3_exec(db_,"PRAGMA foreign_keys=ON; PRAGMA journal_mode=WAL; PRAGMA synchronous=NORMAL;",nullptr,nullptr,nullptr);return ensureSchema(error);}
void ChatStore::close(){if(db_){sqlite3_close(db_);db_=nullptr;}}
bool ChatStore::ensureSchema(std::string* error){
 if(!db_){if(error)*error="Database is not open.";return false;}
 const char* ddl=R"SQL(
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
 if(sqlite3_exec(db_,ddl,nullptr,nullptr,nullptr)!=SQLITE_OK){err(error,db_,"SQLite schema failed: ");return false;}return true;
}
std::vector<ChatGroup> ChatStore::loadGroups(std::string* error) const {
 std::vector<ChatGroup> groups;if(!db_){if(error)*error="Database is not open.";return groups;}
 Statement g(db_,"SELECT id,name,is_expanded FROM chat_groups ORDER BY created_at");if(!g.ok()){err(error,db_,"SQLite query failed: ");return groups;}
 while(sqlite3_step(g.p)==SQLITE_ROW){ChatGroup group;group.id=col(g.p,0);group.name=col(g.p,1);group.expanded=sqlite3_column_int(g.p,2)!=0;
  Statement c(db_,"SELECT id,title,draft FROM chats WHERE group_id=? ORDER BY updated_at DESC");c.text(1,group.id);
  while(sqlite3_step(c.p)==SQLITE_ROW){Chat chat;chat.id=col(c.p,0);chat.groupId=group.id;chat.title=col(c.p,1);chat.draft=col(c.p,2);
   Statement f(db_,"SELECT path FROM chat_files WHERE chat_id=? ORDER BY position");f.text(1,chat.id);while(sqlite3_step(f.p)==SQLITE_ROW)chat.attachedFiles.push_back(col(f.p,0));
   Statement m(db_,"SELECT id,role,text,created_at FROM messages WHERE chat_id=? ORDER BY id");m.text(1,chat.id);
   while(sqlite3_step(m.p)==SQLITE_ROW){ChatMessage msg;msg.id=sqlite3_column_int64(m.p,0);msg.role=col(m.p,1);msg.text=col(m.p,2);msg.createdAt=sqlite3_column_int64(m.p,3);msg.attachedFiles=loadList(db_,"message_files","message_id",msg.id);msg.toolCalls=loadList(db_,"message_tool_calls","message_id",msg.id);msg.changedFiles=loadList(db_,"message_changed_files","message_id",msg.id);chat.messages.push_back(std::move(msg));}
   group.chats.push_back(std::move(chat));
  }
  groups.push_back(std::move(group));
 }
 return groups;
}
bool ChatStore::saveGroup(const ChatGroup& g,std::string* error){if(!db_)return false;Statement q(db_,"INSERT INTO chat_groups(id,name,is_expanded,created_at) VALUES(?,?,?,?) ON CONFLICT(id) DO UPDATE SET name=excluded.name,is_expanded=excluded.is_expanded");if(!q.ok()){err(error,db_,"SQLite prepare failed: ");return false;}q.text(1,g.id);q.text(2,g.name);sqlite3_bind_int(q.p,3,g.expanded?1:0);sqlite3_bind_int64(q.p,4,now());if(sqlite3_step(q.p)!=SQLITE_DONE){err(error,db_,"Save group failed: ");return false;}for(const auto& c:g.chats)if(!saveChat(c,error))return false;return true;}
bool ChatStore::saveChat(const Chat& c,std::string* error){if(!db_)return false;Statement q(db_,"INSERT INTO chats(id,group_id,title,draft,updated_at) VALUES(?,?,?,?,?) ON CONFLICT(id) DO UPDATE SET group_id=excluded.group_id,title=excluded.title,draft=excluded.draft,updated_at=excluded.updated_at");if(!q.ok()){err(error,db_,"SQLite prepare failed: ");return false;}q.text(1,c.id);q.text(2,c.groupId);q.text(3,c.title);q.text(4,c.draft);sqlite3_bind_int64(q.p,5,now());if(sqlite3_step(q.p)!=SQLITE_DONE){err(error,db_,"Save chat failed: ");return false;}Statement d(db_,"DELETE FROM chat_files WHERE chat_id=?");d.text(1,c.id);sqlite3_step(d.p);Statement i(db_,"INSERT INTO chat_files(chat_id,path,position) VALUES(?,?,?)");for(size_t n=0;n<c.attachedFiles.size();++n){sqlite3_reset(i.p);sqlite3_clear_bindings(i.p);i.text(1,c.id);i.text(2,c.attachedFiles[n]);sqlite3_bind_int(i.p,3,(int)n);sqlite3_step(i.p);}return true;}
bool ChatStore::saveDraft(const std::string& id,const std::string& draft,const std::vector<std::string>& files,std::string* error){if(!db_)return false;Statement q(db_,"UPDATE chats SET draft=?,updated_at=? WHERE id=?");q.text(1,draft);sqlite3_bind_int64(q.p,2,now());q.text(3,id);if(sqlite3_step(q.p)!=SQLITE_DONE){err(error,db_,"Save draft failed: ");return false;}Statement d(db_,"DELETE FROM chat_files WHERE chat_id=?");d.text(1,id);sqlite3_step(d.p);for(size_t n=0;n<files.size();++n){Statement i(db_,"INSERT OR IGNORE INTO chat_files(chat_id,path,position) VALUES(?,?,?)");i.text(1,id);i.text(2,files[n]);sqlite3_bind_int(i.p,3,(int)n);sqlite3_step(i.p);}return true;}
bool ChatStore::appendMessage(const std::string& chatId,const ChatMessage& m,std::string* error){if(!db_)return false;Statement q(db_,"INSERT INTO messages(chat_id,role,text,created_at) VALUES(?,?,?,?)");q.text(1,chatId);q.text(2,m.role);q.text(3,m.text);sqlite3_bind_int64(q.p,4,m.createdAt?m.createdAt:now());if(sqlite3_step(q.p)!=SQLITE_DONE){err(error,db_,"Append message failed: ");return false;}auto id=sqlite3_last_insert_rowid(db_);saveList(db_,"message_files","message_id",id,m.attachedFiles);saveList(db_,"message_tool_calls","message_id",id,m.toolCalls);saveList(db_,"message_changed_files","message_id",id,m.changedFiles);return true;}
bool ChatStore::saveAppState(const std::string& key,const std::string& value,std::string* error){if(!db_)return false;Statement q(db_,"INSERT INTO app_state(key,value,updated_at) VALUES(?,?,?) ON CONFLICT(key) DO UPDATE SET value=excluded.value,updated_at=excluded.updated_at");q.text(1,key);q.text(2,value);sqlite3_bind_int64(q.p,3,now());if(sqlite3_step(q.p)!=SQLITE_DONE){err(error,db_,"Save app state failed: ");return false;}return true;}
std::string ChatStore::loadAppState(const std::string& key,std::string* error) const{if(!db_)return {};Statement q(db_,"SELECT value FROM app_state WHERE key=?");q.text(1,key);int rc=sqlite3_step(q.p);if(rc==SQLITE_ROW)return col(q.p,0);if(rc!=SQLITE_DONE)err(error,db_,"Load app state failed: ");return {};}
}
