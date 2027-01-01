#include "syncflow/core/llm_client.hpp"
#include "syncflow/core/file_service.hpp"
#include "syncflow/core/sandbox.hpp"
#include <curl/curl.h>
#include <json-c/json.h>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <cctype>
#include <unistd.h>
#include <fcntl.h>

namespace syncflow {
namespace {
size_t writeCallback(char* p,size_t s,size_t n,void* user){auto* out=static_cast<std::string*>(user);out->append(p,s*n);return s*n;}
int transferProgress(void* context,curl_off_t,curl_off_t,curl_off_t,curl_off_t){
 auto* cancelled=static_cast<std::atomic<bool>*>(context);
 return cancelled&&cancelled->load()?1:0;
}
bool sensitiveProjectPath(const std::string& raw){
 std::filesystem::path p(raw);
 for(const auto& component:p){
  const std::string name=component.string();
  if(name==".git"||name==".ssh"||name==".aws"||name==".gnupg"||name==".azure"||name==".kube")return true;
  if(name.rfind(".env",0)==0)return true;
 }
 const std::string base=p.filename().string();
 if(base=="id_rsa"||base=="id_ed25519"||base=="known_hosts"||base=="credentials"||base=="credentials.json"||base=="secrets.json")return true;
 if(p.extension()==".pem"||p.extension()==".key"||p.extension()==".p12"||p.extension()==".pfx")return true;
 return false;
}
json_object* jstr(const std::string& s){return json_object_new_string_len(s.data(),(int)s.size());}
void addStr(json_object* o,const char* key,const std::string& v){json_object_object_add(o,key,jstr(v));}
std::string getStr(json_object* o,const char* key){json_object* v=nullptr;if(!o||!json_object_object_get_ex(o,key,&v)||!v)return{};return json_object_get_type(v)==json_type_string?json_object_get_string(v):std::string();}
std::string jsonText(json_object* o){const char* p=json_object_to_json_string_ext(o,JSON_C_TO_STRING_PLAIN);return p?p:"{}";}
json_object* makeDecl(const char* name,const char* description,json_object* props,const char* required){json_object* f=json_object_new_object();addStr(f,"name",name);addStr(f,"description",description);json_object* p=json_object_new_object();addStr(p,"type","OBJECT");json_object_object_add(p,"properties",props);json_object* req=json_object_new_array();json_object_array_add(req,jstr(required));json_object_object_add(p,"required",req);json_object_object_add(f,"parameters",p);return f;}
json_object* declarations(){json_object* all=json_object_new_array();json_object* group=json_object_new_object();json_object* funcs=json_object_new_array();
 auto prop=[](const char* type,const char* desc){json_object* o=json_object_new_object();addStr(o,"type",type);addStr(o,"description",desc);return o;};
 json_object* p=json_object_new_object();json_object_object_add(p,"path",prop("STRING","Project-relative file path only."));json_object_array_add(funcs,makeDecl("read_file","Read a text file within the open project.",p,"path"));
 p=json_object_new_object();json_object_object_add(p,"path",prop("STRING","Project-relative file path."));json_object_object_add(p,"content",prop("STRING","Complete replacement file contents."));json_object_object_add(p,"reason",prop("STRING","Why the file needs to change."));json_object_array_add(funcs,makeDecl("propose_write_file","Propose a project file update. The user must approve before it is written.",p,"path"));
 p=json_object_new_object();json_object_object_add(p,"program",prop("STRING","Allowed executable name, not a shell command."));json_object* arr=prop("ARRAY","Arguments passed as separate argv items; shell syntax is not interpreted.");json_object* items=json_object_new_object();addStr(items,"type","STRING");json_object_object_add(arr,"items",items);json_object_object_add(p,"arguments",arr);json_object_array_add(funcs,makeDecl("run_command","Request an allowlisted program to run in the isolated workspace. Execution is paused until the user explicitly approves this exact command in the SyncFlow UI.",p,"program"));
 json_object_object_add(group,"functionDeclarations",funcs);json_object_array_add(all,group);return all;}
std::string modelId(const std::string& alias){std::string key="SYNCFLOW_MODEL_";for(char c:alias)key+=std::toupper((unsigned char)c);const char* v=std::getenv(key.c_str());if(v&&*v)return v;if(alias=="hydrogen")return"gemini-2.5-flash";if(alias=="carbon")return"gemini-2.5-pro";if(alias=="neon"||alias=="argon")return{};return alias;}
int thinkBudget(const std::string& s){if(s=="low")return 1024;if(s=="high")return 8192;if(s=="ultra")return 16384;return 4096;}
}
LlmClient::LlmClient(FileService* f,SandboxRunner* s):files_(f),sandbox_(s){if(pipe(wakePipe_)==0){fcntl(wakePipe_[0],F_SETFL,fcntl(wakePipe_[0],F_GETFL,0)|O_NONBLOCK);fcntl(wakePipe_[1],F_SETFL,fcntl(wakePipe_[1],F_GETFL,0)|O_NONBLOCK);}curl_global_init(CURL_GLOBAL_DEFAULT);}
LlmClient::~LlmClient(){cancel();if(thread_.joinable())thread_.join();if(wakePipe_[0]>=0)close(wakePipe_[0]);if(wakePipe_[1]>=0)close(wakePipe_[1]);curl_global_cleanup();}
bool LlmClient::sendMessage(const std::string& prompt,const std::vector<ChatMessage>& history,const std::vector<std::string>& files,const std::string& alias,const std::string& think,bool allowProjectTools,std::string* error){bool expected=false;if(!busy_.compare_exchange_strong(expected,true)){if(error)*error="A model request is already running.";return false;}if(thread_.joinable())thread_.join();cancel_=false;thread_=std::thread(&LlmClient::worker,this,prompt,history,files,alias,think,allowProjectTools);return true;}
void LlmClient::cancel(){cancel_=true;approvalCv_.notify_all();}
bool LlmClient::resolveCommandApproval(int commandId, bool approved,
                                             const std::function<bool()>& beforeRelease) {
 std::lock_guard<std::mutex> lock(approvalMutex_);
 if(commandId<0||pendingCommandId_!=commandId||commandResolved_)return false;
 if(beforeRelease&&!beforeRelease())return false;
 commandApproved_=approved;
 commandResolved_=true;
 approvalCv_.notify_all();
 return true;
}
void LlmClient::post(LlmEvent e){{std::lock_guard<std::mutex> g(mutex_);events_.push_back(std::move(e));}if(wakePipe_[1]>=0){char c=1;const ssize_t written=write(wakePipe_[1],&c,1);(void)written;}}
std::vector<LlmEvent> LlmClient::drainEvents(){if(wakePipe_[0]>=0){char b[64];while(read(wakePipe_[0],b,sizeof(b))>0){}}std::vector<LlmEvent> out;std::lock_guard<std::mutex> g(mutex_);while(!events_.empty()){out.push_back(std::move(events_.front()));events_.pop_front();}return out;}
void LlmClient::worker(std::string prompt,std::vector<ChatMessage> history,std::vector<std::string> files,std::string alias,std::string think,bool allowProjectTools){
 auto finish=[&]{busy_=false;};const char* key=std::getenv("GEMINI_API_KEY");if(!key||!*key){post({LlmEventType::Error,"GEMINI_API_KEY is not set."});finish();return;}std::string model=modelId(alias);if(model.empty()){post({LlmEventType::Error,"No model ID is configured for alias '"+alias+"'. Set SYNCFLOW_MODEL_"+std::string(alias)+"."});finish();return;}
 json_object* contents=json_object_new_array();size_t first=history.size()>10?history.size()-10:0;for(size_t i=first;i<history.size();++i){const auto&m=history[i];if(m.role!="user"&&m.role!="ai"&&m.role!="model")continue;json_object* item=json_object_new_object();addStr(item,"role",m.role=="ai"?"model":m.role);json_object* parts=json_object_new_array();json_object* part=json_object_new_object();addStr(part,"text",m.text);json_object_array_add(parts,part);json_object_object_add(item,"parts",parts);json_object_array_add(contents,item);}
 std::string context="Project files attached for this request:\n";for(const auto&p:files)context+="- "+p+"\n";context+="Use read_file to inspect sources. Do not assume the entire project is included.";context+="\n\nUser request:\n"+prompt;
 json_object* item=json_object_new_object();addStr(item,"role","user");json_object* parts=json_object_new_array();json_object* part=json_object_new_object();addStr(part,"text",context);json_object_array_add(parts,part);json_object_object_add(item,"parts",parts);json_object_array_add(contents,item);
 std::vector<std::string> toolCalls,changed;post({LlmEventType::Progress,"Connecting to Gemini model " + model + "..."});
 for(int turn=0;turn<9&&!cancel_;++turn){
  json_object* req=json_object_new_object();json_object_object_add(req,"contents",json_object_get(contents));if(allowProjectTools)json_object_object_add(req,"tools",declarations());json_object* gen=json_object_new_object();json_object* thinking=json_object_new_object();json_object_object_add(thinking,"thinkingBudget",json_object_new_int(thinkBudget(think)));json_object_object_add(gen,"thinkingConfig",thinking);json_object_object_add(req,"generationConfig",gen);std::string body=jsonText(req);json_object_put(req);
  CURL* curl=curl_easy_init();if(!curl){post({LlmEventType::Error,"libcurl could not initialize."});break;}std::string response;std::string url="https://generativelanguage.googleapis.com/v1beta/models/"+model+":generateContent?key="+key;struct curl_slist* headers=nullptr;headers=curl_slist_append(headers,"Content-Type: application/json");curl_easy_setopt(curl,CURLOPT_URL,url.c_str());curl_easy_setopt(curl,CURLOPT_HTTPHEADER,headers);curl_easy_setopt(curl,CURLOPT_POST,1L);curl_easy_setopt(curl,CURLOPT_POSTFIELDS,body.data());curl_easy_setopt(curl,CURLOPT_POSTFIELDSIZE,(long)body.size());curl_easy_setopt(curl,CURLOPT_WRITEFUNCTION,writeCallback);curl_easy_setopt(curl,CURLOPT_WRITEDATA,&response);curl_easy_setopt(curl,CURLOPT_CONNECTTIMEOUT,20L);curl_easy_setopt(curl,CURLOPT_TIMEOUT,180L);curl_easy_setopt(curl,CURLOPT_NOPROGRESS,0L);curl_easy_setopt(curl,CURLOPT_XFERINFOFUNCTION,transferProgress);curl_easy_setopt(curl,CURLOPT_XFERINFODATA,&cancel_);curl_easy_setopt(curl,CURLOPT_SSL_VERIFYPEER,1L);curl_easy_setopt(curl,CURLOPT_SSL_VERIFYHOST,2L);CURLcode code=curl_easy_perform(curl);long http=0;curl_easy_getinfo(curl,CURLINFO_RESPONSE_CODE,&http);curl_slist_free_all(headers);curl_easy_cleanup(curl);std::fill(body.begin(),body.end(),'\0');
  if(code!=CURLE_OK){if(!cancel_)post({LlmEventType::Error,"Gemini request failed: "+std::string(curl_easy_strerror(code))});break;}json_tokener* tok=json_tokener_new();json_object* root=json_tokener_parse_ex(tok,response.c_str(),(int)response.size());auto parseErr=json_tokener_get_error(tok);json_tokener_free(tok);if(parseErr!=json_tokener_success||!root){post({LlmEventType::Error,"Gemini returned invalid JSON (HTTP "+std::to_string(http)+")."});if(root)json_object_put(root);break;}if(http<200||http>=300){json_object* e=nullptr;std::string msg="Gemini API returned HTTP "+std::to_string(http);if(json_object_object_get_ex(root,"error",&e))msg+=": "+getStr(e,"message");post({LlmEventType::Error,msg});json_object_put(root);break;}
  json_object *candidates=nullptr,*candidate=nullptr,*content=nullptr,*responseParts=nullptr;json_object_object_get_ex(root,"candidates",&candidates);if(!candidates||json_object_array_length(candidates)==0){post({LlmEventType::Error,"Gemini returned no candidates."});json_object_put(root);break;}candidate=json_object_array_get_idx(candidates,0);json_object_object_get_ex(candidate,"content",&content);if(!content){post({LlmEventType::Error,"Gemini candidate did not contain content."});json_object_put(root);break;}json_object_object_get_ex(content,"parts",&responseParts);json_object_array_add(contents,json_object_get(content));bool hasCall=false;
  for(size_t j=0;responseParts&&j<json_object_array_length(responseParts);++j){json_object* p=json_object_array_get_idx(responseParts,j);json_object* call=nullptr;if(!json_object_object_get_ex(p,"functionCall",&call))continue;hasCall=true;std::string name=getStr(call,"name");json_object* args=nullptr;json_object_object_get_ex(call,"args",&args);std::string resultText,path=getStr(args,"path");json_object* result=json_object_new_object();if(!allowProjectTools){json_object_object_add(result,"ok",json_object_new_boolean(false));addStr(result,"error","Project is not trusted; file and command tools are disabled until the user explicitly trusts this project.");}else{
    toolCalls.push_back(name+(path.empty()?"":"("+path+")"));
   if(name=="read_file"){std::string e;auto data=(!sensitiveProjectPath(path)&&files_)?files_->readFile(path,&e):std::nullopt;if(sensitiveProjectPath(path))e="Access to credential/configuration paths is blocked for LLM file tools.";if(data){json_object_object_add(result,"ok",json_object_new_boolean(true));addStr(result,"path",path);addStr(result,"content",*data);}else{json_object_object_add(result,"ok",json_object_new_boolean(false));addStr(result,"error",e);}}
   else if(name=="propose_write_file"){std::string e,contentText=getStr(args,"content");std::filesystem::path resolved;std::string old;if(sensitiveProjectPath(path)){e="Writes to credential/configuration paths are blocked for LLM file tools.";}if(!files_||sensitiveProjectPath(path)||!files_->pathIsAllowed(path,false,&resolved,&e)){json_object_object_add(result,"ok",json_object_new_boolean(false));addStr(result,"error",e.empty()?"Workspace is unavailable.":e);}else{
      FileReadOptions baseOptions;baseOptions.maxBytes=16*1024*1024;
      std::string baseError;auto prior=files_->readFile(path,&baseError,baseOptions);
      const bool missingBase=!prior&&baseError.find("No such file or directory")!=std::string::npos;
      if(!prior&&!missingBase){
       json_object_object_add(result,"ok",json_object_new_boolean(false));
       addStr(result,"error","Cannot safely capture the current file revision: "+baseError);
      }else{
       old=prior?*prior:"";LlmEvent proposal;proposal.type=LlmEventType::WriteProposal;
       proposal.path=path;proposal.content=contentText;proposal.oldContent=old;
       proposal.baseExisted=prior.has_value();proposal.reason=getStr(args,"reason");
       post(std::move(proposal));json_object_object_add(result,"ok",json_object_new_boolean(true));
       json_object_object_add(result,"pendingApproval",json_object_new_boolean(true));addStr(result,"path",path);
       addStr(result,"message","A write proposal is waiting for explicit user approval.");
      }
     }}
   else if(name=="run_command"){
    std::string program=getStr(args,"program");std::vector<std::string> argv;json_object* arr=nullptr;
    if(json_object_object_get_ex(args,"arguments",&arr)&&arr&&json_object_get_type(arr)==json_type_array)
     for(size_t k=0;k<json_object_array_length(arr);++k){json_object* v=json_object_array_get_idx(arr,k);if(json_object_get_type(v)==json_type_string)argv.emplace_back(json_object_get_string(v));}
    const int commandId=nextCommandId_.fetch_add(1);
    {std::lock_guard<std::mutex> lock(approvalMutex_);pendingCommandId_=commandId;commandResolved_=false;commandApproved_=false;}
    LlmEvent approval;approval.type=LlmEventType::CommandApproval;approval.commandId=commandId;approval.program=program;approval.arguments=argv;approval.commandClassification=classifyCommand(program,argv,sandbox_?sandbox_->backendName():"unknown");
    approval.text="Command approval required: "+program;for(const auto& a:argv)approval.text+=" "+a;
    post(std::move(approval));
    bool approved=false;
    {std::unique_lock<std::mutex> lock(approvalMutex_);
     approvalCv_.wait(lock,[this,commandId]{return cancel_.load()||(pendingCommandId_==commandId&&commandResolved_);});
     approved=!cancel_.load()&&pendingCommandId_==commandId&&commandResolved_&&commandApproved_;
     if(pendingCommandId_==commandId){pendingCommandId_=-1;commandResolved_=false;commandApproved_=false;}
    }
    if(!approved){
     json_object_object_add(result,"ok",json_object_new_boolean(false));
     addStr(result,"error",cancel_?"Command approval cancelled with the model request.":"Command denied: explicit user approval was not granted.");
    }else{
     SandboxResult r=(sandbox_&&files_)?sandbox_->run(files_->workspaceRoot().string(),program,argv,120000,64*1024,&cancel_):SandboxResult{};
     if(!sandbox_||!files_)r.standardError="Sandbox or project service is unavailable.";
     LlmEvent commandResult;
     commandResult.type=LlmEventType::CommandResult;
     commandResult.commandId=commandId;
     commandResult.program=program;
     commandResult.arguments=argv;
     commandResult.exitCode=r.exitCode;
     commandResult.timedOut=r.timedOut;
     commandResult.cancelled=r.cancelled;
     commandResult.standardOutput=r.standardOutput;
     commandResult.standardError=r.standardError;
     post(std::move(commandResult));
     json_object_object_add(result,"ok",json_object_new_boolean(r.exitCode==0&&!r.timedOut));
     json_object_object_add(result,"exitCode",json_object_new_int(r.exitCode));
     json_object_object_add(result,"timedOut",json_object_new_boolean(r.timedOut));
     addStr(result,"stdout",r.standardOutput);addStr(result,"stderr",r.standardError);
    }
   }
   else{json_object_object_add(result,"ok",json_object_new_boolean(false));addStr(result,"error","Unknown tool.");}
   }
   json_object* fn=json_object_new_object();addStr(fn,"name",name);json_object_object_add(fn,"response",result);json_object* rp=json_object_new_object();json_object_object_add(rp,"functionResponse",fn);json_object* rparts=json_object_new_array();json_object_array_add(rparts,rp);json_object* rc=json_object_new_object();addStr(rc,"role","user");json_object_object_add(rc,"parts",rparts);json_object_array_add(contents,rc);
  }
  std::string finalAnswer;
  if(!hasCall){for(size_t j=0;responseParts&&j<json_object_array_length(responseParts);++j){json_object* p=json_object_array_get_idx(responseParts,j);std::string t=getStr(p,"text");if(!t.empty()){if(!finalAnswer.empty())finalAnswer+='\n';finalAnswer+=t;}}}
  json_object_put(root);
  if(!hasCall){LlmEvent ev;ev.type=LlmEventType::Response;ev.text=std::move(finalAnswer);ev.toolCalls=std::move(toolCalls);ev.changedFiles=std::move(changed);post(std::move(ev));break;}
  if(turn==8)post({LlmEventType::Error,"Gemini tool-call limit exceeded (8 turns)."});
 }
 json_object_put(contents);if(cancel_)post({LlmEventType::Progress,"Request cancelled."});finish();
}
}
