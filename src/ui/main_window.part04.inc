    bool draggingMainSplit_=false,draggingTopSplit_=false,draggingBottomSplit_=false,draggingChat_=false,selectingEditor_=false;
    bool chatUndocked_=false,chatFullscreen_=false,searchVisible_=false,gotoVisible_=false,moduleManager_=false;
};

MainWindow::MainWindow() : llm_(&files_, &sandbox_) {}
MainWindow::~MainWindow() {
    running_=false;
    llm_.cancel();
    if (hasPendingCommand_ && !pendingApprovalId_.empty()) {
        store_.resolveCommandApproval(pendingApprovalId_, "cancelled", (std::int64_t)time(nullptr), nullptr);
    }
    if (llmBusy_ && !pendingRunId_.empty()) {
        store_.updateRun(pendingRunId_, "cancelled", (std::int64_t)time(nullptr), "Application is closing.", nullptr);
    }
    if(inputContext_){XDestroyIC(inputContext_);inputContext_=nullptr;}
    if(instanceLockFd_>=0){::flock(instanceLockFd_,LOCK_UN);::close(instanceLockFd_);instanceLockFd_=-1;}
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
    std::string dbErr;
    std::string recoveryNotice;
    if (!store_.open(databasePath(), &dbErr)) {
        std::fprintf(stderr, "SyncFlow database error: %s\n", dbErr.c_str());
        return false;
    } else {
        const std::string lockPath = databasePath() + ".lock";
        instanceLockFd_ = ::open(lockPath.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
        if (instanceLockFd_ < 0) {
            std::fprintf(stderr, "SyncFlow cannot open its instance lock: %s\n", std::strerror(errno));
            return false;
        }
        if (::flock(instanceLockFd_, LOCK_EX | LOCK_NB) != 0) {
            const int lockError = errno;
            ::close(instanceLockFd_);
            instanceLockFd_ = -1;
            std::fprintf(stderr, "SyncFlow database is already in use by another instance: %s\n",
                         std::strerror(lockError));
            return false;
        }
    }
    std::string root;const char* env=std::getenv("SYNCFLOW_WORKSPACE");if(env&&*env)root=env;else{std::error_code ec;root=fs::current_path(ec).string();if(root.empty())root=std::getenv("HOME")?std::getenv("HOME"):".";}
    std::string e;
    if(!files_.setWorkspaceRoot(root,&e)){std::fprintf(stderr,"SyncFlow cannot open project root: %s\n",e.c_str());return false;}
    std::string projectId, projectError;
    if(!store_.ensureProject(files_.workspaceRoot().string(),&projectId,&projectError)){
        std::fprintf(stderr,"SyncFlow cannot register project: %s\n",projectError.c_str());return false;
    }
    std::string trustStateError;
    projectTrusted_ = store_.activeProjectTrusted(&trustStateError);
    if (!trustStateError.empty()) {
        std::fprintf(stderr,"SyncFlow cannot read project trust state: %s\n",trustStateError.c_str());
        return false;
    }
    auto initialProjectSettings = store_.loadProjectSettings(&trustStateError);
    if (!trustStateError.empty()) {
        std::fprintf(stderr,"SyncFlow cannot load project settings: %s\n",trustStateError.c_str());
        return false;
    }
    if (initialProjectSettings) {
        modelAlias_ = initialProjectSettings->modelAlias;
        thinkLevel_ = initialProjectSettings->thinkLevel;
    } else saveProjectSettings();
    RecoverySummary recovered;
    std::string recoveryError;
    if (!store_.recoverInterruptedState(&recovered, &recoveryError)) {
        std::fprintf(stderr, "SyncFlow cannot recover interrupted work: %s\n", recoveryError.c_str());
        return false;
    } else if (recovered.interruptedRuns || recovered.cancelledApprovals || recovered.unknownCommandResults || recovered.unknownWriteProposals) {
        recoveryNotice = " | Recovered " + std::to_string(recovered.interruptedRuns) +
            " interrupted run(s), cancelled " + std::to_string(recovered.cancelledApprovals) +
            " stale approval(s), marked " + std::to_string(recovered.unknownCommandResults) +
            " command result(s) unknown, " + std::to_string(recovered.unknownWriteProposals) + " interrupted write proposal(s) marked unknown.";
    }
    refreshFileList();
    groups_=store_.loadGroups();if(groups_.empty()){ChatGroup g;g.id=makeId("group");g.name="Getting started";g.expanded=true;Chat c;c.id=makeId("chat");c.groupId=g.id;c.title="First conversation";g.chats.push_back(c);groups_.push_back(g);store_.saveGroup(g,nullptr);store_.saveChat(c,nullptr);}
    activeGroupId_=groups_.front().id;if(!groups_.front().chats.empty())activeChatId_=groups_.front().chats.front().id;
    for(auto&g:groups_)for(auto&c:g.chats)if(c.id==activeChatId_){attachedFiles_=c.attachedFiles;break;}
    std::string proposalQueueError;
    pendingWriteQueue_ = store_.loadPendingWriteProposals(&proposalQueueError);
    activatePendingWrite();
    if (!proposalQueueError.empty()) recoveryNotice += " | Pending write proposals could not be loaded: " + proposalQueueError;
    else if (hasPendingWrite_) recoveryNotice += " | Restored " + std::to_string(pendingWriteQueue_.size()) + " pending write proposal(s) for review.";
    editor_.setText("// Open a project file from the Files pane to begin.\n", "cpp");
    editorRecoveryStateId_ = editor_.stateId();
    std::string editorRecoveryNotice;
    std::string editorRecoveryError;
    auto editorRecovery = store_.loadEditorRecovery(&editorRecoveryError);
    if (!editorRecoveryError.empty()) {
        editorRecoveryNotice = " | Editor recovery lookup failed: " + editorRecoveryError;
    } else if (editorRecovery && editorRecovery->baseExisted) {
        editorRecoveryPath_ = editorRecovery->filePath;
        FileReadOptions recoveryOptions;
        recoveryOptions.maxBytes = 16 * 1024 * 1024;
        std::string diskError;
        auto diskContent = files_.readFile(editorRecovery->filePath, &diskError, recoveryOptions);
        if (diskContent && *diskContent == editorRecovery->baseContent) {
            activeFile_ = editorRecovery->filePath;
            editorBaseContent_ = editorRecovery->baseContent;
            editor_.setText(editorRecovery->bufferContent, languageFor(activeFile_));
            editor_.markDirty();
            editorRecoveryStateId_ = editor_.stateId();
            editorRecoveryConflict_ = false;
            editorRecoveryNotice = " | Restored unsaved editor content for " + activeFile_;
        } else {
            editorRecoveryConflict_ = true;
            editorRecoveryNotice = " | An editor recovery snapshot for " + editorRecovery->filePath +
                " was retained because the disk file changed or could not be read.";
        }
    }
    std::string editorStateNotice;
    if (!editorRecovery && editorRecoveryError.empty()) {
        std::string stateError;
        auto savedState = store_.loadEditorState(&stateError);
        if (!stateError.empty()) {
            editorStateNotice = " | Editor position lookup failed: " + stateError;
        } else if (savedState && !savedState->activeFile.empty()) {
            std::string fileError;
            auto savedFile = files_.readFile(savedState->activeFile, &fileError);
            if (savedFile) {
                activeFile_ = savedState->activeFile;
                editorBaseContent_ = *savedFile;
                editor_.setText(*savedFile, languageFor(activeFile_));
                editor_.setCaret(std::min<std::size_t>(
                    static_cast<std::size_t>(std::max<std::int64_t>(0, savedState->caretOffset)),
                    editor_.text().size()));
                const int lastLine = std::max(0, editor_.scanMap().lineCount - 1);
                editorScrollLine_ = std::clamp<int>(
                    static_cast<int>(std::clamp<std::int64_t>(savedState->scrollLine, 0, lastLine)),
                    0, lastLine);
                editorRecoveryStateId_ = editor_.stateId();
                editorStateNotice = " | Restored editor position for " + activeFile_;
            } else {
                editorStateNotice = " | Saved editor file could not be reopened: " + fileError;
            }
        }
    }
    canvas_=std::make_unique<ui::Canvas>(window_,width_,height_);
    surface_=canvas_->add<WorkspaceSurface>(this);surface_->setBounds(width_,height_);surface_->r={0,0,width_,height_};for(auto&g:groups_)for(auto&c:g.chats)if(c.id==activeChatId_)surface_->setComposerText(c.draft);
    running_=true;status_="Project: "+files_.workspaceRoot().string()+" | Sandbox: "+(sandbox_.isAvailable()?sandbox_.backendName():"unavailable")+recoveryNotice+editorRecoveryNotice+editorStateNotice+(fileListTruncated_?" | File listing truncated; add rules to .syncflowignore.":"");if(!projectTrusted_)status_+=" | Project untrusted; agent tools are disabled until you trust it.";
    canvas_->invalidate_all();return true;
}

int MainWindow::run() {
    if(!initialize())return 1;const int xfd=ConnectionNumber(display_);
    while(running_){XEvent ev;while(XPending(display_)){XNextEvent(display_,&ev);handleEvent(ev);}ui::ctx().sched.run(anim::now_ms());ui::ctx().flush_dirty();XFlush(display_);
        const long long nowMs = (long long)anim::now_ms();
        if(draftDirty_&&nowMs>=draftDeadlineMs_)saveDraft();
        const std::uint64_t editorState = editor_.stateId();
        if(editorState!=editorRecoveryStateId_){
            editorRecoveryStateId_=editorState;
            if(editor_.isDirty()&&!activeFile_.empty()){
                editorRecoveryDeadlineMs_=nowMs+700;
                editorRecoveryPending_=true;
            }else{
                editorRecoveryPending_=false;
                if(editorRecoveryPath_.empty()||(editorRecoveryPath_==activeFile_&&!editorRecoveryConflict_)){
                    std::string clearError;
                    if(!store_.clearEditorRecovery(&clearError)&&!clearError.empty())
                        status_="Cannot clear editor recovery snapshot: "+clearError;
                    else { editorRecoveryPath_.clear(); editorRecoveryConflict_=false; }
                }
            }
        }
        if(editorRecoveryPending_&&nowMs>=editorRecoveryDeadlineMs_){
            std::string recoveryError;
            if(editorRecoveryPath_.empty()||editorRecoveryPath_==activeFile_){
                if(store_.saveEditorRecovery(activeFile_,editor_.text(),editorBaseContent_,true,&recoveryError)){
                    editorRecoveryPending_=false;
                    editorRecoveryPath_=activeFile_;
                }else{
                    status_="Editor recovery snapshot failed: "+recoveryError;
                    editorRecoveryDeadlineMs_=nowMs+2000;
                }
            }else{
                editorRecoveryPending_=false;
                editorRecoveryConflict_=true;
                status_="Existing recovery snapshot for "+editorRecoveryPath_+" retained; discard it to enable crash protection for another file.";
            }
        }
        handleLlmEvents();if(XPending(display_))continue;
        pollfd fds[2]={{xfd,POLLIN,0},{llm_.wakeFd(),POLLIN,0}};int n=llm_.wakeFd()>=0?2:1;int timeout=ui::ctx().sched.timeout_ms(anim::now_ms());
        if(draftDirty_){int due=(int)std::max(0LL,draftDeadlineMs_-(long long)anim::now_ms());timeout=timeout<0?due:std::min(timeout,due);}
        if(editorRecoveryPending_){int due=(int)std::max(0LL,editorRecoveryDeadlineMs_-(long long)anim::now_ms());timeout=timeout<0?due:std::min(timeout,due);}
        poll(fds,n,timeout);
    }
    saveDraft();return 0;
}

void MainWindow::handleEvent(XEvent& e) {
    if (inputContext_ && XFilterEvent(&e, window_)) return;
    if(e.type==ClientMessage&& (Atom)e.xclient.data.l[0]==wmDelete_){
        if(editor_.isDirty()){
            pendingOpenPath_.clear();pendingClose_=true;
            status_="Unsaved editor changes. Save, discard, or cancel closing SyncFlow.";
            if(canvas_)canvas_->invalidate_all();
        }else { saveEditorState(); running_=false; }
        return;
    }
    if(e.type==ConfigureNotify){width_=e.xconfigure.width;height_=e.xconfigure.height;if(canvas_)canvas_->resize(width_,height_);if(surface_)surface_->setBounds(width_,height_);return;}
    if(e.type==Expose){if(canvas_)canvas_->expose({e.xexpose.x,e.xexpose.y,e.xexpose.width,e.xexpose.height});return;}
    if(surface_&&surface_->handleInputEvent(e,display_,window_))return;
    if(e.type==ButtonPress){if(e.xbutton.button==Button4||e.xbutton.button==Button5){surface_->mouseWheel(e.xbutton.x,e.xbutton.y,e.xbutton.button==Button4?4:-4);return;}canvas_->pointer_down(e.xbutton.x,e.xbutton.y);surface_->click(e.xbutton.x,e.xbutton.y);return;}
    if(e.type==MotionNotify){canvas_->pointer_move(e.xmotion.x,e.xmotion.y);surface_->pointerMove(e.xmotion.x,e.xmotion.y,canvas_->pressing());return;}
    if(e.type==ButtonRelease){canvas_->pointer_up(e.xbutton.x,e.xbutton.y);surface_->pointerUp(e.xbutton.x,e.xbutton.y);return;}
    if(e.type==FocusIn){if(inputContext_)XSetICFocus(inputContext_);return;}if(e.type==FocusOut){if(inputContext_)XUnsetICFocus(inputContext_);return;}
    if(e.type==KeyPress){KeySym sym=NoSymbol;std::string text;if(inputContext_){char buf[128]{};Status st;int n=Xutf8LookupString(inputContext_,&e.xkey,buf,sizeof(buf)-1,&sym,&st);if(n>0)text.assign(buf,(size_t)n);}else{char buf[32]{};XLookupString(&e.xkey,buf,sizeof(buf),&sym,nullptr);text=buf;}surface_->handleKey(e.xkey,sym,text);return;}
}

bool MainWindow::saveDraft(){
    if(!draftDirty_)return true;
    for(auto&group:groups_)for(auto&chat:group.chats)if(chat.id==activeChatId_){
        chat.attachedFiles=attachedFiles_;
        std::string error;
        if(!store_.saveDraft(chat.id,chat.draft,chat.attachedFiles,&error)||
           !store_.saveChat(chat,&error)){
            status_="Cannot save chat draft: "+error;
            if(canvas_)canvas_->invalidate_all();
            return false;
        }
        draftDirty_=false;
        return true;
    }
    status_="Cannot save chat draft: active conversation no longer exists.";
    if(canvas_)canvas_->invalidate_all();
    return false;
}

void MainWindow::sendPrompt() {
    if (llmBusy_) { status_ = "A model request is already running."; canvas_->invalidate_all(); return; }
    Chat* chat = nullptr;
    for (auto& group : groups_) for (auto& item : group.chats) if (item.id == activeChatId_) chat = &item;
    if (!chat) return;
    const std::string prompt = chat->draft;
    if (prompt.empty()) return;

    ChatMessage message;
    message.role = "user";
    message.text = prompt;
    message.attachedFiles = attachedFiles_;
    message.createdAt = (std::int64_t)time(nullptr);
    chat->messages.push_back(message);
    store_.appendMessage(chat->id, message, nullptr);
    chat->draft.clear();
    chat->attachedFiles = attachedFiles_;
    if (surface_) surface_->clearComposer();
    store_.saveDraft(chat->id, "", attachedFiles_, nullptr);
    draftDirty_ = false;

    pendingChatId_ = chat->id;
    pendingRunId_ = makeId("run");
    pendingApprovalId_.clear();
    runEventSequence_ = 0;
    AgentRunRecord run;
    run.id = pendingRunId_;
    run.chatId = chat->id;
    run.modelAlias = modelAlias_;
    run.status = "queued";
    run.startedAt = (std::int64_t)time(nullptr);
    std::string persistenceError;
    if (!store_.createRun(run, &persistenceError)) {
        status_ = "Cannot start agent run: durable run storage failed: " + persistenceError;
        canvas_->invalidate_all();
        return;
    }
    if (!recordRunEvent("run_started", modelAlias_)) {
        store_.updateRun(pendingRunId_, "failed", (std::int64_t)time(nullptr),
                         "Could not persist run start event.", nullptr);
        canvas_->invalidate_all();
        return;
    }
    if (!store_.updateRun(pendingRunId_, "running", 0, "", &persistenceError)) {
        recordRunEvent("run_start_failed", persistenceError);
        status_ = "Cannot start agent run: " + persistenceError;
        canvas_->invalidate_all();
        return;
    }

    auto history = chat->messages;
    if (!history.empty()) history.pop_back();
    const bool allowProjectTools = projectTrusted_;
    if (!llm_.sendMessage(prompt, history, attachedFiles_, modelAlias_, thinkLevel_, allowProjectTools, &persistenceError)) {
        store_.updateRun(pendingRunId_, "failed", (std::int64_t)time(nullptr), persistenceError, nullptr);
        recordRunEvent("run_failed", persistenceError);
        status_ = persistenceError;
        canvas_->invalidate_all();
        return;
    }
    llmBusy_ = true;
    status_ = allowProjectTools ? "Waiting for model response…" : "Waiting for model response… | Project untrusted; agent tools are disabled.";
    canvas_->invalidate_all();
}

bool MainWindow::recordRunEvent(const std::string& eventType, const std::string& payload) {
    if (pendingRunId_.empty()) return false;
    RunEventRecord event;
    event.runId = pendingRunId_;
    event.sequence = runEventSequence_;
    event.eventType = eventType;
    event.payload = payload;
    event.createdAt = (std::int64_t)time(nullptr);
    std::string error;
    if (!store_.appendRunEvent(event, &error)) {
        status_ = "Run history persistence failed: " + error;
        return false;
    }
    ++runEventSequence_;
    return true;
}

void MainWindow::handleLlmEvents() {
    for (auto& event : llm_.drainEvents()) {
        if (event.type == LlmEventType::Progress) {
            recordRunEvent("progress", event.text);
            status_ = event.text;
            if (event.text == "Request cancelled.") {
                if (!pendingApprovalId_.empty()) {
                    store_.resolveCommandApproval(pendingApprovalId_, "cancelled",
                                                  (std::int64_t)time(nullptr), nullptr);
                    pendingApprovalId_.clear();
                    activeApprovalId_.clear();
                    pendingCommandId_ = -1;
                    pendingCommandArgs_.clear();
                    pendingCommandClassification_ = CommandClassification{};
                    hasPendingCommand_ = false;
                }
                store_.updateRun(pendingRunId_, "cancelled", (std::int64_t)time(nullptr), event.text, nullptr);
                recordRunEvent("run_cancelled", event.text);
                llmBusy_ = false;
            }
        } else if (event.type == LlmEventType::Error) {
            recordRunEvent("run_error", event.text);
            store_.updateRun(pendingRunId_, "failed", (std::int64_t)time(nullptr), event.text, nullptr);
            status_ = "LLM: " + event.text;
            llmBusy_ = false;
        } else if (event.type == LlmEventType::WriteProposal) {
            WriteProposalRecord proposal;
            proposal.id = makeId("proposal");
            proposal.runId = pendingRunId_;
            proposal.chatId = pendingChatId_;
            proposal.filePath = event.path;
            proposal.proposedContent = event.content;
            proposal.baseContent = event.oldContent;
            proposal.baseExisted = event.baseExisted;
            proposal.reason = event.reason;
            proposal.createdAt = (std::int64_t)time(nullptr);
            std::string persistenceError;
            if (!store_.createWriteProposal(proposal, &persistenceError)) {
                recordRunEvent("write_proposal_persistence_failed", event.path + "\n" + persistenceError);
                status_ = "Write proposal was not queued because it could not be persisted: " + persistenceError;
            } else {
                pendingWriteQueue_.push_back(std::move(proposal));
                activatePendingWrite();
                recordRunEvent("write_proposal_requested", event.path + "\n" + event.reason);
                status_ = std::to_string(pendingWriteQueue_.size()) +
                    " write proposal(s) waiting for review. Next: " + pendingPath_;
            }
        } else if (event.type == LlmEventType::CommandApproval) {
            CommandApprovalRecord approval;
            approval.id = makeId("approval");
            approval.runId = pendingRunId_;
            approval.commandId = event.commandId;
            approval.program = event.program;
            approval.argumentsJson = jsonStringArray(event.arguments);
            approval.workingDirectory = files_.workspaceRoot().string();
            approval.sandboxProfile = sandbox_.backendName();
            approval.requestedAt = (std::int64_t)time(nullptr);
            approval.riskLevel = event.commandClassification.riskLevel;
            approval.destructive = event.commandClassification.destructive;
            approval.networkCapable = event.commandClassification.networkCapable;
            approval.credentialSensitive = event.commandClassification.credentialSensitive;
            approval.longRunning = event.commandClassification.longRunning;
            for (const auto& reason : event.commandClassification.reasons) {
                if (!approval.riskReasons.empty()) approval.riskReasons += "\\n";
                approval.riskReasons += reason;
            }
            std::string persistenceError;
            if (!store_.createCommandApproval(approval, &persistenceError)) {
                llm_.resolveCommandApproval(event.commandId, false);
                recordRunEvent("command_approval_persistence_failed", persistenceError);
                status_ = "Command denied because its approval record could not be persisted: " + persistenceError;
            } else {
                pendingApprovalId_ = approval.id;
                activeApprovalId_ = approval.id;
                pendingCommandId_ = event.commandId;
                pendingCommandText_ = event.text;
                pendingCommandProgram_ = event.program;
                pendingCommandArgs_ = event.arguments;
                pendingCommandClassification_ = event.commandClassification;
                hasPendingCommand_ = true;
                recordRunEvent("command_approval_requested", approval.id + " " + event.text);
                status_ = event.text + " — inspect and approve or reject in the status bar.";
            }
        } else if (event.type == LlmEventType::CommandResult) {
            if (!activeApprovalId_.empty()) {
                std::string persistenceError;
                if (!store_.completeCommandExecution(activeApprovalId_, event.exitCode, event.timedOut, event.cancelled,
                                                      event.standardOutput, event.standardError,
                                                      (std::int64_t)time(nullptr), &persistenceError)) {
                    status_ = "Command ran, but its result could not be persisted: " + persistenceError;
                    recordRunEvent("command_result_persistence_failed", persistenceError);
                } else {
                    const std::string summary = event.program + " exit=" + std::to_string(event.exitCode) +
                        (event.timedOut ? " timed_out" : (event.cancelled ? " cancelled" : ""));
                    recordRunEvent("command_execution_result", summary);
                }
                activeApprovalId_.clear();
            } else {
                recordRunEvent("unmatched_command_result", event.program);
            }
        } else if (event.type == LlmEventType::Response) {
            Chat* chat = nullptr;
            for (auto& group : groups_) for (auto& item : group.chats) if (item.id == pendingChatId_) chat = &item;
            if (chat) {
                ChatMessage message;
                message.role = "ai";
                message.text = event.text;
                message.toolCalls = event.toolCalls;
                message.changedFiles = event.changedFiles;
                message.createdAt = (std::int64_t)time(nullptr);
                chat->messages.push_back(message);
                store_.appendMessage(chat->id, message, nullptr);
            }
            recordRunEvent("assistant_response", event.text);
            store_.updateRun(pendingRunId_, "completed", (std::int64_t)time(nullptr), "", nullptr);
            recordRunEvent("run_completed", "");
            status_ = "Model response received.";
            llmBusy_ = false;
        }
        if (canvas_) canvas_->invalidate_all();
    }
}

void MainWindow::switchProject(const std::string& canonicalRoot, bool bypassDirtyPrompt, bool forceReload) {
    if (canonicalRoot.empty() || (!forceReload && canonicalRoot == files_.workspaceRoot().string())) return;
    if (llmBusy_ || hasPendingCommand_ || hasPendingWrite_) {
        status_ = "Finish or cancel the active agent request before switching projects.";
        if (canvas_) canvas_->invalidate_all();
        return;
    }
    if (!bypassDirtyPrompt && editor_.isDirty()) {
        pendingProjectPath_ = canonicalRoot;
        pendingOpenPath_.clear();
        pendingClose_ = false;
        status_ = "Unsaved editor changes. Save, discard, or cancel before switching projects.";
        if (canvas_) canvas_->invalidate_all();
        return;
    }

    const std::string previousRoot = files_.workspaceRoot().string();
    const auto previousGroups = groups_;
    saveEditorState();
    if (!saveDraft()) return;
    std::string error;
    editorConflict_ = false;
    if (!files_.setWorkspaceRoot(canonicalRoot, &error)) {
        pendingRelinkPath_ = canonicalRoot;
        status_ = "Cannot open this project root: " + error + " | Use Relink project to choose its moved folder.";
        if (canvas_) canvas_->invalidate_all();
        return;
    }
    std::string projectId;
    if (!store_.ensureProject(files_.workspaceRoot().string(), &projectId, &error)) {
        std::string restoreError;
        files_.setWorkspaceRoot(previousRoot, &restoreError);
        std::string ignoredProjectId;
        store_.ensureProject(files_.workspaceRoot().string(), &ignoredProjectId, nullptr);
        status_ = "Cannot register project: " + error;
        if (!restoreError.empty()) status_ += " | Restore failed: " + restoreError;
        if (canvas_) canvas_->invalidate_all();
        return;
    }
    projectTrusted_ = store_.activeProjectTrusted(&error);
    if (!error.empty()) {
        std::string restoreError;
        files_.setWorkspaceRoot(previousRoot, &restoreError);
        std::string ignoredProjectId;
        store_.ensureProject(files_.workspaceRoot().string(), &ignoredProjectId, nullptr);
        projectTrusted_ = store_.activeProjectTrusted();
        status_ = "Cannot read project trust state: " + error;
        if (!restoreError.empty()) status_ += " | Restore failed: " + restoreError;
        if (canvas_) canvas_->invalidate_all();
        return;
    }

    auto projectSettings = store_.loadProjectSettings(&error);
    if (!error.empty()) {
        std::string restoreError;
        files_.setWorkspaceRoot(previousRoot, &restoreError);
        std::string ignoredProjectId;
        store_.ensureProject(files_.workspaceRoot().string(), &ignoredProjectId, nullptr);
        projectTrusted_ = store_.activeProjectTrusted();
        status_ = "Cannot load project settings: " + error;
        if (!restoreError.empty()) status_ += " | Restore failed: " + restoreError;
        if (canvas_) canvas_->invalidate_all();
        return;
    }
    if (projectSettings) {
        modelAlias_ = projectSettings->modelAlias;
        thinkLevel_ = projectSettings->thinkLevel;
    } else {
        modelAlias_ = "hydrogen";
        thinkLevel_ = "medium";
        saveProjectSettings();
    }
    groups_ = store_.loadGroups(&error);
    if (!error.empty()) {
        std::string restoreError;
        files_.setWorkspaceRoot(previousRoot, &restoreError);
        std::string ignoredProjectId;
        store_.ensureProject(files_.workspaceRoot().string(), &ignoredProjectId, nullptr);
        projectTrusted_ = store_.activeProjectTrusted();
        groups_ = previousGroups;
        status_ = "Cannot load project conversations: " + error;
        if (canvas_) canvas_->invalidate_all();
        return;
    }
    std::string projectWarning;
    if (groups_.empty()) {
        ChatGroup group;
        group.id = makeId("group");
        group.name = "Getting started";
        group.expanded = true;
        Chat chat;
        chat.id = makeId("chat");
        chat.groupId = group.id;
        chat.title = "First conversation";
        group.chats.push_back(chat);
        if (!store_.saveGroup(group, &error) || !store_.saveChat(chat, &error))
            projectWarning = " | Initial conversation could not be saved: " + error;
        groups_.push_back(std::move(group));
    }
    activeGroupId_ = groups_.front().id;
    activeChatId_ = groups_.front().chats.empty() ? std::string() : groups_.front().chats.front().id;
    attachedFiles_.clear();
    if (surface_) surface_->clearComposer();
    draftDirty_ = false;
    activeFile_.clear();
    editorBaseContent_.clear();
    editorRecoveryPath_.clear();
    editorRecoveryConflict_ = false;
    editor_.setText("", "text");
    editor_.markSaved();
    editorRecoveryStateId_ = editor_.stateId();
    editorRecoveryPending_ = false;
    std::string recoveryError;
    auto recovery = store_.loadEditorRecovery(&recoveryError);
    if (recovery && recovery->baseExisted) {
        editorRecoveryPath_ = recovery->filePath;
        FileReadOptions recoveryOptions;
        recoveryOptions.maxBytes = 16 * 1024 * 1024;
        std::string diskError;
        auto diskContent = files_.readFile(recovery->filePath, &diskError, recoveryOptions);
        if (diskContent && *diskContent == recovery->baseContent) {
            activeFile_ = recovery->filePath;
            editorBaseContent_ = recovery->baseContent;
            editor_.setText(recovery->bufferContent, languageFor(activeFile_));
            editor_.markDirty();
            editorRecoveryStateId_ = editor_.stateId();
            editorRecoveryConflict_ = false;
            projectWarning = " | Restored unsaved editor content for " + activeFile_;
        } else {
            editorRecoveryConflict_ = true;
            projectWarning = " | Recovery snapshot retained for " + recovery->filePath +
                " because the disk file changed or could not be read.";
        }
    } else if (!recoveryError.empty()) {
        projectWarning = " | Editor recovery lookup failed: " + recoveryError;
    }
    editorScrollLine_ = 0;
    if (!recovery && recoveryError.empty()) {
        std::string stateError;
        auto savedState = store_.loadEditorState(&stateError);
        if (!stateError.empty()) projectWarning += " | Editor position lookup failed: " + stateError;
        else if (savedState && !savedState->activeFile.empty()) {
            std::string fileError;
            auto savedFile = files_.readFile(savedState->activeFile, &fileError);
            if (savedFile) {
                activeFile_ = savedState->activeFile;
                editorBaseContent_ = *savedFile;
                editor_.setText(*savedFile, languageFor(activeFile_));
                editor_.setCaret(std::min<std::size_t>(
                    static_cast<std::size_t>(std::max<std::int64_t>(0, savedState->caretOffset)),
                    editor_.text().size()));
                const int lastLine = std::max(0, editor_.scanMap().lineCount - 1);
                editorScrollLine_ = std::clamp<int>(
                    static_cast<int>(std::clamp<std::int64_t>(savedState->scrollLine, 0, lastLine)),
                    0, lastLine);
                editorRecoveryStateId_ = editor_.stateId();
                projectWarning += " | Restored editor position for " + activeFile_;
            } else projectWarning += " | Saved editor file could not be reopened: " + fileError;
        }
    }
    pendingProjectPath_.clear();
    pendingRelinkPath_.clear();
    pendingOpenPath_.clear();
    pendingOpenTextOverride_ = false;
    pendingTextOverridePath_.clear();
    refreshFileList();
    std::string proposalError;
    pendingWriteQueue_ = store_.loadPendingWriteProposals(&proposalError);
    activatePendingWrite();
    if (!proposalError.empty()) projectWarning += " | Pending proposals could not be loaded: " + proposalError;
    else if (hasPendingWrite_) projectWarning += " | Restored " + std::to_string(pendingWriteQueue_.size()) + " pending proposal(s).";
    status_ = "Switched project: " + files_.workspaceRoot().string() + projectWarning;
    if (!projectTrusted_) status_ += " | Project untrusted; agent tools are disabled until you trust it.";
    if (fileListTruncated_) status_ += " | File listing truncated; see .syncflowignore.";
    if (canvas_) canvas_->invalidate_all();
}


void MainWindow::relinkProject(const std::string& oldCanonicalRoot,
                               const std::string& newCanonicalRoot, bool bypassDirtyPrompt) {
    if (oldCanonicalRoot.empty() || newCanonicalRoot.empty()) return;
    if (llmBusy_ || hasPendingCommand_ || hasPendingWrite_) {
        status_ = "Finish or cancel the active agent request and review queued proposals before relinking.";
        if (canvas_) canvas_->invalidate_all();
        return;
    }
    if (!bypassDirtyPrompt && editor_.isDirty()) {
        pendingRelinkPath_ = oldCanonicalRoot;
        pendingProjectPath_ = newCanonicalRoot;
        pendingOpenPath_.clear();
        pendingClose_ = false;
        status_ = "Unsaved editor changes. Save, discard, or cancel before relinking this project.";
        if (canvas_) canvas_->invalidate_all();
        return;
    }
    FileService validation;
    std::string error;
    if (!validation.setWorkspaceRoot(newCanonicalRoot, &error)) {
        status_ = "Cannot relink to this folder: " + error;
        if (canvas_) canvas_->invalidate_all();
        return;
    }
    const std::string canonicalNewRoot = validation.workspaceRoot().string();
    if (!saveDraft()) return;
    if (!store_.relinkProject(oldCanonicalRoot, canonicalNewRoot, &error)) {
        status_ = "Project relink failed: " + error;
        if (canvas_) canvas_->invalidate_all();
        return;
    }
    pendingProjectPath_.clear();
    pendingRelinkPath_.clear();
    switchProject(canonicalNewRoot, true, true);
}


void MainWindow::refreshFileList(){fileList_=files_.listFiles(nullptr,&fileListTruncated_);}
void MainWindow::saveProjectSettings() {
    ProjectSettings settings;
    settings.modelAlias = modelAlias_;
    settings.thinkLevel = thinkLevel_;
    std::string error;
    if (!store_.saveProjectSettings(settings, &error) && !error.empty())
        status_ = "Could not save project settings: " + error;
}

void MainWindow::saveEditorState() {
    if (activeFile_.empty()) return;
    ProjectEditorState state;
    state.activeFile = activeFile_;
    state.caretOffset = static_cast<std::int64_t>(editor_.caret());
    state.scrollLine = std::max(0, editorScrollLine_);
    std::string error;
    if (!store_.saveEditorState(state, &error) && !error.empty())
        status_ = "Could not save project editor position: " + error;
}

void MainWindow::saveEditor(){
    if(activeFile_.empty()){status_="No file open.";return;}
    if(!editor_.isDirty()){
        status_="No unsaved changes in "+activeFile_;
        saveEditorState();
        canvas_->invalidate_all();
        return;
    }
    std::string error;
    if(!files_.writeFileIfUnchanged(activeFile_,editor_.text(),editorBaseContent_,true,&error)){
        if(error.rfind("Proposal is stale:",0)==0){
            editorConflict_=true;
            status_="File changed outside SyncFlow. Reload, explicitly overwrite, or keep editing.";
        }else status_="Save failed: "+error;
        canvas_->invalidate_all();
        return;
    }
    editorConflict_=false;
    editor_.markSaved();
    editorBaseContent_=editor_.text();
    editorRecoveryStateId_=editor_.stateId();
    editorRecoveryPending_=false;
    std::string recoveryError;
    if(editorRecoveryPath_.empty()||editorRecoveryPath_==activeFile_){
        if(!store_.clearEditorRecovery(&recoveryError)&&!recoveryError.empty())
            status_="Saved "+activeFile_+" but could not clear recovery snapshot: "+recoveryError;
        else { editorRecoveryPath_.clear(); editorRecoveryConflict_=false; status_="Saved "+activeFile_; }
    }else{
        editorRecoveryConflict_=true;
        status_="Saved "+activeFile_+"; recovery snapshot for "+editorRecoveryPath_+" was retained.";
    }
    refreshFileList();
    if(fileListTruncated_)status_+=" | File listing truncated; see .syncflowignore.";
    saveEditorState();
    canvas_->invalidate_all();
}
void MainWindow::openFile(const std::string&p, bool textOverride, bool bypassDirtyPrompt){
    if(!bypassDirtyPrompt&&editor_.isDirty()&&activeFile_!=p){
        pendingOpenPath_=p;
        pendingOpenTextOverride_=textOverride;
        pendingClose_=false;
        status_="Unsaved editor changes. Save, discard, or cancel before opening "+p+".";
        canvas_->invalidate_all();
        return;
    }
    if(activeFile_==p&&editor_.isDirty()&&!bypassDirtyPrompt){
        status_="The active file already contains unsaved changes.";
        return;
    }
    std::string error;
    FileReadOptions options;
    if(textOverride){options.maxBytes=16*1024*1024;options.allowBinary=true;}
    auto data=files_.readFile(p,&error,options);
    if(!data){
        if(!textOverride&&(error.find("binary data")!=std::string::npos||
                           error.find("configured read limit")!=std::string::npos)){
            pendingTextOverridePath_=p;
            status_="Open blocked: "+error+" Use Open as text for a bounded 16 MiB override.";
        }else{
            pendingTextOverridePath_.clear();
            status_="Open failed: "+error;
        }
        canvas_->invalidate_all();
        return;
    }
    pendingTextOverridePath_.clear();
    if (!activeFile_.empty() && activeFile_ != p) saveEditorState();
    activeFile_=p;
    refreshFileList();
    editor_.setText(*data,languageFor(p));
    editorBaseContent_=*data;
    editorConflict_=false;
    editorRecoveryStateId_=editor_.stateId();
    editorRecoveryPending_=false;
    if(editorRecoveryPath_.empty()||(editorRecoveryPath_==p&&!editorRecoveryConflict_)){
        store_.clearEditorRecovery(nullptr);
        editorRecoveryPath_.clear();
    }
    editorScrollLine_=0;
    status_="Opened "+p+" | "+std::to_string(editor_.scanMap().lineCount)+" lines";
    if(textOverride)status_+=" | explicit text override";
    if(fileListTruncated_)status_+=" | File listing truncated; see .syncflowignore.";
    saveEditorState();
    canvas_->invalidate_all();
}
void MainWindow::selectChat(const std::string&g,const std::string&c){if(!saveDraft())return;activeGroupId_=g;activeChatId_=c;for(auto&group:groups_)for(auto&chat:group.chats)if(chat.id==c){attachedFiles_=chat.attachedFiles;if(surface_)surface_->setComposerText(chat.draft);break;}draftDirty_=false;canvas_->invalidate_all();}
void MainWindow::createGroup(){if(!saveDraft())return;ChatGroup g;g.id=makeId("group");g.name="New task group";g.expanded=true;for(auto&x:groups_)x.expanded=false;Chat c;c.id=makeId("chat");c.groupId=g.id;c.title="New conversation";g.chats.push_back(c);groups_.push_back(g);activeGroupId_=g.id;activeChatId_=c.id;attachedFiles_.clear();if(surface_)surface_->clearComposer();store_.saveGroup(g,nullptr);store_.saveChat(c,nullptr);canvas_->invalidate_all();}
void MainWindow::createChat(const std::string&g){if(!saveDraft())return;auto it=std::find_if(groups_.begin(),groups_.end(),[&](const auto&v){return v.id==g;});if(it==groups_.end())return;Chat c;c.id=makeId("chat");c.groupId=g;c.title="New conversation";it->chats.insert(it->chats.begin(),c);it->expanded=true;activeGroupId_=g;activeChatId_=c.id;attachedFiles_.clear();if(surface_)surface_->clearComposer();store_.saveChat(c,nullptr);store_.saveGroup(*it,nullptr);canvas_->invalidate_all();}
void MainWindow::approveCommand(bool yes) {
    if (!hasPendingCommand_ || pendingCommandId_ < 0 || pendingApprovalId_.empty()) return;
    const int commandId = pendingCommandId_;
    const std::string approvalId = pendingApprovalId_;
    const std::string decision = yes ? "allowed" : "denied";
    std::string persistenceError;
    const bool accepted = llm_.resolveCommandApproval(commandId, yes, [&] {
        return store_.resolveCommandApproval(approvalId, decision,
                                             (std::int64_t)time(nullptr), &persistenceError);
    });
    if (!accepted && !persistenceError.empty()) {
        // Fail closed: if the durable decision cannot be recorded, release the
        // worker only with a denial so the command cannot execute.
        llm_.resolveCommandApproval(commandId, false);
        store_.resolveCommandApproval(approvalId, "cancelled", (std::int64_t)time(nullptr), nullptr);
        activeApprovalId_.clear();
        status_ = "Command denied because its decision could not be persisted: " + persistenceError;
        recordRunEvent("command_approval_persistence_failed", persistenceError);
    } else if (accepted) {
        recordRunEvent("command_approval_decided", approvalId + " " + decision);
        status_ = yes ? "Command approved; executing in sandbox." : "Command rejected; model will be informed.";
        if (!yes) activeApprovalId_.clear();
    } else {
        activeApprovalId_.clear();
        status_ = "Command approval is no longer pending.";
    }
    hasPendingCommand_ = false;
    pendingCommandId_ = -1;
    pendingApprovalId_.clear();
    pendingCommandText_.clear();
    pendingCommandProgram_.clear();
    pendingCommandArgs_.clear();
    pendingCommandClassification_ = CommandClassification{};
    if (canvas_) canvas_->invalidate_all();
}
void MainWindow::activatePendingWrite() {
    hasPendingWrite_ = !pendingWriteQueue_.empty();
    if (!hasPendingWrite_) {
        pendingPath_.clear();
        pendingContent_.clear();
        pendingOldContent_.clear();
        pendingReason_.clear();
        pendingBaseExisted_ = true;
        pendingChatId_.clear();
        return;
    }
    const auto& proposal = pendingWriteQueue_.front();
    pendingPath_ = proposal.filePath;
    pendingContent_ = proposal.proposedContent;
    pendingOldContent_ = proposal.baseContent;
    pendingReason_ = proposal.reason;
    pendingBaseExisted_ = proposal.baseExisted;
    pendingChatId_ = proposal.chatId;
}

void MainWindow::approveWrite(bool yes) {
    if (pendingWriteQueue_.empty()) { activatePendingWrite(); return; }
    const WriteProposalRecord proposal = pendingWriteQueue_.front();
    std::string error;
    auto recordProposalEvent = [&](const std::string& eventType, const std::string& payload) {
        std::string readError;
        const auto events = store_.loadRunEvents(proposal.runId, &readError);
        RunEventRecord event;
        event.runId = proposal.runId;
        event.sequence = events.empty() ? 0 : events.back().sequence + 1;
        event.eventType = eventType;
        event.payload = payload;
        event.createdAt = (std::int64_t)time(nullptr);
        store_.appendRunEvent(event, nullptr);
    };
    if (!yes) {
        if (!store_.resolveWriteProposal(proposal.id, "rejected", &error)) {
            status_ = "Could not persist write rejection: " + error;
            if (canvas_) canvas_->invalidate_all();
            return;
        }
        recordProposalEvent("write_proposal_rejected", proposal.filePath);
        status_ = "Rejected write proposal for " + proposal.filePath;
    } else {
        if (!store_.resolveWriteProposal(proposal.id, "approved", &error)) {
            status_ = "Could not persist write approval: " + error;
            if (canvas_) canvas_->invalidate_all();
            return;
        }
        std::string writeError;
        if (!files_.writeFileIfUnchanged(proposal.filePath, proposal.proposedContent,
                                         proposal.baseContent, proposal.baseExisted, &writeError)) {
            if (writeError.rfind("Proposal is stale:", 0) == 0) {
                if (!store_.resolveWriteProposal(proposal.id, "stale", &error)) {
                    status_ = "File changed since proposal creation; stale state could not be persisted: " + error;
                    if (canvas_) canvas_->invalidate_all();
                    return;
                }
                recordProposalEvent("write_proposal_stale", proposal.filePath + "\\n" + writeError);
                status_ = "Rejected stale write proposal for " + proposal.filePath + ": " + writeError;
            } else if (writeError.rfind("Proposal saved but parent directory sync failed:", 0) == 0) {
                if (!store_.resolveWriteProposal(proposal.id, "unknown", &error))
                    status_ = "Proposal may have been applied but its result is unknown: " + error;
                else status_ = "Proposal may have been applied; directory sync failed. Inspect " + proposal.filePath;
                recordProposalEvent("write_proposal_unknown", proposal.filePath + "\\n" + writeError);
            } else {
                if (!store_.resolveWriteProposal(proposal.id, "failed", &error)) {
                    status_ = "Write failed: " + writeError + " | Could not persist failure: " + error;
                    if (canvas_) canvas_->invalidate_all();
                    return;
                }
                recordProposalEvent("write_proposal_failed", proposal.filePath + "\\n" + writeError);
                status_ = "Write failed: " + writeError;
            }
        } else {
            if (!store_.resolveWriteProposal(proposal.id, "applied", &error))
                status_ = "Saved " + proposal.filePath + "; proposal result could not be persisted and will recover as unknown: " + error;
            else status_ = "Approved and saved " + proposal.filePath;
            recordProposalEvent("write_proposal_applied", proposal.filePath);
            for (auto& group : groups_) for (auto& chat : group.chats) if (chat.id == proposal.chatId) {
                ChatMessage note;
                note.role = "ai";
                note.text = "User approved the proposed write and saved " + proposal.filePath + ".";
                note.changedFiles = {proposal.filePath};
                note.createdAt = (long long)time(nullptr);
                chat.messages.push_back(note);
                store_.appendMessage(chat.id, note, nullptr);
            }
            openFile(proposal.filePath);
        }
    }
    pendingWriteQueue_.erase(pendingWriteQueue_.begin());
    activatePendingWrite();
    if (hasPendingWrite_)
        status_ += " | " + std::to_string(pendingWriteQueue_.size()) + " proposal(s) remain; next: " + pendingPath_;
    if (canvas_) canvas_->invalidate_all();
}

} // namespace syncflow::ui_native
