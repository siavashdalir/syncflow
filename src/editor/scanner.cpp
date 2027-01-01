#include "syncflow/editor/scanner.hpp"
#include <algorithm>
#include <cctype>
#include <set>
#include <unordered_set>

namespace syncflow::editor {
namespace {
struct Open { char ch=0; std::size_t pos=0; int line=1, depth=0; std::string kind; };
const std::unordered_map<std::string,std::unordered_set<std::string>>& keywordSet(){
 static const std::unordered_map<std::string,std::unordered_set<std::string>> k={
  {"js",{"var","let","const","function","class","extends","implements","import","export","from","as","if","else","switch","case","for","while","do","in","of","return","break","continue","throw","try","catch","finally","yield","await","new","delete","typeof","instanceof","void","this","super","null","undefined","async","static","true","false"}},
  {"php",{"function","class","interface","trait","enum","const","var","global","use","namespace","include","include_once","require","require_once","extends","implements","if","else","elseif","switch","case","for","foreach","while","do","as","return","break","continue","throw","try","catch","finally","echo","print","yield","die","exit","new","clone","instanceof","public","private","protected","static","final","abstract","null","true","false","self","parent"}},
  {"python",{"def","class","lambda","global","nonlocal","import","from","as","if","elif","else","match","case","for","while","in","return","break","continue","raise","try","except","finally","with","yield","pass","assert","del","async","await","True","False","None","and","or","not","is","self","cls"}},
  {"c",{"struct","union","enum","typedef","int","char","float","double","void","long","short","unsigned","signed","const","volatile","static","extern","register","inline","auto","bool","size_t","if","else","switch","case","default","for","while","do","return","break","continue","goto","sizeof","NULL","true","false"}},
  {"cpp",{"class","struct","union","enum","typedef","using","namespace","template","typename","concept","int","char","float","double","void","long","short","unsigned","signed","const","constexpr","consteval","volatile","static","extern","inline","auto","bool","size_t","virtual","override","final","explicit","friend","mutable","if","else","switch","case","default","for","while","do","return","break","continue","throw","try","catch","goto","co_await","co_return","co_yield","new","delete","sizeof","alignof","decltype","noexcept","nullptr","NULL","this","public","private","protected","operator","true","false"}},
  {"json",{"true","false","null"}},
  {"css",{"important","inherit","initial","unset","auto","none","block","inline","flex","grid","absolute","relative","fixed","sticky"}},
  {"yaml",{"true","false","null","yes","no"}}
 };
 return k;
}
bool alpha(unsigned char c){return std::isalpha(c)||c=='_'||c=='$'||c>=0x80;}
bool ident(unsigned char c){return alpha(c)||std::isdigit(c);}
bool starts(const std::string&s,std::size_t i,const char*p){return s.compare(i,std::char_traits<char>::length(p),p)==0;}
void addToken(ScanResult& r,size_t a,size_t b,int line,const std::string&type,const std::string&lang){if(b>a)r.tokens.push_back({a,b,line,type,lang});}
void addFold(ScanResult&r,size_t a,size_t b,int sl,int el,int depth,const std::string&kind,const std::string&label){if(b>a&&el>sl){Fold f{a,b,sl,el,depth,kind,label,kind+":"+std::to_string(a)+":"+std::to_string(b)};r.folds.push_back(std::move(f));}}
void addPair(ScanResult&r,size_t a,size_t b){r.matchingPairs[a]=b;r.matchingPairs[b]=a;}
}
std::string Scanner::normalizeLanguage(std::string l){std::transform(l.begin(),l.end(),l.begin(),[](unsigned char c){return (char)std::tolower(c);});if(l=="javascript"||l=="typescript"||l=="ts"||l=="tsx"||l=="jsx")return"js";if(l=="py")return"python";if(l=="c++"||l=="cc"||l=="cxx"||l=="hpp"||l=="hh"||l=="hxx")return"cpp";if(l=="h")return"c";if(l=="htm")return"html";if(l=="md"||l=="mdx")return"markdown";if(l=="yml")return"yaml";return l;}
ScanResult Scanner::scan(const std::string& s,const std::string& initial){
 ScanResult out;const std::string base=normalizeLanguage(initial);std::vector<std::string> contexts{base=="php"?"html":base};std::vector<Open> brackets,tags,pp,indent;
 size_t i=0;int line=1;bool atLineStart=true;char previous=0;std::unordered_map<std::string,int>tagDepth;
 bool pythonPendingBlock=false;size_t pythonColonPos=0;int pythonColonLine=1;
 auto ctx=[&]()->std::string{return contexts.empty()?"text":contexts.back();};
 auto consumeQuoted=[&](const std::string& delim,bool multiline,const std::string& language){size_t a=i;int sl=line;i+=delim.size();while(i<s.size()){if(s[i]=='\\'){i=std::min(s.size(),i+2);continue;}if(s.compare(i,delim.size(),delim)==0){i+=delim.size();break;}if(s[i]=='\n'){if(!multiline)break;++line;out.lineStarts.push_back(i+1);}++i;}addToken(out,a,i,sl,"string",language);if(line>sl)addFold(out,a,i,sl,line,0,"string","multiline string");};
 while(i<s.size()){
  std::string lang=ctx();unsigned char ch=(unsigned char)s[i];
  if(s[i]=='\n'){if(lang=="python"&&previous==':'){pythonPendingBlock=true;pythonColonPos=i?i-1:0;pythonColonLine=line;}++i;++line;out.lineStarts.push_back(i);atLineStart=true;previous='\n';continue;}
  if(lang=="python"&&atLineStart){
   size_t ws=i;int indentColumns=0;
   while(i<s.size()&&(s[i]==' '||s[i]=='\t')){indentColumns+=s[i]=='\t'?4:1;++i;}
   if(i<s.size()&&s[i]!='\n'&&s[i]!='#'){
    while(!indent.empty()&&indentColumns<indent.back().depth){auto open=indent.back();indent.pop_back();addFold(out,open.pos,ws,open.line,std::max(open.line,line-1),open.depth,"indent","indent block");}
    if(pythonPendingBlock&&(indent.empty()||indentColumns>indent.back().depth))indent.push_back({0,pythonColonPos,pythonColonLine,indentColumns,"indent"});
    pythonPendingBlock=false;atLineStart=false;
   }
   if(i>ws)continue;
  }
  if(std::isspace(ch)){++i;continue;}
  // Markdown fenced code blocks are first-class folds.
  if(lang=="markdown"&&atLineStart&&(starts(s,i,"```")||starts(s,i,"~~~"))){size_t a=i;int sl=line;std::string fence=s.substr(i,3);size_t nl=s.find('\n',i);if(nl==std::string::npos){i=s.size();addToken(out,a,i,sl,"fence",lang);break;}i=nl+1;++line;out.lineStarts.push_back(i);size_t close=s.find("\n"+fence,i);if(close==std::string::npos){i=s.size();}else{i=close+1;int el=line;addFold(out,a,i,sl,el,0,"codeBlock",fence);}addToken(out,a,nl,sl,"fence",lang);while(i<s.size()&&s[i]!='\n')++i;continue;}
  // HTML/PHP transitions.
  if((base=="html"||base=="php")&&lang=="html"&&(starts(s,i,"<?php")||starts(s,i,"<?="))){size_t a=i;i+=starts(s,i,"<?php")?5:3;addToken(out,a,i,line,"keyword","php");contexts.push_back("php");continue;}
  if(lang=="php"&&starts(s,i,"?>")){size_t a=i;i+=2;addToken(out,a,i,line,"keyword",lang);if(contexts.size()>1)contexts.pop_back();continue;}
  if((lang=="html"||lang=="xml"||lang=="svg")&&starts(s,i,"<!--")){size_t a=i;int sl=line;size_t e=s.find("-->",i+4);i=e==std::string::npos?s.size():e+3;for(size_t k=a;k<i;++k)if(s[k]=='\n'){++line;out.lineStarts.push_back(k+1);}addToken(out,a,i,sl,"comment",lang);addFold(out,a,i,sl,line,0,"comment","<!-- -->");atLineStart=false;continue;}
  if(lang=="html"||lang=="xml"||lang=="svg"){
   if(s[i]=='<'&&i+1<s.size()&&(std::isalpha((unsigned char)s[i+1])||s[i+1]=='/'||s[i+1]=='!')){
    size_t a=i;int sl=line;bool closing=starts(s,i,"</");i+=closing?2:1;size_t n=i;while(i<s.size()&&(std::isalnum((unsigned char)s[i])||s[i]=='-'||s[i]=='_'||s[i]==':'||s[i]=='.'))++i;std::string tag=s.substr(n,i-n);std::string lower=tag;std::transform(lower.begin(),lower.end(),lower.begin(),[](unsigned char c){return(char)std::tolower(c);});addToken(out,n,i,sl,"tag",lang);
    const size_t attributesStart=i;
    while(i<s.size()){
     if(s[i]=='\''||s[i]=='"'){const char q=s[i];consumeQuoted(std::string(1,q),true,lang);continue;}
     if(starts(s,i,"/>")){i+=2;break;}
     if(s[i]=='>'){++i;break;}
     if(s[i]=='=')addToken(out,i,i+1,line,"operator",lang);
     ++i;
    }
    size_t attributesEnd=i;
    if(attributesEnd>=2&&s.compare(attributesEnd-2,2,"/>")==0)attributesEnd-=2;
    else if(attributesEnd>attributesStart&&s[attributesEnd-1]=='>')--attributesEnd;
    for(size_t pos=attributesStart;pos<attributesEnd;){
     if(std::isspace((unsigned char)s[pos])||s[pos]=='='){++pos;continue;}
     if(std::isalnum((unsigned char)s[pos])||s[pos]=='_'||s[pos]=='-'||s[pos]==':'){
      size_t begin=pos;while(pos<attributesEnd&&(std::isalnum((unsigned char)s[pos])||s[pos]=='_'||s[pos]=='-'||s[pos]==':'))++pos;
      addToken(out,begin,pos,sl,"attribute",lang);
     }else ++pos;
    }
    const std::string rawTag=s.substr(a,i-a);
    std::string rawLower=rawTag;
    std::transform(rawLower.begin(),rawLower.end(),rawLower.begin(),[](unsigned char c){return (char)std::tolower(c);});
    const bool selfClosing=rawTag.size()>=2&&rawTag.compare(rawTag.size()-2,2,"/>")==0;
    if(closing){for(int k=(int)tags.size()-1;k>=0;--k)if(tags[(size_t)k].kind==lower){auto o=tags[(size_t)k];tags.erase(tags.begin()+k);tagDepth[lower]=std::max(0,tagDepth[lower]-1);addFold(out,o.pos,i,o.line,line,o.depth,"tag",tag);break;}}
    else if(tag.size()&&!selfClosing){tags.push_back({0,a,sl,tagDepth[lower]++,lower});}
    addToken(out,a,i,sl,closing?"tag":"punctuation",lang);
    if(!closing&&lower=="script"){
      const bool jsonScript=rawLower.find("application/json")!=std::string::npos||rawLower.find("application/ld+json")!=std::string::npos;
      contexts.push_back(jsonScript?"json":"js");
    }else if(!closing&&lower=="style")contexts.push_back("css");
    atLineStart=false;continue;
   }
   size_t a=i;while(i<s.size()&&s[i]!='<'&&s[i]!='\n')++i;addToken(out,a,i,line,"text",lang);atLineStart=false;continue;
  }
  if(contexts.size()>1&&(((lang=="js"||lang=="json")&&starts(s,i,"</script>"))||(lang=="css"&&starts(s,i,"</style>")))){contexts.pop_back();continue;}
  // Comments.
  if(((lang=="js"||lang=="php"||lang=="c"||lang=="cpp")&&starts(s,i,"//"))||((lang=="python"||lang=="yaml"||lang=="php")&&s[i]=='#')){size_t a=i;int sl=line;while(i<s.size()&&s[i]!='\n')++i;addToken(out,a,i,sl,"comment",lang);continue;}
  if(lang=="js"&&s[i]=='/'&&(previous=='v'||std::string("=(:,[!&|?;{}+-*%<>^~").find(previous)!=std::string::npos)){
   size_t a=i;int sl=line;++i;bool inClass=false;
   while(i<s.size()&&s[i]!='\n'){
    if(s[i]=='\\'){i=std::min(s.size(),i+2);continue;}
    if(s[i]=='[')inClass=true;else if(s[i]==']')inClass=false;
    else if(s[i]=='/'&&!inClass){++i;while(i<s.size()&&std::isalpha((unsigned char)s[i]))++i;break;}
    ++i;
   }
   addToken(out,a,i,sl,"regExp",lang);previous='i';atLineStart=false;continue;
  }
  if((lang=="js"||lang=="php"||lang=="css"||lang=="c"||lang=="cpp")&&starts(s,i,"/*")){size_t a=i;int sl=line;size_t e=s.find("*/",i+2);i=e==std::string::npos?s.size():e+2;for(size_t k=a;k<i;++k)if(s[k]=='\n'){++line;out.lineStarts.push_back(k+1);}addToken(out,a,i,sl,"comment",lang);addFold(out,a,i,sl,line,0,"comment","/* */");continue;}
  // Python triple strings and C++ raw strings.
  if(lang=="python"&&(starts(s,i,"'''")||starts(s,i,"\"\"\""))){consumeQuoted(s.substr(i,3),true,lang);continue;}
  if(lang=="cpp"&&starts(s,i,"R\"")){size_t a=i;int sl=line;size_t op=s.find('(',i+2);if(op!=std::string::npos&&op-i<24){std::string delim=s.substr(i+2,op-i-2),end=")"+delim+"\"";size_t e=s.find(end,op+1);i=e==std::string::npos?s.size():e+end.size();for(size_t k=a;k<i;++k)if(s[k]=='\n'){++line;out.lineStarts.push_back(k+1);}addToken(out,a,i,sl,"string",lang);addFold(out,a,i,sl,line,0,"string","raw string");continue;}}
  if(s[i]=='\''||s[i]=='"'||(lang=="js"&&s[i]=='`')){consumeQuoted(std::string(1,s[i]),lang=="js"||lang=="php"||lang=="python",lang);continue;}
  // C/C++ preprocessor groups.
  if((lang=="c"||lang=="cpp")&&atLineStart&&s[i]=='#'){size_t a=i;int sl=line;while(i<s.size()&&s[i]!='\n')++i;std::string d=s.substr(a,i-a);addToken(out,a,i,sl,"preprocessor",lang);if(d.find("#if")==0)pp.push_back({0,a,sl,(int)pp.size(),"preprocessor"});else if(d.find("#endif")==0&&!pp.empty()){auto o=pp.back();pp.pop_back();addFold(out,o.pos,i,o.line,line,o.depth,"preprocessor","#if / #endif");}continue;}
  // Structure and matching pairs.
  if(ch=='{'||ch=='['||ch=='('){std::string kind=ch=='{'?"curly":ch=='['?"bracket":"parenthesis";brackets.push_back({(char)ch,i,line,(int)brackets.size(),kind});addToken(out,i,i+1,line,"punctuation",lang);++i;previous=(char)ch;atLineStart=false;continue;}
  if(ch=='}'||ch==']'||ch==')'){char expected=ch=='}'?'{':ch==']'?'[':'(';for(int k=(int)brackets.size()-1;k>=0;--k)if(brackets[(size_t)k].ch==expected){auto o=brackets[(size_t)k];brackets.erase(brackets.begin()+k);addPair(out,o.pos,i);addFold(out,o.pos,i+1,o.line,line,o.depth,o.kind,std::string(1,(char)ch));break;}addToken(out,i,i+1,line,"punctuation",lang);++i;previous=(char)ch;atLineStart=false;continue;}
  // Numbers.
  if(std::isdigit(ch)){size_t a=i++;while(i<s.size()&&(std::isalnum((unsigned char)s[i])||s[i]=='.'||s[i]=='_'))++i;addToken(out,a,i,line,"number",lang);atLineStart=false;continue;}
  // Identifiers / keywords / symbol index.
  if(alpha(ch)){size_t a=i++;while(i<s.size()&&ident((unsigned char)s[i]))++i;std::string word=s.substr(a,i-a);std::string type="identifier";auto kw=keywordSet().find(lang);if(kw!=keywordSet().end()&&kw->second.count(word)){type=(word=="true"||word=="false"||word=="null"||word=="None"||word=="nullptr"||word=="NULL"||word=="True"||word=="False")?"boolean":"keyword";}else{size_t look=i;while(look<s.size()&&std::isspace((unsigned char)s[look]))++look;if(look<s.size()&&s[look]=='(')type="function";else if(look<s.size()&&s[look]==':'&&lang=="json")type="property";}
   if((previous=='c'||previous=='v')&&(type=="identifier"))type="variableName";
   addToken(out,a,i,line,type,lang);if(type=="function"||type=="variableName"||type=="property"||type=="identifier")out.symbols.push_back({word,type,lang,{},a,line});if(type=="function"||type=="identifier"||type=="variableName")out.searchables[type].push_back(word);
   const bool prefixKeyword=word=="return"||word=="throw"||word=="case"||word=="yield"||word=="await"||word=="typeof"||word=="delete"||word=="new";
   previous=(prefixKeyword||word=="const"||word=="let"||word=="var"||word=="def"||word=="class"||word=="function")?'v':'i';atLineStart=false;continue;}
  if(lang=="markdown"&&atLineStart&&s[i]=='#'){size_t a=i;while(i<s.size()&&s[i]!='\n')++i;addToken(out,a,i,line,"heading",lang);atLineStart=false;continue;}
  addToken(out,i,i+1,line,(std::string("+-=*/%!<>&|^~?:;,.@#").find((char)ch)!=std::string::npos?"operator":"punctuation"),lang);previous=(char)ch;++i;atLineStart=false;
 }
 while(!indent.empty()){auto open=indent.back();indent.pop_back();addFold(out,open.pos,s.size(),open.line,line,open.depth,"indent","indent block");}
 out.lineCount=line;
 for(const auto&o:brackets)out.diagnostics.push_back("Unclosed bracket at line "+std::to_string(o.line));
 for(const auto&o:tags)out.diagnostics.push_back("Unclosed <"+o.kind+"> at line "+std::to_string(o.line));
 for(const auto&o:pp)out.diagnostics.push_back("Unclosed preprocessor conditional at line "+std::to_string(o.line));
 std::stable_sort(out.tokens.begin(),out.tokens.end(),[](const Token& a,const Token& b){return a.start<b.start||(a.start==b.start&&a.end<b.end);});
 for(auto& entry:out.searchables){auto& v=entry.second;std::sort(v.begin(),v.end());v.erase(std::unique(v.begin(),v.end()),v.end());}
 std::sort(out.folds.begin(),out.folds.end(),[](const Fold&a,const Fold&b){if(a.start!=b.start)return a.start<b.start;return a.end>b.end;});
 return out;
}
}
