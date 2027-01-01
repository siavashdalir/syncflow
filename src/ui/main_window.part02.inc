        if (draggingBottomSplit_) { rightBottomRatio_ = std::clamp((double)(y - middlePane_.outer.y)/std::max(1,middlePane_.outer.h + bottomPane_.outer.h),0.25,0.80); owner_->canvas_->invalidate_all(); return; }
        if (draggingChat_) { floatX_ = std::clamp(x - dragOffsetX_, 0, width_ - 360); floatY_ = std::clamp(y - dragOffsetY_, 38, height_ - 75); owner_->canvas_->invalidate_all(); return; }
        if (selectingEditor_) { setEditorCaretFromPoint(x,y,true); owner_->canvas_->invalidate_all(); }
    }

    void pointerUp(int x, int y) {
        (void)x; (void)y;
        draggingMainSplit_=draggingTopSplit_=draggingBottomSplit_=draggingChat_=selectingEditor_=false;
        if (owner_ && owner_->canvas_) owner_->canvas_->invalidate_all();
    }

private:
    Chat* activeChat() {
        for (auto& g : owner_->groups_) for (auto& c : g.chats) if (c.id == owner_->activeChatId_) return &c;
        return nullptr;
    }
    void drawButton(fw::Cairo& c, Rect r, const std::string& label, bool primary=false) {
        const auto& t=theme::active_tokens();
        c.fill_stroke_rounded_rect(r.x,r.y,r.w,r.h,5,primary?t.accent:t.surface_hover,t.border,1);
        c.text_centered_raw(r,label,11,primary?t.on_accent:t.text_primary,primary);
    }
    void drawRaw(fw::Cairo& c,double x,double y,const std::string& text,double size,const Color& color,bool bold=false) {
        cairo_select_font_face(currentCr_,"Sans",CAIRO_FONT_SLANT_NORMAL,bold?CAIRO_FONT_WEIGHT_BOLD:CAIRO_FONT_WEIGHT_NORMAL);
        cairo_set_font_size(currentCr_,size);c.set_color(color);c.show_text_raw(x,y,text);
    }
    void drawPaneHeader(fw::Cairo& c, const PaneRect& p, const std::string& title) {
        const auto& t=theme::active_tokens();
        c.fill_rect(p.outer.x,p.outer.y,p.outer.w,26,t.surface_elevated);
        c.fill_rect(p.outer.x,p.outer.y+25,p.outer.w,1,t.border);
        c.text_ellipsized_raw(p.outer.x+9,p.outer.y+3,p.outer.w-90,20,title,11.5,t.text_primary,true);
        drawButton(c,{p.outer.x+p.outer.w-64,p.outer.y+3,56,20},"Module ▾");
    }

    void drawGlobalBar(fw::Cairo& c, int topBar) {
        const auto& t=theme::active_tokens();
        c.fill_rect(0,0,width_,topBar,t.surface_taskbar);
        c.fill_rect(0,topBar-1,width_,1,t.border);
        drawRaw(c,14,24,"SyncFlow",14,t.accent,true);
        const bool trustedProject = owner_->store_.activeProjectTrusted();
        const std::string projectName = owner_->files_.workspaceRoot().filename().string();
        drawRaw(c,104,23,"Project: "+(projectName.empty()?std::string("Workspace"):projectName)+(trustedProject?"":"  [UNTRUSTED]")+"  ▾",11.5,trustedProject?t.text_secondary:t.warning);
        drawButton(c,{width_-420,7,110,24},owner_->modelAlias_);
        drawButton(c,{width_-302,7,100,24},"Think: "+owner_->thinkLevel_);
        drawButton(c,{width_-190,7,86,24},"Sandbox");
        drawButton(c,{width_-96,7,82,24},"Modules");
    }

    void drawWorkspace(fw::Cairo& c,int top,int h) {
        const auto& t=theme::active_tokens();
        splitX_=(int)(width_*splitRatio_);
        const int splitter=5;
        const int rightX=splitX_+splitter;
        const int rightW=std::max(180,width_-rightX);
        leftPane_={{0,top,splitX_,h},{0,top+27,splitX_,h-27},"codeEditor"};
        c.fill_rect(leftPane_.outer.x,leftPane_.outer.y,leftPane_.outer.w,leftPane_.outer.h,t.surface_base);
        c.fill_rect(splitX_,top,splitter,h,t.border);
        drawPaneHeader(c,leftPane_,"Code Editor"+(owner_->activeFile_.empty()?std::string():" — "+owner_->activeFile_));
        drawEditor(c,leftPane_.body);

        const int innerH=std::max(100,h);
        int topH=(int)(innerH*rightTopRatio_);
        int midH=(int)(innerH*(1.0-rightTopRatio_)*rightBottomRatio_);
        int gutter=4;
        topPane_={{rightX,top,rightW,topH},{rightX,top+26,rightW,topH-26},moduleTop_};
        middlePane_={{rightX,top+topH+gutter,rightW,midH},{rightX,top+topH+gutter+26,rightW,midH-26},moduleMiddle_};
        bottomPane_={{rightX,top+topH+gutter+midH+gutter,rightW,std::max(60,innerH-topH-midH-2*gutter)},{rightX,top+topH+2*gutter+midH+26,rightW,std::max(34,innerH-topH-midH-2*gutter-26)},moduleBottom_};
        rightPanel_=topPane_;
        drawPane(c,topPane_); drawPane(c,middlePane_); drawPane(c,bottomPane_);
        c.fill_rect(rightX,top+topH,rightW,gutter,t.border);
        c.fill_rect(rightX,top+topH+gutter+midH,rightW,gutter,t.border);
    }

    void drawPane(fw::Cairo& c,const PaneRect& p) {
        const auto& t=theme::active_tokens();
        c.fill_rect(p.outer.x,p.outer.y,p.outer.w,p.outer.h,t.surface_base);
        drawPaneHeader(c,p,p.module=="fileSelector"?"Files / Context":p.module=="chatHistory"?"Chat History":p.module=="codeMapper"?"Code Mapper":"Module Manager");
        if(p.module=="fileSelector")drawFiles(c,p.body);
        else if(p.module=="chatHistory")drawHistory(c,p.body);
        else if(p.module=="codeMapper")drawMapper(c,p.body);
        else drawModules(c,p.body);
    }

    void drawEditor(fw::Cairo& c,Rect r) {
        const auto& t=theme::active_tokens();
        c.fill_rect(r.x,r.y,r.w,r.h,Color::hex(0x1A1A1A));
        if(owner_->activeFile_.empty()){c.text_centered_raw(r,"Select a file from the Files panel to open it here.",14,t.text_muted);return;}
        const std::string& text=owner_->editor_.text();const auto& scan=owner_->editor_.scanMap();
        cairo_select_font_face(currentCr_,"monospace",CAIRO_FONT_SLANT_NORMAL,CAIRO_FONT_WEIGHT_NORMAL);cairo_set_font_size(currentCr_,12);
        const int lineHeight=22, gutterW=56;
        c.fill_rect(r.x,r.y,gutterW,r.h,Color::hex(0x050505));
        int rows=std::max(1,r.h/lineHeight);editorPageRows_=rows;
        auto visible=owner_->editor_.visibleLines();
        std::size_t startRow=std::min<std::size_t>((std::size_t)owner_->editorScrollLine_,visible.size());
        std::size_t endRow=std::min(visible.size(),startRow+(std::size_t)rows+2);
        auto [selA,selB]=owner_->editor_.selection();
        int caretLine=lineForOffset(scan,owner_->editor_.caret());
        for(std::size_t row=startRow;row<endRow;++row){
            int line=visible[row];int y=r.y+(int)(row-startRow)*lineHeight;
            std::size_t a=lineOffset(scan,line),b=text.find('\n',a);if(b==std::string::npos)b=text.size();
            c.set_color(t.text_muted);c.show_text_raw(r.x+8,y+15,std::to_string(line));
            if(line==caretLine)c.fill_rect(r.x+gutterW,y,r.w-gutterW,lineHeight,t.surface_selected);
            for(std::size_t fi=0;fi<scan.folds.size();++fi){const auto&f=scan.folds[fi];if(f.startLine==line){bool isFolded=owner_->editor_.folded(fi);c.set_color(t.accent);c.show_text_raw(r.x+42,y+15,isFolded?"+":"−");}}
            std::size_t x=a;
            auto it=std::lower_bound(scan.tokens.begin(),scan.tokens.end(),a,[](const editor::Token& tok,std::size_t v){return tok.end<=v;});
            while(it!=scan.tokens.end()&&it->start<b){std::size_t s=std::max(a,it->start),e=std::min(b,it->end);if(e>s){std::string part=text.substr(s,e-s);double dx=c.measure_text_raw(text.substr(a,s-a),12,false,"monospace").width;double px=r.x+gutterW+8+dx; if(selB>s&&selA<e){double l=std::max(selA,s),rr=std::min(selB,e);double sx=c.measure_text_raw(text.substr(a,l-a),12,false,"monospace").width;double sw=c.measure_text_raw(text.substr(l,rr-l),12,false,"monospace").width;c.fill_rect(r.x+gutterW+8+sx,y+2,std::max(1.0,sw),lineHeight-3,Color::hex(0x004C5C));}c.set_color(syntaxColor(it->type,it->language));c.show_text_raw(px,y+15,part);x=e;}++it;}
            if(x<b){double dx=c.measure_text_raw(text.substr(a,x-a),12,false,"monospace").width;c.set_color(Color::hex(0xD4D4D4));c.show_text_raw(r.x+gutterW+8+dx,y+15,text.substr(x,b-x));}
            if (line == caretLine) {
                const std::size_t caret = std::clamp(owner_->editor_.caret(), a, b);
                const double caretX = r.x + gutterW + 8 + c.measure_text_raw(text.substr(a, caret - a), 12, false, "monospace").width;
                c.fill_rect(caretX, y + 3, 1.5, lineHeight - 6, t.accent);
            }
        }
