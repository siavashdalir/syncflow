#include "syncflow/core/sandbox.hpp"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <climits>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <initializer_list>
#include <fcntl.h>
#include <poll.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/syscall.h>
#include <cstdint>
#include <unistd.h>

namespace syncflow {
namespace {
std::string resolveOnPath(const std::string& name) {
 const char* rawPath=std::getenv("PATH");
 if(!rawPath||name.empty())return {};
 const std::string path=rawPath;
 std::size_t at=0;
 while(at<=path.size()){
  const std::size_t end=path.find(':',at);
  const std::size_t stop=end==std::string::npos?path.size():end;
  std::filesystem::path candidate=path.substr(at,stop-at);
  if(candidate.empty())candidate=".";
  candidate/=name;
  struct stat st{};
  if(::access(candidate.c_str(),X_OK)==0&&::stat(candidate.c_str(),&st)==0&&S_ISREG(st.st_mode))
   return candidate.string();
  if(end==std::string::npos)break;
  at=end+1;
 }
 return {};
}
bool existsOnPath(const char* name){return !resolveOnPath(name).empty();}
void nonblock(int fd){int f=fcntl(fd,F_GETFL,0);if(f>=0)fcntl(fd,F_SETFL,f|O_NONBLOCK);}
void readPipe(int fd,std::string& target,std::size_t limit,bool& closed){char b[8192];while(true){ssize_t n=::read(fd,b,sizeof(b));if(n>0){if(target.size()<limit)target.append(b,std::min<std::size_t>((size_t)n,limit-target.size()));}else if(n==0){closed=true;break;}else{if(errno!=EAGAIN&&errno!=EWOULDBLOCK&&errno!=EINTR)closed=true;break;}}}
}
const std::vector<std::string>& SandboxRunner::defaultAllowedPrograms(){static const std::vector<std::string> p={"git","cmake","make","ninja","g++","gcc","clang++","clang","cc","c++","python3","python","node","npm","pnpm","yarn","pytest","ctest","meson","cargo","rustc","go","php","grep","find","sed","awk","cat","ls","pwd","mkdir","touch","rm","cp","mv","tar","7z"};return p;}
bool SandboxRunner::isAvailable()const{const char* mode=std::getenv("SYNCFLOW_SANDBOX");if(mode&&std::string(mode)=="incus"){const char* name=std::getenv("SYNCFLOW_INCUS_INSTANCE");return name&&*name&&existsOnPath("incus");}return existsOnPath("bwrap");}
std::string SandboxRunner::backendName()const{const char* mode=std::getenv("SYNCFLOW_SANDBOX");return(mode&&std::string(mode)=="incus")?"Incus":"bubblewrap";}
SandboxResult SandboxRunner::run(const std::string& workspace,const std::string& program,const std::vector<std::string>& args,int timeoutMs,std::size_t outputLimit,const std::atomic<bool>* cancelFlag)const{
 SandboxResult fail;auto& allowed=defaultAllowedPrograms();if(program.empty()||program.find('/')!=std::string::npos||program.find('\\')!=std::string::npos||std::find(allowed.begin(),allowed.end(),program)==allowed.end()){fail.standardError="Program must be an allowlisted executable name, not a path.";return fail;}
 std::error_code ec;auto root=std::filesystem::canonical(workspace,ec);if(ec||!std::filesystem::is_directory(root)){fail.standardError="Workspace directory is unavailable.";return fail;}
 const char* mode=std::getenv("SYNCFLOW_SANDBOX");
 std::vector<std::string> environment={"PATH=/usr/bin:/bin","LANG=C.UTF-8","LC_ALL=C.UTF-8"};
 auto preserveHostVariable=[&](const char* name){const char* value=std::getenv(name);if(value&&*value)environment.emplace_back(std::string(name)+"="+value);};
 preserveHostVariable("TERM");
 if(mode&&std::string(mode)=="incus"){
  // The trusted host-side Incus client may need its own local config; do not
  // pass API keys, SSH agent sockets or arbitrary application environment.
  preserveHostVariable("HOME");
  preserveHostVariable("XDG_CONFIG_HOME");
  preserveHostVariable("XDG_RUNTIME_DIR");
 }
 std::vector<std::string> argv;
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
        "--dir","/home","--dir","/home/sandbox","--clearenv",
        "--setenv","HOME","/home/sandbox","--setenv","PATH","/usr/local/bin:/usr/bin:/bin",
        "--setenv","LANG","C.UTF-8","--setenv","LC_ALL","C.UTF-8","--bind",root.string(),"/workspace",
        "--chdir","/workspace","--",program};
  if(std::filesystem::exists("/usr/lib64")) argv.insert(argv.end()-1,{"--symlink","usr/lib64","/lib64"});
 }
 argv.insert(argv.end(),args.begin(),args.end());return runProcess(argv,environment,timeoutMs,outputLimit,cancelFlag);
}
SandboxResult SandboxRunner::runProcess(const std::vector<std::string>& argv,const std::vector<std::string>& environment,int timeoutMs,std::size_t outputLimit,const std::atomic<bool>* cancelFlag)const {
 SandboxResult result;
 if(argv.empty()){result.standardError="Empty sandbox command.";return result;}
 if(cancelFlag&&cancelFlag->load()){result.cancelled=true;result.standardError="Sandbox process cancelled before launch.";return result;}

 // Resolve PATH and construct argv in the parent. The child of a multithreaded
 // process must not allocate, use stdio, or call PATH-searching exec wrappers.
 const std::string executable=resolveOnPath(argv.front());
 if(executable.empty()){result.standardError="Sandbox launcher is not executable or is missing from PATH.";return result;}
 std::vector<char*> childArgv;
 childArgv.reserve(argv.size()+1);
 for(const auto& value:argv)childArgv.push_back(const_cast<char*>(value.c_str()));
 childArgv.push_back(nullptr);
 std::vector<char*> childEnvironment;
 childEnvironment.reserve(environment.size()+1);
 for(const auto& value:environment)childEnvironment.push_back(const_cast<char*>(value.c_str()));
 childEnvironment.push_back(nullptr);

 struct rlimit inheritedFiles{};
 rlim_t closeLimit=65536;
 if(::getrlimit(RLIMIT_NOFILE,&inheritedFiles)==0){
  if(inheritedFiles.rlim_cur!=RLIM_INFINITY)
   closeLimit=std::min<rlim_t>(inheritedFiles.rlim_cur,static_cast<rlim_t>(INT_MAX));
  else{
   const long openMaximum=::sysconf(_SC_OPEN_MAX);
   if(openMaximum>0)closeLimit=std::min<rlim_t>(static_cast<rlim_t>(openMaximum),static_cast<rlim_t>(INT_MAX));
  }
 }

 int outPipe[2],errPipe[2];
 if(::pipe(outPipe)!=0){result.standardError=std::strerror(errno);return result;}
 if(::pipe(errPipe)!=0){const int saved=errno;::close(outPipe[0]);::close(outPipe[1]);result.standardError=std::strerror(saved);return result;}
 for(int fd:{outPipe[0],outPipe[1],errPipe[0],errPipe[1]}){
  const int descriptorFlags=::fcntl(fd,F_GETFD);
  if(descriptorFlags<0||::fcntl(fd,F_SETFD,descriptorFlags|FD_CLOEXEC)<0){
   const int saved=errno;
   ::close(outPipe[0]);::close(outPipe[1]);::close(errPipe[0]);::close(errPipe[1]);
   result.standardError=std::strerror(saved);return result;
  }
 }

 const pid_t pid=::fork();
 if(pid==0){
  if(::setpgid(0,0)!=0)_exit(126);
  if(::dup2(outPipe[1],STDOUT_FILENO)<0||::dup2(errPipe[1],STDERR_FILENO)<0)_exit(126);
  const int nullfd=::open("/dev/null",O_RDONLY);
  if(nullfd<0||::dup2(nullfd,STDIN_FILENO)<0)_exit(126);
  ::close(nullfd);

  const struct rlimit cpu{static_cast<rlim_t>(std::max(1,timeoutMs/1000+3)),
                          static_cast<rlim_t>(std::max(2,timeoutMs/1000+5))};
  const struct rlimit core{0,0};
  const struct rlimit files{256,256};
  const struct rlimit fsize{512ULL*1024*1024,512ULL*1024*1024};
#if defined(SYS_prlimit64)
  if(::syscall(SYS_prlimit64,0,RLIMIT_CPU,&cpu,nullptr)!=0||
     ::syscall(SYS_prlimit64,0,RLIMIT_CORE,&core,nullptr)!=0||
     ::syscall(SYS_prlimit64,0,RLIMIT_NOFILE,&files,nullptr)!=0||
     ::syscall(SYS_prlimit64,0,RLIMIT_FSIZE,&fsize,nullptr)!=0)_exit(126);
#else
  if(::setrlimit(RLIMIT_CPU,&cpu)!=0||::setrlimit(RLIMIT_CORE,&core)!=0||
     ::setrlimit(RLIMIT_NOFILE,&files)!=0||::setrlimit(RLIMIT_FSIZE,&fsize)!=0)_exit(126);
#endif
  // Do not leak the X11 connection, LLM wake pipe, SQLite descriptors or any
  // other host descriptors into the sandbox launcher or its child process.
#if defined(SYS_close_range)
  if(::syscall(SYS_close_range,3U,UINT32_MAX,0U)!=0)
#endif
  {
   for(int fd=3;static_cast<rlim_t>(fd)<closeLimit;++fd)::close(fd);
  }
  ::execve(executable.c_str(),childArgv.data(),childEnvironment.data());
  _exit(127);
 }

 const int forkError=errno;
 ::close(outPipe[1]);
 ::close(errPipe[1]);
 if(pid<0){::close(outPipe[0]);::close(errPipe[0]);result.standardError=std::strerror(forkError);return result;}
 ::setpgid(pid,pid);
 nonblock(outPipe[0]);
 nonblock(errPipe[0]);
 bool outClosed=false,errClosed=false,done=false;
 bool cancellationSent=false, cancellationKilled=false;
 int status=0;
 const auto start=std::chrono::steady_clock::now();
 auto cancellationDeadline=start;
 while(!done||!outClosed||!errClosed){
  pollfd pfds[2]={{outPipe[0],POLLIN|POLLHUP,0},{errPipe[0],POLLIN|POLLHUP,0}};
  ::poll(pfds,2,50);
  if(!outClosed&&pfds[0].revents)readPipe(outPipe[0],result.standardOutput,outputLimit,outClosed);
  if(!errClosed&&pfds[1].revents)readPipe(errPipe[0],result.standardError,outputLimit,errClosed);
  if(!done){const pid_t waited=::waitpid(pid,&status,WNOHANG);if(waited==pid)done=true;else if(waited<0&&errno!=EINTR)done=true;}
  const auto now=std::chrono::steady_clock::now();
  if(cancelFlag&&cancelFlag->load()&&!cancellationSent){
   result.cancelled=true;
   cancellationSent=true;
   cancellationDeadline=now+std::chrono::milliseconds(500);
   ::kill(-pid,SIGTERM);
  }
  if(cancellationSent&&!cancellationKilled&&now>=cancellationDeadline&&(!done||!outClosed||!errClosed)){
   cancellationKilled=true;
   ::kill(-pid,SIGKILL);
   if(!done){::kill(pid,SIGKILL);while(::waitpid(pid,&status,0)<0&&errno==EINTR){}done=true;}
  }
  if(!cancellationSent&&now-start>=std::chrono::milliseconds(std::max(1,timeoutMs))&&(!done||!outClosed||!errClosed)){
   result.timedOut=true;
   ::kill(-pid,SIGKILL);
   if(!done){::kill(pid,SIGKILL);while(::waitpid(pid,&status,0)<0&&errno==EINTR){}done=true;}
   break;
  }
 }
 ::close(outPipe[0]);
 ::close(errPipe[0]);
 if(WIFEXITED(status))result.exitCode=WEXITSTATUS(status);
 else if(WIFSIGNALED(status))result.exitCode=128+WTERMSIG(status);
 if(result.timedOut)result.standardError+="\nSandbox process terminated after its time limit.";
 return result;
}
}
