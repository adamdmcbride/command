// SPDX-License-Identifier: MIT
// Pipe only a previously selected PA GPU trial's records into this program.
// Emit fixed categories and allowlisted numeric fields, never the input text.
#include <charconv>
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <string_view>
#include <initializer_list>
using View = std::string_view;
static unsigned count=0,exits=0,failures=0,locations=0,omitted=0;
static bool integer(View& s,unsigned& n,unsigned max) {
    auto r=std::from_chars(s.data(),s.data()+s.size(),n);
    if(r.ec!=std::errc{}||!n||n>max)return false;
    s.remove_prefix(r.ptr-s.data());return true;
}
static bool take(View& s,View prefix) {
    if(s.substr(0,prefix.size())!=prefix)return false;
    s.remove_prefix(prefix.size());return true;
}
static bool endnum(View s) {
    return s.empty()||s[0]==' '||s[0]==')'||s[0]=='\t'||s[0]=='\r';
}
static void emit(View text) {
    unsigned pid=0,tid=0,value=0;
    const auto pos=text.find('[');
    if(pos!=View::npos){
        auto prefix=text.substr(pos+1);
        unsigned p=0,t=0;
        if(integer(prefix,p,4194304)&&take(prefix,":")&&integer(prefix,t,4194304)&&take(prefix,":")){
            pid=p;tid=t;
        }
    }
    auto event=[&](const char *tag,unsigned code=0u){
        printf("event=%u category=%s reporter=%u tid=%u value=%u\n",++count,tag,pid,tid,code);
    };
    auto after=[&](View key){
        auto i=text.find(key);return i==View::npos?View{}:text.substr(i+key.size());
    };
    auto code=after("GPU process exited unexpectedly: exit_code=");
    if(!code.empty()&&integer(code,value,255)&&endnum(code)){
        ++exits;event("gpu_exit",value);return;
    }
    if(text.find("eglInitialize OpenGL failed with error EGL_NOT_INITIALIZED")!=View::npos){
        ++failures;event("desktop_rejected",12289);return;
    }
    if(take(text,"Process ")&&integer(text,value,4194304)&&
       take(text," (PAWebViewHelper) of user 1000 terminated abnormally without generating a coredump.")){
        event("helper_no_dump",value);return;
    }
    auto signal=after("Received signal ");
    if(!signal.empty()&&integer(signal,value,64)&&endnum(signal)){event("signal",value);return;}
    if(text.find(":FATAL:")!=View::npos||text.find("Check failed:")!=View::npos){
        event("fatal");return;
    }
    // Only accept explicit module-relative offsets on numbered frames.
    while(take(text," ")||take(text,"\t")){}
    if(!take(text,"#"))return;
    unsigned frame=0;
    auto r=std::from_chars(text.data(),text.data()+text.size(),frame);
    if(r.ec!=std::errc{}||frame>255||r.ptr==text.data()+text.size()||*r.ptr!=' ')return;
    for(const char* allowed:{"libcef.so","libEGL.so","libGLESv2.so","libGL-host.so","libGL-guest.so",
         "libGLX_mesa.so.0","libgallium-27.0.0-devel.so","FEX","PAWebViewHelper","libc.so.6"}){
        auto m=text.rfind(allowed);
        if(m==View::npos||!m||(text[m-1]!='/'&&text[m-1]!='('&&text[m-1]!=' '))continue;
        auto offset=text.substr(m+std::strlen(allowed));
        if(!take(offset,"+0x"))continue;
        uint32_t relative=0;
        auto end=std::from_chars(offset.data(),offset.data()+offset.size(),relative,16);
        if(end.ec!=std::errc{}||relative>=0x40000000u||!endnum(offset.substr(end.ptr-offset.data())))continue;
        ++locations;printf("event=%u category=frame index=%u module=%s relative=%x\n",++count,frame,allowed,relative);
        return;
    }
    event("unresolved_frame",frame);
}
int main(int argc,char**){
    if(argc!=1)return 64;
    char line[4096];size_t n=0;bool drop=false;
    while(true){
        const int ch=std::getc(stdin);
        if(ch=='\n'||ch==EOF){
            if(drop)++omitted;else if(n)emit(View(line,n));
            n=0;drop=false;
            if(ch==EOF)break;
        }else if(!ch||n==sizeof line)drop=true;
        else if(!drop)line[n++]=char(ch);
        if(count>500)return 65;
    }
    if(std::ferror(stdin))return 66;
    printf("DIAGNOSTICS events=%u desktop_failures=%u gpu_exits=%u locations=%u dropped=%u\n",
           count,failures,exits,locations,omitted);
    return omitted?2:0;
}
