    bool draggingMainSplit_=false,draggingTopSplit_=false,draggingBottomSplit_=false,draggingChat_=false,selectingEditor_=false;
    bool chatUndocked_=false,chatFullscreen_=false,searchVisible_=false,gotoVisible_=false,moduleManager_=false;
};

MainWindow::MainWindow() : llm_(&files_, &sandbox_) {}
MainWindow::~MainWindow() {
    running_=false; llm_.cancel();
    if(inputContext_){XDestroyIC(inputContext_);inputContext_=nullptr;}
    if(inputMethod_){XCloseIM(inputMethod_);inputMethod_=nullptr;}
    surface_=nullptr;canvas_.reset();
    if(display_){if(window_)XDestroyWindow(display_,window_);XCloseDisplay(display_);display_=nullptr;}
}

std::string MainWindow::databasePath() const {
    const char* xdg=std::getenv("XDG_DATA_HOME");const char* home=std::getenv("HOME");
    fs::path root=(xdg&&*xdg)?fs::path(xdg):fs::path(home?home:".")/".local/share";
    root/="syncflow";std::error_code ec;fs::create_directories(root,ec);return (root/"syncflow.sqlite").string();
}

bool MainWindow::initialize() {
    display_=XOpenDisplay(nullptr);if(!display_){status_="Cannot open X11 display.";return false;}
    ui::ctx().init(display_);theme::initialize();
    int screen=DefaultScreen(display_);window_=XCreateSimpleWindow(display_,RootWindow(display_,screen),60,50,(unsigned)width_,(unsigned)height_,0,BlackPixel(display_,screen),BlackPixel(display_,screen));
    XStoreName(display_,window_,"SyncFlow — AI + Sandbox Workspace");
    wmDelete_=XInternAtom(display_,"WM_DELETE_WINDOW",False);XSetWMProtocols(display_,window_,&wmDelete_,1);
    XSelectInput(display_,window_,ExposureMask|StructureNotifyMask|ButtonPressMask|ButtonReleaseMask|PointerMotionMask|KeyPressMask|FocusChangeMask);
    XSetLocaleModifiers("");
    inputMethod_=XOpenIM(display_,nullptr,nullptr,nullptr);if(inputMethod_)inputContext_=XCreateIC(inputMethod_,XNInputStyle,XIMPreeditNothing|XIMStatusNothing,XNClientWindow,window_,XNFocusWindow,window_,nullptr);
    // Let the window manager assign focus after mapping; forcing focus here can
    // raise BadMatch because the new window is not yet viewable.
    XMapWindow(display_,window_);
    std::string dbErr;if(!store_.open(databasePath(),&dbErr)){status_="Database error: "+dbErr;}
    std::string root;const char* env=std::getenv("SYNCFLOW_WORKSPACE");if(env&&*env)root=env;else{std::error_code ec;root=fs::current_path(ec).string();if(root.empty())root=std::getenv("HOME")?std::getenv("HOME"):".";}
    std::string e;files_.setWorkspaceRoot(root,&e);fileList_=files_.listFiles();
    groups_=store_.loadGroups();if(groups_.empty()){ChatGroup g;g.id=makeId("group");g.name="Getting started";g.expanded=true;Chat c;c.id=makeId("chat");c.groupId=g.id;c.title="First conversation";g.chats.push_back(c);groups_.push_back(g);store_.saveGroup(g,nullptr);store_.saveChat(c,nullptr);}
    activeGroupId_=groups_.front().id;if(!groups_.front().chats.empty())activeChatId_=groups_.front().chats.front().id;
    for(auto&g:groups_)for(auto&c:g.chats)if(c.id==activeChatId_){attachedFiles_=c.attachedFiles;break;}
    editor_.setText("// Open a project file from the Files pane to begin.\n", "cpp");
    canvas_=std::make_unique<ui::Canvas>(window_,width_,height_);
    surface_=canvas_->add<WorkspaceSurface>(this);surface_->setBounds(width_,height_);surface_->r={0,0,width_,height_};for(auto&g:groups_)for(auto&c:g.chats)if(c.id==activeChatId_)surface_->setComposerText(c.draft);
    running_=true;status_="Project: "+files_.workspaceRoot().string()+" | Sandbox: "+(sandbox_.isAvailable()?sandbox_.backendName():"unavailable");
    canvas_->invalidate_all();return true;
}

int MainWindow::run() {
    if(!initialize())return 1;const int xfd=ConnectionNumber(display_);
    while(running_){XEvent ev;while(XPending(display_)){XNextEvent(display_,&ev);handleEvent(ev);}ui::ctx().sched.run(anim::now_ms());ui::ctx().flush_dirty();XFlush(display_);
        if(draftDirty_&&(long long)anim::now_ms()>=draftDeadlineMs_)saveDraft();
        handleLlmEvents();if(XPending(display_))continue;
        pollfd fds[2]={{xfd,POLLIN,0},{llm_.wakeFd(),POLLIN,0}};int n=llm_.wakeFd()>=0?2:1;int timeout=ui::ctx().sched.timeout_ms(anim::now_ms());if(draftDirty_){int due=(int)std::max(0LL,draftDeadlineMs_-(long long)anim::now_ms());timeout=timeout<0?due:std::min(timeout,due);}poll(fds,n,timeout);
    }
    saveDraft();return 0;
}

void MainWindow::handleEvent(XEvent& e) {
    if (inputContext_ && XFilterEvent(&e, window_)) return;
    if(e.type==ClientMessage&& (Atom)e.xclient.data.l[0]==wmDelete_){running_=false;return;}
    if(e.type==ConfigureNotify){width_=e.xconfigure.width;height_=e.xconfigure.height;if(canvas_)canvas_->resize(width_,height_);if(surface_)surface_->setBounds(width_,height_);return;}
    if(e.type==Expose){if(canvas_)canvas_->expose({e.xexpose.x,e.xexpose.y,e.xexpose.width,e.xexpose.height});return;}
    if(surface_&&surface_->handleInputEvent(e,display_,window_))return;
    if(e.type==ButtonPress){if(e.xbutton.button==Button4||e.xbutton.button==Button5){surface_->mouseWheel(e.xbutton.x,e.xbutton.y,e.xbutton.button==Button4?4:-4);return;}canvas_->pointer_down(e.xbutton.x,e.xbutton.y);surface_->click(e.xbutton.x,e.xbutton.y);return;}
    if(e.type==MotionNotify){canvas_->pointer_move(e.xmotion.x,e.xmotion.y);surface_->pointerMove(e.xmotion.x,e.xmotion.y,canvas_->pressing());return;}
    if(e.type==ButtonRelease){canvas_->pointer_up(e.xbutton.x,e.xbutton.y);surface_->pointerUp(e.xbutton.x,e.xbutton.y);return;}
    if(e.type==FocusIn){if(inputContext_)XSetICFocus(inputContext_);return;}if(e.type==FocusOut){if(inputContext_)XUnsetICFocus(inputContext_);return;}
    if(e.type==KeyPress){KeySym sym=NoSymbol;std::string text;if(inputContext_){char buf[128]{};Status st;int n=Xutf8LookupString(inputContext_,&e.xkey,buf,sizeof(buf)-1,&sym,&st);if(n>0)text.assign(buf,(size_t)n);}else{char buf[32]{};XLookupString(&e.xkey,buf,sizeof(buf),&sym,nullptr);text=buf;}surface_->handleKey(e.xkey,sym,text);return;}
}

void MainWindow::saveDraft(){if(!draftDirty_)return;for(auto&g:groups_)for(auto&c:g.chats)if(c.id==activeChatId_){c.attachedFiles=attachedFiles_;store_.saveDraft(c.id,c.draft,c.attachedFiles,nullptr);store_.saveChat(c,nullptr);}draftDirty_=false;}

void MainWindow::sendPrompt(){if(llmBusy_){status_="A model request is already running.";canvas_->invalidate_all();return;}Chat* chat=nullptr;for(auto&g:groups_)for(auto&c:g.chats)if(c.id==activeChatId_)chat=&c;if(!chat)return;std::string prompt=chat->draft;if(prompt.empty())return;ChatMessage msg;msg.role="user";msg.text=prompt;msg.attachedFiles=attachedFiles_;msg.createdAt=(long long)time(nullptr);chat->messages.push_back(msg);store_.appendMessage(chat->id,msg,nullptr);chat->draft.clear();chat->attachedFiles=attachedFiles_;if(surface_)surface_->clearComposer();store_.saveDraft(chat->id,"",attachedFiles_,nullptr);draftDirty_=false;
    std::string err;pendingChatId_=chat->id;auto history=chat->messages;if(!history.empty())history.pop_back();if(!llm_.sendMessage(prompt,history,attachedFiles_,modelAlias_,thinkLevel_,&err)){status_=err;return;}llmBusy_=true;status_="Waiting for model response…";canvas_->invalidate_all();
}

void MainWindow::handleLlmEvents(){for(auto&e:llm_.drainEvents()){if(e.type==LlmEventType::Progress){status_=e.text;if(e.text=="Request cancelled.")llmBusy_=false;}else if(e.type==LlmEventType::Error){status_="LLM: "+e.text;llmBusy_=false;}else if(e.type==LlmEventType::WriteProposal){pendingPath_=e.path;pendingContent_=e.content;pendingOldContent_=e.oldContent;pendingReason_=e.reason;hasPendingWrite_=true;status_="AI proposed a write to "+e.path+". Click Approve in the status area.";}else if(e.type==LlmEventType::CommandApproval){pendingCommandId_=e.commandId;pendingCommandText_=e.text;pendingCommandProgram_=e.program;pendingCommandArgs_=e.arguments;hasPendingCommand_=true;status_=e.text+" — inspect and approve or reject in the status bar.";}else if(e.type==LlmEventType::Response){Chat* chat=nullptr;for(auto&g:groups_)for(auto&c:g.chats)if(c.id==pendingChatId_)chat=&c;if(chat){ChatMessage msg;msg.role="ai";msg.text=e.text;msg.toolCalls=e.toolCalls;msg.changedFiles=e.changedFiles;msg.createdAt=(long long)time(nullptr);chat->messages.push_back(msg);store_.appendMessage(chat->id,msg,nullptr);}status_="Model response received.";llmBusy_=false;}if(canvas_)canvas_->invalidate_all();}}

void MainWindow::saveEditor(){if(activeFile_.empty()){status_="No file open.";return;}std::string error;if(!files_.writeFile(activeFile_,editor_.text(),&error))status_="Save failed: "+error;else {status_="Saved "+activeFile_;fileList_=files_.listFiles();}canvas_->invalidate_all();}
void MainWindow::openFile(const std::string&p){std::string error;auto data=files_.readFile(p,&error);if(!data){status_="Open failed: "+error;return;}activeFile_=p;fileList_=files_.listFiles();editor_.setText(*data,languageFor(p));editorScrollLine_=0;status_="Opened "+p+" | "+std::to_string(editor_.scanMap().lineCount)+" lines";canvas_->invalidate_all();}
void MainWindow::selectChat(const std::string&g,const std::string&c){saveDraft();activeGroupId_=g;activeChatId_=c;for(auto&group:groups_)for(auto&chat:group.chats)if(chat.id==c){attachedFiles_=chat.attachedFiles;if(surface_)surface_->setComposerText(chat.draft);break;}draftDirty_=false;canvas_->invalidate_all();}
void MainWindow::createGroup(){ChatGroup g;g.id=makeId("group");g.name="New task group";g.expanded=true;for(auto&x:groups_)x.expanded=false;Chat c;c.id=makeId("chat");c.groupId=g.id;c.title="New conversation";g.chats.push_back(c);groups_.push_back(g);activeGroupId_=g.id;activeChatId_=c.id;attachedFiles_.clear();if(surface_)surface_->clearComposer();store_.saveGroup(g,nullptr);store_.saveChat(c,nullptr);canvas_->invalidate_all();}
void MainWindow::createChat(const std::string&g){auto it=std::find_if(groups_.begin(),groups_.end(),[&](const auto&v){return v.id==g;});if(it==groups_.end())return;Chat c;c.id=makeId("chat");c.groupId=g;c.title="New conversation";it->chats.insert(it->chats.begin(),c);it->expanded=true;activeGroupId_=g;activeChatId_=c.id;attachedFiles_.clear();if(surface_)surface_->clearComposer();store_.saveChat(c,nullptr);store_.saveGroup(*it,nullptr);canvas_->invalidate_all();}
void MainWindow::approveCommand(bool yes){
 if(!hasPendingCommand_||pendingCommandId_<0)return;
 const int id=pendingCommandId_;
 const bool accepted=llm_.resolveCommandApproval(id,yes);
 status_=accepted?(yes?"Command approved; executing in sandbox.":"Command rejected; model will be informed."):"Command approval is no longer pending.";
 hasPendingCommand_=false;pendingCommandId_=-1;pendingCommandText_.clear();pendingCommandProgram_.clear();pendingCommandArgs_.clear();
 if(canvas_)canvas_->invalidate_all();
}
void MainWindow::approveWrite(bool yes){
 if(!hasPendingWrite_)return;
 const std::string approvedPath=pendingPath_;
 if(yes){
  std::string e;
  if(files_.writeFile(approvedPath,pendingContent_,&e)){
   status_="Approved and saved "+approvedPath;
   for(auto& group:groups_)for(auto& chat:group.chats)if(chat.id==pendingChatId_){
    ChatMessage note;note.role="ai";note.text="User approved the proposed write and saved "+approvedPath+".";note.changedFiles={approvedPath};note.createdAt=(long long)time(nullptr);
    chat.messages.push_back(note);store_.appendMessage(chat.id,note,nullptr);
   }
   openFile(approvedPath);
  }else status_="Write failed: "+e;
 }else status_="Rejected AI write proposal for "+approvedPath+".";
 hasPendingWrite_=false;pendingPath_.clear();pendingContent_.clear();pendingOldContent_.clear();pendingReason_.clear();
 if(canvas_)canvas_->invalidate_all();
}

} // namespace syncflow::ui_native
