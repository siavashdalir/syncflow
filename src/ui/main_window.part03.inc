        if(searchVisible_){Rect sr{r.x+8,r.y+8,260,30};c.fill_stroke_rounded_rect(sr.x,sr.y,sr.w,sr.h,5,t.surface_elevated,t.border,1);drawRaw(c,sr.x+8,sr.y+20,"Find: "+searchText_,11,t.text_primary);}
        if(gotoVisible_){Rect gr{r.x+8,r.y+44,200,30};c.fill_stroke_rounded_rect(gr.x,gr.y,gr.w,gr.h,5,t.surface_elevated,t.border,1);drawRaw(c,gr.x+8,gr.y+20,"Go to line: "+gotoText_,11,t.text_primary);}
    }

    void drawFiles(fw::Cairo& c,Rect r) {
        const auto& t=theme::active_tokens();
        drawRaw(c,r.x+8,r.y+17,std::to_string(owner_->attachedFiles_.size())+" attached files",10.5,t.accent);
        searchInput_.set_rect({r.x+7,r.y+25,r.w-14,30});searchInput_.draw(currentCr_);
        const auto files=filteredFiles();int y=r.y+67;const int rowH=22;
        for(std::size_t n=(std::size_t)std::max(0,fileScroll_);n<files.size()&&y+rowH<r.y+r.h;++n,y+=rowH){
            const auto& path=files[n];bool attached=std::find(owner_->attachedFiles_.begin(),owner_->attachedFiles_.end(),path)!=owner_->attachedFiles_.end();
            c.fill_rect(r.x+6,y,r.w-12,rowH,(n%2)?t.surface_base:t.surface_sunken);
            c.set_color(attached?t.accent:t.text_muted);c.show_text_raw(r.x+10,y+15,attached?"☑":"☐");
            c.set_color(t.text_primary);c.text_ellipsized_raw(r.x+32,y+2,r.w-115,rowH-3,path,10.5,t.text_primary);
            drawRaw(c,r.x+r.w-54,y+15,"View",9.5,t.accent,true);
        }
    }

    void drawHistory(fw::Cairo& c,Rect r) {
        const auto& t=theme::active_tokens();int y=r.y+20;drawRaw(c,r.x+8,y,"Groups and short task chats",10.5,t.text_muted);y+=12;
        int rowH=23;int logical=0;for(std::size_t gi=0;gi<owner_->groups_.size();++gi){const auto&g=owner_->groups_[gi];if(logical++<historyScroll_)continue;if(y+rowH>r.y+r.h)break;
            c.fill_rect(r.x+5,y,r.w-10,rowH,g.id==owner_->activeGroupId_?t.surface_selected:t.surface_elevated);c.set_color(t.text_primary);c.show_text_raw(r.x+12,y+16,(g.expanded?"▾ ":"▸ ")+g.name);y+=rowH;
            if(g.expanded){for(const auto&ch:g.chats){if(logical++<historyScroll_)continue;if(y+rowH>r.y+r.h)break;c.fill_rect(r.x+12,y,r.w-20,rowH,ch.id==owner_->activeChatId_?t.accent_subtle:t.surface_base);c.set_color(t.text_secondary);c.show_text_raw(r.x+23,y+16,ch.title);y+=rowH;}}
        }
        drawButton(c,{r.x+8,std::max(r.y+r.h-30,y+2),70,24},"+ Group",true);
        drawButton(c,{r.x+84,std::max(r.y+r.h-30,y+2),68,24},"+ Chat");
    }

    void drawMapper(fw::Cairo& c,Rect r) {
        const auto& t=theme::active_tokens();
        drawRaw(c,r.x+8,r.y+17,"Scope: "+std::string(owner_->mapperMode_==0?"Frontend":owner_->mapperMode_==1?"Backend":"Full stack")+"  [click to change]",10.5,t.accent);
        int y=r.y+39;int count=0;
        for(const auto&s:owner_->editor_.scanMap().symbols){if(count++>30||y+21>r.y+r.h)break;c.fill_stroke_rounded_rect(r.x+8,y,r.w-16,19,4,t.surface_elevated,t.border_subtle,1);drawRaw(c,r.x+14,y+14,s.kind+"  "+s.name,10.5,t.text_primary);y+=23;}
        if(count==0)drawRaw(c,r.x+8,y+12,"Open a source file to map its symbols.",10,t.text_muted);
    }

    void drawModules(fw::Cairo& c,Rect r) {
        const auto& t=theme::active_tokens();int y=r.y+18;
        for(const auto&m:moduleNames()){drawRaw(c,r.x+10,y,m,11,t.text_primary);y+=24;}
    }

    void drawFloatingChat(fw::Cairo& c,int top,int available) {
        const auto& t=theme::active_tokens();int w=std::min(760,width_-30);int x=floatX_<0?(width_-w)/2:std::clamp(floatX_,0,width_-w);int y=floatY_<0?top+4:std::clamp(floatY_,38,std::max(38,top+available-50));
        Rect box{x,y,w,46};c.fill_stroke_rounded_rect(box.x,box.y,box.w,box.h,8,t.surface_elevated,t.accent,1.4);
        chatInput_.set_rect({x+8,y+6,w-220,34});chatInput_.draw(currentCr_);
        drawButton(c,{x+w-204,y+7,60,32},"Send",true);drawButton(c,{x+w-138,y+7,72,32},"Full ▣");drawButton(c,{x+w-60,y+7,52,32},"Dock");
    }

    void drawUndockedChat(fw::Cairo& c,int top,int available) {
        const auto& t=theme::active_tokens();int y=top;c.fill_rect(0,y,width_,available,t.surface_base);c.fill_rect(0,y,width_,1,t.border);drawRaw(c,12,y+17,"Chat  /  "+owner_->modelAlias_+"  /  "+owner_->thinkLevel_,11,t.text_secondary);
        int bottom=y+available;int my=y+25;drawMessages(c,{12,my,width_-24,std::max(10,available-83)},false);
        chatInput_.set_rect({12,bottom-47,width_-225,36});chatInput_.draw(currentCr_);drawButton(c,{width_-204,bottom-47,70,36},"Send",true);drawButton(c,{width_-126,bottom-47,56,36},"Pop");
    }

    void drawFullscreenChat(fw::Cairo& c) {
        const auto& t=theme::active_tokens();c.fill_rect(0,0,width_,height_,t.surface_base);drawRaw(c,18,26,"SyncFlow Chat — "+owner_->modelAlias_+" / "+owner_->thinkLevel_,14,t.text_primary,true);drawButton(c,{width_-105,7,86,26},"Close");drawMessages(c,{20,44,width_-40,height_-110},true);chatInput_.set_rect({20,height_-54,width_-125,38});chatInput_.draw(currentCr_);drawButton(c,{width_-95,height_-54,75,38},"Send",true);
    }

    void drawMessages(fw::Cairo& c,Rect r,bool full) {
        const auto& t=theme::active_tokens();Chat* chat=activeChat();if(!chat||chat->messages.empty()){drawRaw(c,r.x+8,r.y+20,"No messages yet. Attach project files and send a request.",11,t.text_muted);return;}
        int lineY=r.y+15;for(const auto&m:chat->messages){Color edge=m.role=="user"?t.accent:t.success;c.fill_rect(r.x,lineY-11,3,full?52:38,edge);drawRaw(c,r.x+11,lineY,m.role=="user"?"You":"AI",10.5,edge,true);std::string text=m.text;size_t pos=0;int lines=0;while(pos<text.size()&&lines<(full?5:2)){size_t e=text.find('\n',pos);if(e==std::string::npos)e=text.size();std::string l=text.substr(pos,e-pos);c.text_ellipsized_raw(r.x+44,lineY-1,r.w-52,18,l,10.5,t.text_primary);lineY+=17;pos=e+1;++lines;}if(!m.changedFiles.empty())c.text_ellipsized_raw(r.x+44,lineY,r.w-52,16,"Changed: "+m.changedFiles.front(),9.5,t.success);lineY+=full?18:5;if(lineY>r.y+r.h-20)break;}
    }
    void drawCommandApproval(fw::Cairo& c){
        const auto& t=theme::active_tokens();
        const int w=std::min(width_-40,760), x=(width_-w)/2, y=48, h=std::min(270,std::max(170,height_-80));
        c.fill_stroke_rounded_rect(x,y,w,h,8,t.surface_elevated,t.accent,1.5);
        drawRaw(c,x+14,y+23,"COMMAND APPROVAL REQUIRED",12,t.accent,true);
        const auto& risk=owner_->pendingCommandClassification_;
        std::string riskLine="Risk: "+risk.riskLevel;
        if(risk.destructive)riskLine+=" | destructive";
        if(risk.networkCapable)riskLine+=" | network-capable";
        if(risk.credentialSensitive)riskLine+=" | credential-sensitive";
        if(risk.longRunning)riskLine+=" | long-running";
        c.text_ellipsized_raw(x+14,y+40,w-28,16,riskLine,9.5,t.accent);
        int line=y+60;
        c.text_ellipsized_raw(x+14,line-12,w-28,16,"Executable: "+owner_->pendingCommandProgram_,10.0,t.text_primary);
        line+=18;
        if(!risk.reasons.empty()){
            c.text_ellipsized_raw(x+14,line-12,w-28,16,"Why: "+risk.reasons.front(),9.0,t.text_secondary);
            line+=16;
        }
        drawRaw(c,x+14,line,"Arguments:",9.5,t.text_secondary,true);line+=16;
        for(std::size_t i=0;i<owner_->pendingCommandArgs_.size()&&line<y+h-76;++i,line+=15){
            c.text_ellipsized_raw(x+22,line-12,w-44,14,"["+std::to_string(i)+"] "+owner_->pendingCommandArgs_[i],9.0,t.text_primary);
        }
        line+=2;
        c.text_ellipsized_raw(x+14,line-12,w-28,14,"Working directory: "+owner_->files_.workspaceRoot().string(),8.8,t.text_secondary);
        line+=15;
        const std::string backend=owner_->sandbox_.backendName();
        c.text_ellipsized_raw(x+14,line-12,w-28,14,backend=="bubblewrap"?"Policy: private namespaces; network disabled; project writable at /workspace; system directories read-only.":"Policy: preconfigured Incus instance; verify instance profile, mounts and network policy.",8.5,t.text_secondary);
        drawRaw(c,x+14,y+h-14,"Use Allow / Deny in the bottom status bar. No command runs before Allow.",9.0,t.accent,true);
    }
    void refreshProjectDirectories() {
        browseDirectories_.clear();
        browseError_.clear();
        browseTruncated_ = false;
        std::error_code ec;
        browsePath_ = fs::canonical(browsePath_, ec);
        if (ec || browsePath_.empty() || !fs::is_directory(browsePath_, ec) || ec) {
            browseError_ = "Cannot open directory: " + (ec ? ec.message() : browsePath_.string());
            return;
        }
        fs::directory_iterator it(browsePath_, fs::directory_options::skip_permission_denied, ec), end;
        if (ec) {
            browseError_ = "Cannot list directory: " + ec.message();
            return;
        }
        for (; it != end && browseDirectories_.size() < 2048; it.increment(ec)) {
            if (ec) { browseError_ = "Directory listing stopped: " + ec.message(); break; }
            std::error_code entryError;
            const auto status = it->symlink_status(entryError);
            if (entryError || fs::is_symlink(status) || !fs::is_directory(status)) continue;
            browseDirectories_.push_back(it->path());
        }
        browseTruncated_ = it != end;
        std::sort(browseDirectories_.begin(), browseDirectories_.end(),
            [](const fs::path& a, const fs::path& b) {
                std::string left = a.filename().string(), right = b.filename().string();
                std::transform(left.begin(), left.end(), left.begin(), [](unsigned char ch){ return (char)std::tolower(ch); });
                std::transform(right.begin(), right.end(), right.begin(), [](unsigned char ch){ return (char)std::tolower(ch); });
                return left < right;
            });
        browseScroll_ = std::min(browseScroll_, std::max(0, (int)browseDirectories_.size() - 1));
    }

    void drawDirectoryBrowser(fw::Cairo& c) {
        if (!directoryBrowserOpen_) return;
        const auto& t = theme::active_tokens();
        const int x = 88, y = 38, w = std::min(560, width_ - 36);
        const int h = std::min(560, height_ - 70);
        const int rowH = 28, listY = y + 76, footerY = y + h - 46;
        const int visibleRows = std::max(1, (footerY - listY - 6) / rowH);
        c.fill_stroke_rounded_rect(x, y, w, h, 8, t.surface_elevated, t.border, 1.3);
        drawRaw(c, x + 12, y + 20, "Open project folder", 11, t.text_primary, true);
        drawButton(c, {x + w - 176, y + 7, 76, 24}, "Home");
        drawButton(c, {x + w - 92, y + 7, 80, 24}, "Up");
        c.text_ellipsized_raw(x + 12, y + 39, w - 24, 18, browsePath_.string(),
                              9.0, t.text_secondary);
        c.fill_rect(x + 7, listY - 4, w - 14, footerY - listY, t.surface_base);
        const int count = (int)browseDirectories_.size();
        for (int row = 0; row < visibleRows && browseScroll_ + row < count; ++row) {
            const auto& directory = browseDirectories_[(std::size_t)(browseScroll_ + row)];
            const int ry = listY + row * rowH;
            c.text_ellipsized_raw(x + 18, ry + 4, w - 36, 18, directory.filename().string(),
                                  9.5, t.text_primary);
        }
        if (count == 0 && browseError_.empty())
            drawRaw(c, x + 18, listY + 18, "No subfolders", 9.0, t.text_muted);
        if (!browseError_.empty())
            c.text_ellipsized_raw(x + 18, footerY - 18, w - 36, 16, browseError_, 8.5, t.text_muted);
        else if (browseTruncated_)
            drawRaw(c, x + 18, footerY - 18, "Showing first 2,048 folders; use Enter path for others", 8.0, t.text_muted);
        else if (count > visibleRows)
            drawRaw(c, x + 18, footerY - 18,
                    "Scroll to view " + std::to_string(count) + " folders", 8.0, t.text_muted);
        drawButton(c, {x + 10, y + h - 36, (w - 30) / 2, 26}, directoryBrowserRelinkPath_.empty() ? "Open this folder" : "Relink here", true);
        drawButton(c, {x + 20 + (w - 30) / 2, y + h - 36, (w - 30) / 2, 26}, "Cancel");
    }

    void drawWriteProposalReview(fw::Cairo& c) {
        if (!owner_->hasPendingWrite_ || owner_->pendingWriteQueue_.empty()) return;
        const auto& t = theme::active_tokens();
        const int w = std::min(520, width_ - 36);
        const int x = width_ - w - 18;
        const int y = 52, h = 154;
        c.fill_stroke_rounded_rect(x, y, w, h, 7, t.surface_elevated, t.border, 1.2);
        const std::string heading = "Write proposal " +
            std::to_string(owner_->pendingWriteQueue_.size()) + " waiting";
        drawRaw(c, x + 12, y + 19, heading, 10.5, t.text_primary, true);
        c.text_ellipsized_raw(x + 12, y + 39, w - 24, 16, owner_->pendingPath_,
                              9.5, t.text_secondary, true);
        c.text_ellipsized_raw(x + 12, y + 58, w - 24, 16, "Reason: " + owner_->pendingReason_,
                              9.0, t.text_secondary);
        auto oneLine = [](std::string value) {
            std::replace(value.begin(), value.end(), '\n', ' ');
            std::replace(value.begin(), value.end(), '\r', ' ');
            std::replace(value.begin(), value.end(), '\t', ' ');
            return value;
        };
        const std::string before = owner_->pendingBaseExisted_
            ? oneLine(owner_->pendingOldContent_) : "(new file)";
        const std::string after = oneLine(owner_->pendingContent_);
        c.text_ellipsized_raw(x + 12, y + 83, w - 24, 16, "Before: " + before,
                              8.7, t.text_muted);
        c.text_ellipsized_raw(x + 12, y + 102, w - 24, 16, "Proposed: " + after,
                              8.7, t.text_primary);
        drawRaw(c, x + 12, y + 133, "Approve or Reject using the bottom status controls.",
                8.5, t.text_muted);
    }

    void drawProjectMenu(fw::Cairo& c) {
        if (!projectMenuOpen_) return;
        const auto& t = theme::active_tokens();
        const int x = 88, y = 38, w = 420, titleH = 68, rowH = 43;
        const int maxRows = std::max(1, (height_ - 220) / rowH);
        const int rows = std::min<int>((int)projectMenuItems_.size(), maxRows);
        const int footerH = projectPathEntryOpen_ ? 46 : 36;
        const int h = titleH + rows * rowH + footerH + 8;
        c.fill_stroke_rounded_rect(x, y, w, h, 7, t.surface_elevated, t.border, 1.2);
        drawRaw(c, x + 12, y + 18, "Recent projects", 11, t.text_primary, true);
        if (!owner_->llmBusy_ && !owner_->hasPendingCommand_ && !owner_->hasPendingWrite_)
            drawButton(c, {x + w - 96, y + 4, 86, 20}, owner_->projectTrusted_ ? "Revoke trust" : "Trust project", !owner_->projectTrusted_);
        const std::string root = owner_->files_.workspaceRoot().string();
        c.text_ellipsized_raw(x + 12, y + 39, w - 24, 16, root, 8.5, t.text_secondary);
        std::size_t chatCount = 0;
        for (const auto& group : owner_->groups_) chatCount += group.chats.size();
        const std::string overview = "Chats: " + std::to_string(chatCount) +
            "  |  Entries: " + std::to_string(owner_->fileList_.size()) +
            (owner_->fileListTruncated_ ? "+" : "") +
            "  |  Tools: " + (owner_->projectTrusted_ ? "enabled" : "disabled") +
            "  |  Model: " + owner_->modelAlias_ + "/" + owner_->thinkLevel_;
        c.text_ellipsized_raw(x + 12, y + 55, w - 24, 14, overview, 8.2, t.text_muted);
        for (int i = 0; i < rows; ++i) {
            const auto& project = projectMenuItems_[(std::size_t)i];
            const int ry = y + titleH + i * rowH;
            if (project.second == owner_->files_.workspaceRoot().string())
                c.fill_rect(x + 5, ry, w - 10, rowH, t.surface_selected);
            const std::string name = fs::path(project.second).filename().string();
            c.text_ellipsized_raw(x + 12, ry + 3, w - 24, 16, name.empty() ? project.first : name,
                                  10.5, t.text_primary, true);
            c.text_ellipsized_raw(x + 12, ry + 20, w - 24, 16, project.second,
                                  8.5, t.text_secondary);
        }
        if (projectMenuItems_.empty())
            drawRaw(c, x + 12, y + titleH + 18, "No registered projects", 9.5, t.text_muted);
        const int footerY = y + titleH + rows * rowH + 4;
        if (projectPathEntryOpen_) {
            projectPathInput_.set_rect({x + 10, footerY, w - 20, 32});
            projectPathInput_.draw(currentCr_);
            drawRaw(c, x + 12, footerY + 43, "Enter a directory path and press Enter", 8.5, t.text_muted);
        } else {
            drawButton(c, {x + 10, footerY, (w - 30) / 2, 27}, "Enter path…", true);
            drawButton(c, {x + 20 + (w - 30) / 2, footerY, (w - 30) / 2, 27}, "Browse folders…");
        }
    }

    void drawStatus(fw::Cairo& c,int y){const auto&t=theme::active_tokens();c.fill_rect(0,y,width_,18,t.surface_taskbar);drawRaw(c,8,y+13,owner_->status_,9.5,t.text_muted);if(owner_->editorConflict_){drawButton(c,{width_-220,y-2,60,18},"Reload");drawButton(c,{width_-150,y-2,70,18},"Overwrite",true);drawButton(c,{width_-74,y-2,66,18},"Later");}else if(owner_->pendingClose_||!owner_->pendingOpenPath_.empty()||!owner_->pendingProjectPath_.empty()){drawButton(c,{width_-220,y-2,60,18},"Save",true);drawButton(c,{width_-150,y-2,70,18},"Discard");drawButton(c,{width_-74,y-2,66,18},"Cancel");}else{if(owner_->llmBusy_)drawButton(c,{width_-238,y-2,76,18},"Cancel");if(owner_->hasPendingCommand_){drawButton(c,{width_-150,y-2,70,18},"Allow",true);drawButton(c,{width_-74,y-2,66,18},"Deny");}else if(owner_->hasPendingWrite_){drawButton(c,{width_-150,y-2,70,18},"Approve",true);drawButton(c,{width_-74,y-2,66,18},"Reject");}else if(!owner_->pendingTextOverridePath_.empty()){drawButton(c,{width_-150,y-2,142,18},"Open as text",true);}else if(!owner_->pendingRelinkPath_.empty()){drawButton(c,{width_-150,y-2,142,18},"Relink project",true);}else if(owner_->editorRecoveryConflict_){drawButton(c,{width_-150,y-2,142,18},"Discard recovery");}else if(!owner_->projectTrusted_){drawButton(c,{width_-150,y-2,142,18},"Trust project",true);}}}

    void clickGlobalBar(int x,int y){(void)y;if(projectMenuOpen_&&!(x>=90&&x<width_-430)){projectMenuOpen_=false;projectPathEntryOpen_=false;projectPathInput_.set_focused(false);}if(x>width_-420&&x<width_-305){static const std::array<const char*,4> a{"hydrogen","carbon","neon","argon"};auto i=std::find_if(a.begin(),a.end(),[&](const char*p){return owner_->modelAlias_==p;});owner_->modelAlias_=a[(i==a.end()?0:(std::distance(a.begin(),i)+1)%4)];owner_->saveProjectSettings();}else if(x>width_-305&&x<width_-195){static const std::array<const char*,4>a{"low","medium","high","ultra"};auto i=std::find_if(a.begin(),a.end(),[&](const char*p){return owner_->thinkLevel_==p;});owner_->thinkLevel_=a[(i==a.end()?0:(std::distance(a.begin(),i)+1)%4)];owner_->saveProjectSettings();}else if(x>width_-190&&x<width_-100){owner_->status_=owner_->sandbox_.isAvailable()?"Sandbox ready: "+owner_->sandbox_.backendName():"Sandbox unavailable: install bubblewrap or configure Incus";}else if(x>=90&&x<width_-430){
        projectMenuOpen_ = !projectMenuOpen_;
        directoryBrowserOpen_ = false;
        if (!projectMenuOpen_) {
            projectPathEntryOpen_ = false;
            projectPathInput_.set_focused(false);
        } else {
            std::string error;
            projectMenuItems_ = owner_->store_.listProjects(&error);
            if (!error.empty()) {
                projectMenuOpen_ = false;
                owner_->status_ = "Cannot list recent projects: " + error;
            }
        }
    }else{moduleManager_=!moduleManager_;}owner_->canvas_->invalidate_all();}

    void clickRightPane(int x,int y){auto* pane=y<topPane_.outer.y+topPane_.outer.h?&topPane_:(y<middlePane_.outer.y+middlePane_.outer.h?&middlePane_:&bottomPane_);if(y<pane->outer.y+26&&x>pane->outer.x+pane->outer.w-75){cycleModule(pane);owner_->canvas_->invalidate_all();return;}if(pane==&topPane_){const int yy=y-pane->body.y;if(yy<60){searchInput_.set_focused(true);return;}auto files=filteredFiles();int row=(yy-67)/22+fileScroll_;if(row>=0&&row<(int)files.size()){std::string p=files[(size_t)row];if(x>pane->body.x+pane->body.w-72)owner_->openFile(p);else toggleAttached(p);}}
        else if(pane==&middlePane_){int yy=y-pane->body.y;int row=std::max(0,(yy-20)/23);int idx=0;for(auto&g:owner_->groups_){if(idx++==row){g.expanded=!g.expanded;std::string e;owner_->store_.saveGroup(g,&e);owner_->canvas_->invalidate_all();return;}if(g.expanded){for(auto&ch:g.chats){if(idx++==row){owner_->selectChat(g.id,ch.id);return;}}}}if(y>pane->body.y+pane->body.h-34&&x<pane->body.x+80)owner_->createGroup();else if(y>pane->body.y+pane->body.h-34)owner_->createChat(owner_->activeGroupId_);}
        else {if(x>pane->body.x+pane->body.w-100)owner_->mapperMode_=(owner_->mapperMode_+1)%3;else{auto& symbols=owner_->editor_.scanMap().symbols;int row=(y-pane->body.y-39)/23;if(row>=0&&row<(int)symbols.size()&&!symbols[(size_t)row].file.empty())owner_->openFile(symbols[(size_t)row].file);}}
    }

    void cycleModule(PaneRect* p){static const std::array<std::string,5> modules{"fileSelector","chatHistory","codeMapper","moduleManager","codeEditor"};auto i=std::find(modules.begin(),modules.end(),p->module);const std::string next=modules[(i==modules.end()?0:(std::distance(modules.begin(),i)+1)%modules.size())];if(p==&topPane_)moduleTop_=next;else if(p==&middlePane_)moduleMiddle_=next;else if(p==&bottomPane_)moduleBottom_=next;p->module=next;}
    std::vector<std::string> moduleNames()const{return{"Code Editor","Files / Context","Chat History","Code Mapper","Module Manager"};}
    std::vector<std::string> filteredFiles()const{std::vector<std::string> all=owner_->fileList_;if(filter_.empty())return all;std::vector<std::string> out;for(const auto&p:all)if(p.find(filter_)!=std::string::npos)out.push_back(p);return out;}
    void toggleAttached(const std::string&p){auto i=std::find(owner_->attachedFiles_.begin(),owner_->attachedFiles_.end(),p);if(i==owner_->attachedFiles_.end())owner_->attachedFiles_.push_back(p);else owner_->attachedFiles_.erase(i);if(auto*c=activeChat()){c->attachedFiles=owner_->attachedFiles_;std::string e;owner_->store_.saveChat(*c,&e);}owner_->canvas_->invalidate_all();}

    void clickEditor(int x,int y){const Rect r=leftPane_.body;if(y<r.y+28&&x>r.x+r.w-110){owner_->saveEditor();return;}if(y<r.y)return;if(x<r.x+56){int line=owner_->editorScrollLine_+(y-r.y)/22;for(size_t i=0;i<owner_->editor_.scanMap().folds.size();++i)if(owner_->editor_.scanMap().folds[i].startLine==line){owner_->editor_.toggleFold(i);owner_->canvas_->invalidate_all();return;}}selectingEditor_=true;setEditorCaretFromPoint(x,y,false);}
    void setEditorCaretFromPoint(int x,int y,bool extend){const Rect r=leftPane_.body;const auto& scan=owner_->editor_.scanMap();int row=owner_->editorScrollLine_+(y-r.y)/22;auto visible=owner_->editor_.visibleLines();if(visible.empty())return;row=std::clamp(row,0,(int)visible.size()-1);int line=visible[(size_t)row];std::size_t a=lineOffset(scan,line),b=owner_->editor_.text().find('\n',a);if(b==std::string::npos)b=owner_->editor_.text().size();std::string str=owner_->editor_.text().substr(a,b-a);double target=std::max(0,x-r.x-64);std::size_t col=0;for(std::size_t i=0;i<str.size();){std::size_t next=nextUtf8(str,i);double w=measureText(str.substr(0,next));if(w>=target){col=i;break;}col=next;i=next;}owner_->editor_.setCaret(std::min(a+col,b),extend);}
    double measureText(const std::string&s){if(!currentCr_)return s.size()*7.2;fw::Cairo c(currentCr_);return c.measure_text_raw(s,12,false,"monospace").width;}
    static std::size_t previousUtf8(const std::string&s,std::size_t p){if(p==0)return 0;--p;while(p>0&&((unsigned char)s[p]&0xC0)==0x80)--p;return p;}
    static std::size_t nextUtf8(const std::string&s,std::size_t p){if(p>=s.size())return s.size();++p;while(p<s.size()&&((unsigned char)s[p]&0xC0)==0x80)++p;return p;}

    void clickChatBar(int x,int y,int top){
        if(chatUndocked_){
            if(y>height_-70&&x>width_-126&&x<width_-70){chatUndocked_=false;floatY_=-1;}
            else if(y>height_-70&&x>width_-204&&x<width_-134){owner_->sendPrompt();}
            return;
        }
        int w=std::min(820,width_-30);int left=floatX_<0?(width_-w)/2:floatX_;int barTop=floatY_<0?top+4:floatY_;
        if(x>=left+w-320&&x<left+w-262){owner_->sendPrompt();}
        else if(x>=left+w-256&&x<left+w-190){chatFullscreen_=true;chatInput_.set_focused(false);}
        else if(x>=left+w-184&&x<left+w-124){chatUndocked_=true;}
        else if(x>=left+w-104&&x<left+w-79&&y>=barTop&&y<barTop+22){floatY_=38;}
        else if(x>=left+w-104&&x<left+w-79&&y>=barTop+22&&y<barTop+46){floatY_=std::max(38,top+std::max(0,height_-18-top-58));}
        else if(x<left+18){draggingChat_=true;dragOffsetX_=x-left;dragOffsetY_=y-barTop;}
    }
    void clickFullscreenChat(int x,int y){if(y<38&&x>width_-115){chatFullscreen_=false;chatInput_.set_focused(false);owner_->canvas_->invalidate_all();}else if(y>height_-58&&x>width_-115){owner_->sendPrompt();}}

    MainWindow* owner_;
    cairo_t* currentCr_ = nullptr;
    fw::InputBox chatInput_,searchInput_,projectPathInput_;
    int width_=1500,height_=900;
    double splitRatio_=0.70,rightTopRatio_=0.34,rightBottomRatio_=0.52;
    int splitX_=1050,editorPageRows_=30;
    PaneRect leftPane_{},rightPanel_{},topPane_{},middlePane_{},bottomPane_{};
    Rect findRect_{},gotoRect_{};
    std::string filter_,searchText_,gotoText_;
    std::string moduleTop_="fileSelector",moduleMiddle_="chatHistory",moduleBottom_="codeMapper";
    int fileScroll_=0,historyScroll_=0;
    int floatX_=-1,floatY_=-1,dragOffsetX_=0,dragOffsetY_=0;
    bool projectMenuOpen_ = false, projectPathEntryOpen_ = false, directoryBrowserOpen_ = false;
    std::vector<std::pair<std::string,std::string>> projectMenuItems_;
    fs::path browsePath_;
    std::vector<fs::path> browseDirectories_;
    std::string browseError_, directoryBrowserRelinkPath_;
    int browseScroll_ = 0;
    bool browseTruncated_ = false;
