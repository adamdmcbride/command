// SPDX-License-Identifier: MIT
// Standard input must already be scoped by the operator. No journal, path or
// process access. Only numeric totals. Intermixed callers invalidate inference.
#include <cstdio>
#include <string_view>
using Text=std::string_view;
static constexpr Text lookups[]={
#include "lookups.inc"
};
static_assert(sizeof(lookups)/sizeof(*lookups)==134);
static constexpr Text warning="glXGetProcAddress: not found ";
static constexpr Text desktop="eglInitialize OpenGL failed with error EGL_NOT_INITIALIZED";
static constexpr Text rejection="ANGLE Display::initialize error 12289";
static constexpr Text failure="GPU process exited unexpectedly: exit_code=";
struct Trial{
    bool active=false;
    unsigned n=0,matched=0,unknown=0;
    void finish(){
        if(active)printf("after_rejection lookups=%u exact_prefix=%u mismatch_count=%u complete=%u\n",n,matched,unknown,unsigned(matched==134&&n==134));
        *this={};
    }
    void line(Text text){
        if(text.find(rejection)!=Text::npos||text.find(desktop)!=Text::npos){
            if(active&&n)finish();
            active=true;
        }else if(active&&text.find(failure)!=Text::npos)finish();
        else if(active&&text.substr(0,warning.size())==warning){
            if(n<134&&text.substr(warning.size())==lookups[n]){
                if(n==matched)++matched;
            }else ++unknown;
            ++n;
        }
    }
};
int main(int argc,char**){
    if(argc!=1)return 64;
    Trial event;
    char line[4096];unsigned count=0,lines=0;
    for(;;){
        int ch=getchar();
        if(ch=='\n'||ch==EOF){
            if(++lines>65536)return 65;
            event.line({line,count});count=0;
            if(ch==EOF)break;
        }else if(!ch||count>=sizeof(line))return 65;
        else line[count++]=static_cast<char>(ch);
    }
    if(std::ferror(stdin))return 66;
    event.finish();
}
