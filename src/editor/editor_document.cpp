#include "syncflow/editor/editor_document.hpp"
#include <algorithm>

namespace syncflow::editor {
std::size_t EditorDocument::previousUtf8(const std::string&s,std::size_t p){if(p==0)return 0;--p;while(p>0&&((unsigned char)s[p]&0xC0)==0x80)--p;return p;}
std::size_t EditorDocument::nextUtf8(const std::string&s,std::size_t p){if(p>=s.size())return s.size();++p;while(p<s.size()&&((unsigned char)s[p]&0xC0)==0x80)++p;return p;}
void EditorDocument::setText(std::string text,std::string language){text_=std::move(text);language_=Scanner::normalizeLanguage(std::move(language));caret_=anchor_=0;undo_.clear();redo_.clear();folded_.clear();scan_=Scanner::scan(text_,language_);currentStateId_=++nextStateId_;savedStateId_=currentStateId_;}
void EditorDocument::setCaret(std::size_t p,bool extend){caret_=std::min(p,text_.size());if(!extend)anchor_=caret_;}
std::pair<std::size_t,std::size_t> EditorDocument::selection()const{return{std::min(caret_,anchor_),std::max(caret_,anchor_)};}
void EditorDocument::selectAll(){anchor_=0;caret_=text_.size();}
void EditorDocument::applyEdit(std::string next,std::size_t after){if(next==text_)return;const auto nextState=++nextStateId_;undo_.push_back({text_,next,caret_,after,currentStateId_,nextState});if(undo_.size()>120)undo_.erase(undo_.begin());redo_.clear();text_=std::move(next);currentStateId_=nextState;caret_=anchor_=std::min(after,text_.size());scan_=Scanner::scan(text_,language_);}
void EditorDocument::insert(const std::string& value){auto [a,b]=selection();std::string n=text_;n.replace(a,b-a,value);applyEdit(std::move(n),a+value.size());}
void EditorDocument::backspace(){auto[a,b]=selection();if(a==b){if(a==0)return;a=previousUtf8(text_,a);}std::string n=text_;n.erase(a,b-a);applyEdit(std::move(n),a);}
void EditorDocument::eraseForward(){auto[a,b]=selection();if(a==b){if(b>=text_.size())return;b=nextUtf8(text_,b);}std::string n=text_;n.erase(a,b-a);applyEdit(std::move(n),a);}
void EditorDocument::replace(std::string text,std::size_t p){applyEdit(std::move(text),p);}
void EditorDocument::undo(){if(undo_.empty())return;auto e=std::move(undo_.back());undo_.pop_back();redo_.push_back(e);text_=std::move(e.before);currentStateId_=e.stateBefore;caret_=anchor_=std::min(e.caretBefore,text_.size());scan_=Scanner::scan(text_,language_);}
void EditorDocument::redo(){if(redo_.empty())return;auto e=std::move(redo_.back());redo_.pop_back();undo_.push_back(e);text_=std::move(e.after);currentStateId_=e.stateAfter;caret_=anchor_=std::min(e.caretAfter,text_.size());scan_=Scanner::scan(text_,language_);}
void EditorDocument::toggleFold(std::size_t i){if(i>=scan_.folds.size())return;if(folded_.count(i))folded_.erase(i);else folded_.insert(i);}
void EditorDocument::unfoldAll(){folded_.clear();}
bool EditorDocument::folded(std::size_t i)const{return folded_.count(i)!=0;}
std::vector<int> EditorDocument::visibleLines()const{std::set<int> hidden;for(auto i:folded_){if(i>=scan_.folds.size())continue;const auto&f=scan_.folds[i];for(int line=f.startLine+1;line<=f.endLine;++line)hidden.insert(line);}std::vector<int> out;for(int i=1;i<=scan_.lineCount;++i)if(!hidden.count(i))out.push_back(i);return out;}
}
