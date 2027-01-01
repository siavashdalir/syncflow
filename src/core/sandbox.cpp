#include "syncflow/core/sandbox.hpp"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fcntl.h>
#include <poll.h>
#include <sys/resource.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

namespace syncflow {
namespace {
bool existsOnPath(const char* name){const char* p=std::getenv("PATH");if(!p)return false;std::string path=p;size_t at=0;while(at<=path.size()){size_t end=path.find(':',at);if(end==std::string::npos)end=path.size();std::filesystem::path candidate=path.substr(at,end-at);if(candidate.empty())candidate=".";candidate/=name;if(::access(candidate.c_str(),X_OK)==0)return true;at=end+1;}return false;}
void nonblock(int fd){int f=fcntl(fd,F_GETFL,0);if(f>=0)fcntl(fd,F_SETFL,f|O_NONBLOCK);}
void readPipe(int fd,std::string& target,std::size_t limit,bool& closed){char b[8192];while(true){ssize_t n=::read(fd,b,sizeof(b));if(n>0){if(target.size()<limit)target.append(b,std::min<std::size_t>((size_t)n,limit-target.size()));}else if(n==0){closed=true;break;}else{if(errno!=EAGAIN&&errno!=EWOULDBLOCK&&errno!=EINTR)closed=true;break;}}}
}
const std::vector<std::string>& SandboxRunner::defaultAllowedPrograms(){static const std::vector<std::string> p={"git","cmake","make","ninja","g++","gcc","clang++","clang","cc","c++","python3","python","node","npm","pnpm","yarn","pytest","ctest","meson","cargo","rustc","go","php","bash","sh","grep","find","sed","awk","cat","ls","pwd","mkdir","touch","rm","cp","mv","tar","7z"};return p;}
bool SandboxRunner::isAvailable()const{const char* mode=std::getenv("SYNCFLOW_SANDBOX");if(mode&&std::string(mode)=="incus"){const char* name=std::getenv("SYNCFLOW_INCUS_INSTANCE");return name&&*name&&existsOnPath("incus");}return existsOnPath("bwrap");}
std::string SandboxRunner::backendName()const{const char* mode=std::getenv("SYNCFLOW_SANDBOX");return(mode&&std::string(mode)=="incus")?"Incus":"bubblewrap";}
SandboxResult SandboxRunner::run(const std::string& workspace,const std::string& program,const std::vector<std::string>& args,int timeoutMs,std::size_t outputLimit)const{
 SandboxResult fail;auto& allowed=defaultAllowedPrograms();if(program.empty()||program.find('/')!=std::string::npos||program.find('\\\\')!=std::string::npos||std::find(allowed.begin(),allowed.end(),program)==allowed.end()){fail.standardError="Program must be an allowlisted executable name, not a path.";return fail;}
 std::error_code ec;auto root=std::filesystem::canonical(workspace,ec);if(ec||!std::filesystem::is_directory(root)){fail.standardError="Workspace directory is unavailable.";return fail;}
 std::vector<std::string> argv;const char* mode=std::getenv("SYNCFLOW_SANDBOX");
 if(mode&&std::string(mode)=="incus"){
  const char* instance=std::getenv("SYNCFLOW_INCUS_INSTANCE");if(!instance||!*instance){fail.standardError="SYNCFLOW_INCUS_INSTANCE is not configured.";return fail;}
  // The instance must expose the selected project at /workspace as an Incus disk device.
  argv={"incus","exec",instance,"--env","HOME=/root","--cwd","/workspace","--",program};
 }else{
  if(!existsOnPath("bwrap")){fail.standardError="bubblewrap (bwrap) is not installed; no unsandboxed fallback is permitted.";return fail;}
  argv={"bwrap","--unshare-all","--die-with-parent","--new-session","--cap-drop","ALL",
        "--ro-bind","/usr","/usr","--ro-bind","/etc","/etc",
        "--symlink","usr/bin","/bin","--symlink","usr/sbin","/sbin","--symlink","usr/lib","/lib",
        "--proc","/proc","--dev","/dev","--tmpfs","/tmp",
        "--dir","/home","--dir","/home/sandbox","--setenv","HOME","/home/sandbox",
        "--setenv","PATH","/usr/local/bin:/usr/bin:/bin","--bind",root.string(),"/workspace",
        "--chdir","/workspace","--",program};
  if(std::filesystem::exists("/usr/lib64")) argv.insert(argv.end()-1,{"--symlink","usr/lib64","/lib64"});
 }
 argv.insert(argv.end(),args.begin(),args.end());return runProcess(argv,timeoutMs,outputLimit);
}
SandboxResult SandboxRunner::runProcess(const std::vector<std::string>& argv,int timeoutMs,std::size_t outputLimit)const{
 SandboxResult result;if(argv.empty()){result.standardError="Empty sandbox command.";return result;}int outPipe[2],errPipe[2];if(pipe(outPipe)!=0){result.standardError=std::strerror(errno);return result;}if(pipe(errPipe)!=0){const int saved=errno;close(outPipe[0]);close(outPipe[1]);result.standardError=std::strerror(saved);return result;}
 pid_t pid=fork();if(pid==0){setpgid(0,0);dup2(outPipe[1],STDOUT_FILENO);dup2(errPipe[1],STDERR_FILENO);close(outPipe[0]);close(outPipe[1]);close(errPipe[0]);close(errPipe[1]);int nullfd=open("/dev/null",O_RDONLY);if(nullfd>=0){dup2(nullfd,STDIN_FILENO);close(nullfd);}rlimit cpu{(rlim_t)std::max(1,timeoutMs/1000+3),(rlim_t)std::max(2,timeoutMs/1000+5)};setrlimit(RLIMIT_CPU,&cpu);rlimit core{0,0};setrlimit(RLIMIT_CORE,&core);rlimit files{256,256};setrlimit(RLIMIT_NOFILE,&files);rlimit fsize{512ULL*1024*1024,512ULL*1024*1024};setrlimit(RLIMIT_FSIZE,&fsize);std::vector<char*> av;for(const auto& a:argv)av.push_back(const_cast<char*>(a.c_str()));av.push_back(nullptr);execvp(av[0],av.data());_exit(127);}
 close(outPipe[1]);close(errPipe[1]);if(pid<0){close(outPipe[0]);close(errPipe[0]);result.standardError=std::strerror(errno);return result;}setpgid(pid,pid);nonblock(outPipe[0]);nonblock(errPipe[0]);bool outClosed=false,errClosed=false,done=false;int status=0;const auto start=std::chrono::steady_clock::now();
 while(!done||!outClosed||!errClosed){pollfd pfds[2]={{outPipe[0],POLLIN|POLLHUP,0},{errPipe[0],POLLIN|POLLHUP,0}};poll(pfds,2,50);if(!outClosed&&pfds[0].revents)readPipe(outPipe[0],result.standardOutput,outputLimit,outClosed);if(!errClosed&&pfds[1].revents)readPipe(errPipe[0],result.standardError,outputLimit,errClosed);if(!done){pid_t w=waitpid(pid,&status,WNOHANG);if(w==pid)done=true;else if(w<0&&errno!=EINTR)done=true;}if(std::chrono::steady_clock::now()-start>=std::chrono::milliseconds(std::max(1,timeoutMs))&&(!done||!outClosed||!errClosed)){result.timedOut=true;kill(-pid,SIGKILL);if(!done){kill(pid,SIGKILL);while(waitpid(pid,&status,0)<0&&errno==EINTR){}}break;}}
 close(outPipe[0]);close(errPipe[0]);if(WIFEXITED(status))result.exitCode=WEXITSTATUS(status);else if(WIFSIGNALED(status))result.exitCode=128+WTERMSIG(status);if(result.timedOut)result.standardError+="\nSandbox process terminated after its time limit.";return result;
}
}
