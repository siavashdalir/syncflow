    bool handleInputEvent(XEvent& e, Display* dpy, Window win) {
        if (e.type == ButtonPress && directoryBrowserOpen_ &&
            (e.xbutton.button == Button4 || e.xbutton.button == Button5)) {
            const int h = std::min(560, height_ - 70);
            const int listY = 38 + 76, footerY = 38 + h - 46;
            if (e.xbutton.x >= 88 && e.xbutton.x < 88 + std::min(560, width_ - 36) &&
                e.xbutton.y >= listY && e.xbutton.y < footerY) {
                const int maxScroll = std::max(0, (int)browseDirectories_.size() -
                    std::max(1, (footerY - listY - 6) / 28));
                browseScroll_ = std::clamp(browseScroll_ + (e.xbutton.button == Button4 ? -3 : 3),
                                           0, maxScroll);
                if (owner_ && owner_->canvas_) owner_->canvas_->invalidate_all();
                return true;
            }
        }
        if (e.type == ButtonPress) {
            const int x = e.xbutton.x, y = e.xbutton.y;
            const bool composerHit = chatInput_.rect().contains(x, y);
            const bool searchHit = searchInput_.rect().contains(x, y);
            const bool projectPathHit = projectPathEntryOpen_ && projectPathInput_.rect().contains(x, y);
            if (!composerHit) chatInput_.set_focused(false);
            if (!searchHit) searchInput_.set_focused(false);
            if (!projectPathHit) projectPathInput_.set_focused(false);
        }
        if (chatInput_.handle_xevent(dpy, win, e)) return true;
        if (searchInput_.handle_xevent(dpy, win, e)) return true;
        if (projectPathInput_.handle_xevent(dpy, win, e)) return true;
        return false;
    }

    void draw(cairo_t* cr, double) override {
        if (!owner_) return;
        currentCr_ = cr;
        fw::Cairo c(cr);
        const auto& t = theme::active_tokens();
        c.fill_rect(0, 0, width_, height_, t.window_bg);
        if (chatFullscreen_) { drawFullscreenChat(c); if(owner_->hasPendingCommand_)drawCommandApproval(c); return; }

        const int topBar = 38;
        const int statusHeight = 18;
        int chatHeight = chatUndocked_ ? 262 + statusHeight : 58 + statusHeight;
        int workBottom = std::max(topBar + 80, height_ - chatHeight);
        drawGlobalBar(c, topBar);
        drawWorkspace(c, topBar, workBottom - topBar);
        if (chatUndocked_) drawUndockedChat(c, workBottom, std::max(0, height_ - statusHeight - workBottom));
        else drawFloatingChat(c, workBottom, std::max(0, height_ - statusHeight - workBottom));
        drawProjectMenu(c);
        drawDirectoryBrowser(c);
        drawWriteProposalReview(c);
        drawStatus(c, height_ - 18);
        if(owner_->hasPendingCommand_)drawCommandApproval(c);
    }

    void handleKey(XKeyEvent& key, KeySym sym, const std::string& utf8) {
        if (!owner_) return;
        if (sym == XK_Escape && directoryBrowserOpen_) { directoryBrowserOpen_ = false; projectMenuOpen_ = true; owner_->canvas_->invalidate_all(); return; }
        if (sym == XK_Escape && projectMenuOpen_) { projectMenuOpen_ = false; projectPathEntryOpen_ = false; projectPathInput_.set_focused(false); owner_->canvas_->invalidate_all(); return; }
        if (chatInput_.is_focused() || searchInput_.is_focused() || projectPathInput_.is_focused()) return;
        const bool ctrl = (key.state & ControlMask) != 0;
        const bool shift = (key.state & ShiftMask) != 0;
        if (ctrl && (sym == XK_s || sym == XK_S)) { owner_->saveEditor(); return; }
        if (ctrl && (sym == XK_z || sym == XK_Z)) { owner_->editor_.undo(); owner_->canvas_->invalidate_all(); return; }
        if (ctrl && (sym == XK_y || sym == XK_Y)) { owner_->editor_.redo(); owner_->canvas_->invalidate_all(); return; }
        if (ctrl && (sym == XK_a || sym == XK_A)) { owner_->editor_.selectAll(); owner_->canvas_->invalidate_all(); return; }
        if (ctrl && (sym == XK_f || sym == XK_F)) { searchVisible_ = !searchVisible_; owner_->canvas_->invalidate_all(); return; }
        if (ctrl && sym == XK_g) { gotoVisible_ = !gotoVisible_; owner_->canvas_->invalidate_all(); return; }
        if (sym == XK_Escape) { searchVisible_ = gotoVisible_ = false; return; }

        const std::string& text = owner_->editor_.text();
        const auto& scan = owner_->editor_.scanMap();
        std::size_t p = owner_->editor_.caret();
        if (sym == XK_Left) { owner_->editor_.setCaret(previousUtf8(text,p), shift); }
        else if (sym == XK_Right) { owner_->editor_.setCaret(nextUtf8(text,p), shift); }
        else if (sym == XK_Home || sym == XK_End) {
            int line = lineForOffset(scan, p); std::size_t start = lineOffset(scan, line);
            std::size_t end = text.find('\n', start); if (end == std::string::npos) end = text.size();
            owner_->editor_.setCaret(sym == XK_Home ? start : end, shift);
        } else if (sym == XK_Up || sym == XK_Down) {
            int line = lineForOffset(scan, p); std::size_t start = lineOffset(scan, line);
            std::size_t col = p - start;
            int targetLine = std::clamp(line + (sym == XK_Up ? -1 : 1), 1, scan.lineCount);
            std::size_t targetStart = lineOffset(scan, targetLine), targetEnd = text.find('\n', targetStart);
            if (targetEnd == std::string::npos) targetEnd = text.size();
            owner_->editor_.setCaret(std::min(targetStart + col, targetEnd), shift);
        } else if (sym == XK_BackSpace) owner_->editor_.backspace();
        else if (sym == XK_Delete) owner_->editor_.eraseForward();
        else if (sym == XK_Return || sym == XK_KP_Enter) owner_->editor_.insert("\n");
        else if (sym == XK_Tab) owner_->editor_.insert("    ");
        else if (!ctrl && !(key.state & Mod1Mask) && !utf8.empty()) owner_->editor_.insert(utf8);
        int line = lineForOffset(owner_->editor_.scanMap(), owner_->editor_.caret());
        if (line < owner_->editorScrollLine_ + 3) owner_->editorScrollLine_ = std::max(0, line - 4);
        else if (line > owner_->editorScrollLine_ + editorPageRows_ - 4) owner_->editorScrollLine_ = line - editorPageRows_ + 4;
        owner_->canvas_->invalidate_all();
    }

    void mouseWheel(int x, int y, int delta) {
        if (!owner_) return;
        if (topPane_.outer.contains(x,y) && moduleTop_=="fileSelector") fileScroll_ = std::max(0, fileScroll_ - delta);
        else if (middlePane_.outer.contains(x,y) && moduleMiddle_=="chatHistory") historyScroll_ = std::max(0, historyScroll_ - delta);
        else if (leftPane_.body.contains(x,y)) owner_->editorScrollLine_ = std::max(0, owner_->editorScrollLine_ - delta);
        owner_->canvas_->invalidate_all();
    }

    void click(int x, int y) {
        if (!owner_) return;
        if(y>=height_-18&&owner_->editorConflict_){
            if(x>width_-220&&x<width_-160){
                std::string error;
                auto disk=owner_->files_.readFile(owner_->activeFile_,&error);
                if(disk){
                    owner_->editor_.setText(*disk,owner_->languageFor(owner_->activeFile_));
                    owner_->editorBaseContent_=*disk;
                    owner_->editorScrollLine_=0;
                    owner_->editorRecoveryStateId_=owner_->editor_.stateId();
                    owner_->editorRecoveryPending_=false;
                    owner_->editorConflict_=false;
                    if(owner_->editorRecoveryPath_.empty()||owner_->editorRecoveryPath_==owner_->activeFile_){
                        owner_->store_.clearEditorRecovery(nullptr);
                        owner_->editorRecoveryPath_.clear();
                        owner_->editorRecoveryConflict_=false;
                    }
                    owner_->saveEditorState();
                    owner_->status_="Reloaded external changes to "+owner_->activeFile_;
                }else owner_->status_="Reload failed: "+error;
            }else if(x>width_-150&&x<width_-80){
                std::string error;
                if(owner_->files_.writeFile(owner_->activeFile_,owner_->editor_.text(),&error)){
                    owner_->editor_.markSaved();
                    owner_->editorBaseContent_=owner_->editor_.text();
                    owner_->editorRecoveryStateId_=owner_->editor_.stateId();
                    owner_->editorRecoveryPending_=false;
                    owner_->editorConflict_=false;
                    if(owner_->editorRecoveryPath_.empty()||owner_->editorRecoveryPath_==owner_->activeFile_){
                        owner_->store_.clearEditorRecovery(nullptr);
                        owner_->editorRecoveryPath_.clear();
                        owner_->editorRecoveryConflict_=false;
                    }
                    owner_->refreshFileList();
                    owner_->saveEditorState();
                    owner_->status_="Explicitly overwrote external changes in "+owner_->activeFile_;
                }else owner_->status_="Overwrite failed: "+error;
            }else if(x>width_-78){
                owner_->editorConflict_=false;
                owner_->status_="Buffer retained. Saving again will recheck the disk version.";
            }
            owner_->canvas_->invalidate_all();
            return;
        }
        if(y>=height_-18&&(owner_->pendingClose_||!owner_->pendingOpenPath_.empty()||!owner_->pendingProjectPath_.empty())){
            if(x>width_-220&&x<width_-160){
                owner_->saveEditor();
                if(!owner_->editor_.isDirty()){
                    if(owner_->pendingClose_){owner_->pendingClose_=false;owner_->running_=false;}
                    else if(!owner_->pendingProjectPath_.empty()){
                        const std::string path=owner_->pendingProjectPath_;
                        const std::string oldRoot=owner_->pendingRelinkPath_;
                        owner_->pendingProjectPath_.clear();
                        if(!oldRoot.empty())owner_->relinkProject(oldRoot,path,true);
                        else owner_->switchProject(path,true);
                    }else{
                        const std::string path=owner_->pendingOpenPath_;
                        const bool textOverride=owner_->pendingOpenTextOverride_;
                        owner_->pendingOpenPath_.clear();owner_->pendingOpenTextOverride_=false;
                        owner_->openFile(path,textOverride,true);
                    }
                }
            }else if(x>width_-150&&x<width_-80){
                if(owner_->pendingClose_){owner_->store_.clearEditorRecovery(nullptr);owner_->saveEditorState();owner_->pendingClose_=false;owner_->running_=false;}
                else if(!owner_->pendingProjectPath_.empty()){
                    const std::string path=owner_->pendingProjectPath_;
                    const std::string oldRoot=owner_->pendingRelinkPath_;
                    owner_->store_.clearEditorRecovery(nullptr);
                    owner_->editorRecoveryPath_.clear();
                    owner_->pendingProjectPath_.clear();
                    if(!oldRoot.empty())owner_->relinkProject(oldRoot,path,true);
                    else owner_->switchProject(path,true);
                }else{
                    const std::string path=owner_->pendingOpenPath_;
                    const bool textOverride=owner_->pendingOpenTextOverride_;
                    owner_->store_.clearEditorRecovery(nullptr);
                    owner_->editorRecoveryPath_.clear();
                    owner_->pendingOpenPath_.clear();owner_->pendingOpenTextOverride_=false;
                    owner_->openFile(path,textOverride,true);
                }
            }else if(x>width_-78){
                owner_->pendingClose_=false;owner_->pendingOpenPath_.clear();owner_->pendingProjectPath_.clear();owner_->pendingRelinkPath_.clear();owner_->pendingOpenTextOverride_=false;
                owner_->status_="Unsaved changes retained; action cancelled.";
                owner_->canvas_->invalidate_all();
            }
            return;
        }
        if(y>=height_-18&&(owner_->hasPendingWrite_||owner_->hasPendingCommand_||owner_->llmBusy_||!owner_->pendingTextOverridePath_.empty()||!owner_->pendingRelinkPath_.empty()||owner_->editorRecoveryConflict_||!owner_->projectTrusted_)){
            if(owner_->llmBusy_&&x>width_-240&&x<width_-160){
                owner_->llm_.cancel();
                owner_->status_="Cancelling model request and active sandbox command…";
                owner_->canvas_->invalidate_all();
            }else if(!owner_->hasPendingCommand_&&!owner_->hasPendingWrite_&&
                     !owner_->pendingTextOverridePath_.empty()&&x>width_-150&&x<width_-8){
                const std::string path=owner_->pendingTextOverridePath_;
                owner_->openFile(path,true);
            }else if(!owner_->pendingRelinkPath_.empty()&&!owner_->hasPendingCommand_&&!owner_->hasPendingWrite_&&!owner_->llmBusy_&&
                     owner_->pendingTextOverridePath_.empty()&&x>width_-150&&x<width_-8){
                directoryBrowserRelinkPath_=owner_->pendingRelinkPath_;
                browsePath_=owner_->files_.workspaceRoot();
                browseScroll_=0;
                refreshProjectDirectories();
                projectMenuOpen_=false;
                directoryBrowserOpen_=true;
                owner_->canvas_->invalidate_all();
            }else if(owner_->editorRecoveryConflict_&&!owner_->hasPendingCommand_&&!owner_->hasPendingWrite_&&!owner_->llmBusy_&&
                     owner_->pendingTextOverridePath_.empty()&&x>width_-150&&x<width_-8){
                std::string clearError;
                if(owner_->store_.clearEditorRecovery(&clearError)){
                    owner_->editorRecoveryPath_.clear();
                    owner_->editorRecoveryConflict_=false;
                    if(owner_->editor_.isDirty()&&!owner_->activeFile_.empty()){
                        owner_->editorRecoveryPending_=true;
                        owner_->editorRecoveryDeadlineMs_=(long long)anim::now_ms()+700;
                    }
                    owner_->status_="Stale editor recovery snapshot discarded.";
                }else owner_->status_="Could not discard recovery snapshot: "+clearError;
                owner_->canvas_->invalidate_all();
            }else if(!owner_->hasPendingCommand_&&!owner_->hasPendingWrite_&&!owner_->llmBusy_&&
                     owner_->pendingTextOverridePath_.empty()&&!owner_->editorRecoveryConflict_&&
                     !owner_->store_.activeProjectTrusted()&&x>width_-150&&x<width_-8){
                std::string trustError;
                if(owner_->store_.setActiveProjectTrusted(true,&trustError)){
                    owner_->projectTrusted_=true;
                    owner_->status_="Project trusted. File and command tools are now enabled.";
                }else owner_->status_="Could not trust project: "+trustError;
                owner_->canvas_->invalidate_all();
            }else if(x>width_-150&&x<width_-80){
                if(owner_->hasPendingCommand_)owner_->approveCommand(true);
                else if(owner_->hasPendingWrite_)owner_->approveWrite(true);
            }else if(x>width_-78){
                if(owner_->hasPendingCommand_)owner_->approveCommand(false);
                else if(owner_->hasPendingWrite_)owner_->approveWrite(false);
            }
            return;
        }
        if (directoryBrowserOpen_ && y >= 38) {
            const int bx = 88, by = 38, bw = std::min(560, width_ - 36);
            const int bh = std::min(560, height_ - 70);
            const int listY = by + 76, footerY = by + bh - 46, rowH = 28;
            if (x >= bx && x < bx + bw && y >= by + 7 && y < by + 31) {
                if (x >= bx + bw - 96) {
                    const auto parent = browsePath_.parent_path();
                    if (!parent.empty() && parent != browsePath_) {
                        browsePath_ = parent;
                        browseScroll_ = 0;
                        refreshProjectDirectories();
                    }
                } else if (x >= bx + bw - 180) {
                    const char* home = std::getenv("HOME");
                    if (home && *home) {
                        browsePath_ = home;
                        browseScroll_ = 0;
                        refreshProjectDirectories();
                    }
                }
                owner_->canvas_->invalidate_all();
                return;
            }
            if (x >= bx + 10 && x < bx + bw - 10 && y >= listY && y < footerY) {
                const int row = (y - listY) / rowH;
                const int index = browseScroll_ + row;
                if (index >= 0 && index < (int)browseDirectories_.size()) {
                    browsePath_ = browseDirectories_[(std::size_t)index];
                    browseScroll_ = 0;
                    refreshProjectDirectories();
                }
                owner_->canvas_->invalidate_all();
                return;
            }
            if (y >= by + bh - 36 && y <= by + bh - 10) {
                if (x >= bx + 10 && x < bx + 10 + (bw - 30) / 2) {
                    const std::string path = browsePath_.string();
                    if (!directoryBrowserRelinkPath_.empty()) {
                        const std::string oldRoot = directoryBrowserRelinkPath_;
                        owner_->relinkProject(oldRoot, path);
                        if (owner_->pendingProjectPath_.empty() && owner_->pendingRelinkPath_.empty()) {
                            directoryBrowserRelinkPath_.clear();
                            directoryBrowserOpen_ = false;
                        } else if (!owner_->pendingProjectPath_.empty()) {
                            directoryBrowserRelinkPath_.clear();
                            directoryBrowserOpen_ = false;
                        }
                    } else {
                        directoryBrowserOpen_ = false;
                        owner_->switchProject(path);
                    }
                } else if (x >= bx + 20 + (bw - 30) / 2 && x < bx + bw - 10) {
                    directoryBrowserOpen_ = false;
                    directoryBrowserRelinkPath_.clear();
                    projectMenuOpen_ = true;
                }
                owner_->canvas_->invalidate_all();
                return;
            }
            if (x >= bx && x < bx + bw && y >= by && y < by + bh) return;
            directoryBrowserOpen_ = false;
            projectPathInput_.set_focused(false);
        }
        if (projectMenuOpen_ && y >= 38) {
            const int menuX = 88, menuY = 38, menuW = 420, titleH = 68, rowH = 43;
            const int maxRows = std::max(1, (height_ - 220) / rowH);
            const int rows = std::min<int>((int)projectMenuItems_.size(), maxRows);
            const int footerY = menuY + titleH + rows * rowH + 4;
            if (x >= menuX + menuW - 96 && x < menuX + menuW - 10 &&
                y >= menuY + 4 && y < menuY + 24 &&
                !owner_->llmBusy_ && !owner_->hasPendingCommand_ && !owner_->hasPendingWrite_) {
                std::string trustError;
                const bool nextTrust = !owner_->projectTrusted_;
                if (owner_->store_.setActiveProjectTrusted(nextTrust, &trustError)) {
                    owner_->projectTrusted_ = nextTrust;
                    owner_->status_ = nextTrust
                        ? "Project trusted. File and command tools are enabled."
                        : "Project trust revoked. File and command tools are disabled.";
                } else owner_->status_ = "Could not update project trust: " + trustError;
                owner_->canvas_->invalidate_all();
                return;
            }
            if (x >= menuX && x < menuX + menuW && y >= menuY + titleH &&
                y < menuY + titleH + rows * rowH) {
                const int index = (y - menuY - titleH) / rowH;
                if (index >= 0 && index < rows) {
                    const std::string path = projectMenuItems_[(std::size_t)index].second;
                    projectMenuOpen_ = false;
                    projectPathEntryOpen_ = false;
                    projectPathInput_.set_focused(false);
                    owner_->switchProject(path);
                    owner_->canvas_->invalidate_all();
                    return;
                }
            }
            if (x >= menuX && x < menuX + menuW && y >= footerY && y < footerY + 48) {
                if (!projectPathEntryOpen_ && x >= menuX + 20 + (menuW - 30) / 2) {
                    const std::string current = owner_->files_.workspaceRoot().string();
                    browsePath_ = current.empty() ? (std::getenv("HOME") ? std::getenv("HOME") : "/") : current;
                    browseScroll_ = 0;
                    refreshProjectDirectories();
                    projectMenuOpen_ = false;
                    projectPathEntryOpen_ = false;
                    directoryBrowserOpen_ = true;
                    projectPathInput_.set_focused(false);
                } else if (!projectPathEntryOpen_) {
                    projectPathEntryOpen_ = true;
                    projectPathInput_.set_focused(true);
                } else {
                    projectPathInput_.set_focused(true);
                }
                owner_->canvas_->invalidate_all();
                return;
            }
            projectMenuOpen_ = false;
            projectPathEntryOpen_ = false;
            projectPathInput_.set_focused(false);
        }
        const int topBar = 38;
        const int statusHeight = 18;
        int chatHeight = (chatUndocked_ ? 262 : 58) + statusHeight;
        int workBottom = height_ - chatHeight;
        if (chatFullscreen_) { clickFullscreenChat(x,y); return; }
        if (y < topBar) { clickGlobalBar(x,y); return; }
        if (chatUndocked_ && y >= workBottom) { clickChatBar(x,y,workBottom); return; }
        if (!chatUndocked_ && y >= workBottom) { clickChatBar(x,y,workBottom); return; }
        if (y>=leftPane_.outer.y && y<leftPane_.outer.y+26 && x>leftPane_.outer.x+leftPane_.outer.w-110){owner_->saveEditor();return;}
        if (draggingMainSplit_ || draggingTopSplit_ || draggingBottomSplit_ || draggingChat_) return;
        if (x >= splitX_ - 4 && x <= splitX_ + 4) { draggingMainSplit_ = true; return; }
        if (x >= topPane_.outer.x && x < topPane_.outer.x+8 && std::abs(y-(topPane_.outer.y+topPane_.outer.h))<5) { draggingTopSplit_=true; return; }
        if (x >= topPane_.outer.x && x < topPane_.outer.x+8 && std::abs(y-(middlePane_.outer.y+middlePane_.outer.h))<5) { draggingBottomSplit_=true; return; }
        if (topPane_.outer.contains(x,y)||middlePane_.outer.contains(x,y)||bottomPane_.outer.contains(x,y)) { clickRightPane(x,y); return; }
        if (leftPane_.body.contains(x,y)) { clickEditor(x,y); return; }
        if (searchVisible_ && findRect_.contains(x,y)) { searchInput_.set_focused(true); return; }
        if (gotoVisible_ && gotoRect_.contains(x,y)) { gotoVisible_=false; return; }
    }

    void pointerMove(int x, int y, bool down) {
        if (!owner_ || !down) return;
        if (draggingMainSplit_) { splitRatio_ = std::clamp((double)x/std::max(1,width_),0.45,0.85); owner_->canvas_->invalidate_all(); return; }
        if (draggingTopSplit_) {
            const int fullRightHeight = std::max(1, bottomPane_.outer.y + bottomPane_.outer.h - topPane_.outer.y);
            rightTopRatio_ = std::clamp((double)(y - topPane_.outer.y) / fullRightHeight, 0.20, 0.56);
            owner_->canvas_->invalidate_all();
            return;
        }
