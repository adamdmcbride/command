// Read-only X11/GLX query. LP64 Linux only. No mapped window, draws or swaps.
struct Display;
struct VisualInfo;
struct Config;
struct Context;
using XID=unsigned long;
struct Error;
using Handler=int(*)(Display*,Error*);
extern "C" {
int printf(const char*,...);
Display* XOpenDisplay(const char*);
int XDefaultScreen(Display*);
int XCloseDisplay(Display*);
int XSync(Display*,int);
int XFree(void*);
Handler XSetErrorHandler(Handler);
int glXQueryVersion(Display*,int*,int*);
Config** glXGetFBConfigs(Display*,int,int*);
Config** glXChooseFBConfig(Display*,int,const int*,int*);
VisualInfo* glXChooseVisual(Display*,int,int*);
VisualInfo* glXGetVisualFromFBConfig(Display*,Config*);
Context* glXCreateNewContext(Display*,Config*,int,Context*,int);
void (*glXGetProcAddressARB(const unsigned char*))();
int glXMakeContextCurrent(Display*,XID,XID,Context*);
int glXIsDirect(Display*,Context*);
void glXDestroyContext(Display*,Context*);
const unsigned char *glGetString(unsigned);
}
static int errors;
// One 4x4 RGBA8 draw using GLSL 460 in the isolated 4.6 context.
static bool draw(){
 using U=unsigned;
 #define GL(n,r,...) auto n=reinterpret_cast<r(*)(__VA_ARGS__)>(glXGetProcAddressARB((const unsigned char*)"gl"#n)); if(!n)return false
 GL(GenFramebuffers,void,int,U*); GL(BindFramebuffer,void,U,U);
 GL(GenRenderbuffers,void,int,U*); GL(BindRenderbuffer,void,U,U);
 GL(RenderbufferStorage,void,U,U,int,int); GL(FramebufferRenderbuffer,void,U,U,U,U);
 GL(CheckFramebufferStatus,U,U); GL(GenVertexArrays,void,int,U*); GL(BindVertexArray,void,U);
 GL(Viewport,void,int,int,int,int); GL(CreateShader,U,U); GL(ShaderSource,void,U,int,const char*const*,const int*);
 GL(CompileShader,void,U); GL(CreateProgram,U); GL(AttachShader,void,U,U); GL(LinkProgram,void,U);
 GL(GetProgramiv,void,U,U,int*); GL(UseProgram,void,U); GL(DrawArrays,void,U,int,int);
 GL(ReadPixels,void,int,int,int,int,U,U,void*); GL(GetError,U);
 #undef GL
 U target=0x8D40, rb=0x8D41, f=0,b=0,v=0;
 GenFramebuffers(1,&f);BindFramebuffer(target,f);GenRenderbuffers(1,&b);BindRenderbuffer(rb,b);
 RenderbufferStorage(rb,0x8058,4,4);FramebufferRenderbuffer(target,0x8CE0,rb,b);
 if(CheckFramebufferStatus(target)!=0x8CD5)return false;
 GenVertexArrays(1,&v);BindVertexArray(v);Viewport(0,0,4,4);
 U program=CreateProgram();
 auto add=[&](U type,const char *s){U sh=CreateShader(type);ShaderSource(sh,1,&s,nullptr);CompileShader(sh);AttachShader(program,sh);};
 add(0x8B31,"#version 460 core\nvoid main(){gl_Position=vec4(gl_VertexID==1?3:-1,gl_VertexID==2?3:-1,0,1);}");
 add(0x8B30,"#version 460 core\nout vec4 c;void main(){c=vec4(gl_FragCoord.x<2?1:0,gl_FragCoord.y<2?1:0,0,1);}");
 LinkProgram(program);int linked=0;GetProgramiv(program,0x8B82,&linked);if(!linked)return false;
 UseProgram(program);DrawArrays(4,0,3);
 unsigned char p[16][4]={};ReadPixels(0,0,4,4,0x1908,0x1401,p);
 int matches=0;
 for(int i=0;i<16;i++)if(p[i][0]==(i%4<2?255:0)&&p[i][1]==(i<8?255:0)&&!p[i][2]&&p[i][3]==255)++matches;
 U err=GetError();printf("DRAW460 pixels=%d/16 error=%u\n",matches,err);return matches==16&&!err;
}
static int err(Display*,Error*){++errors;return 0;}
static bool check(Display*d,Config*cfg,bool core){
    errors=0;
    Context* c=nullptr;
    if(core){
        using Create=Context*(*)(Display*,Config*,Context*,int,const int*);
        auto create=reinterpret_cast<Create>(glXGetProcAddressARB((const unsigned char*)"glXCreateContextAttribsARB"));
        const int attrs[]={0x2091,4,0x2092,6,0x9126,1,0};
        if(create)c=create(d,cfg,nullptr,1,attrs);
    }else c=glXCreateNewContext(d,cfg,0x8014,nullptr,1);
    XSync(d,0);
    bool ok=c && !errors && glXMakeContextCurrent(d,0,0,c);
    XSync(d,0);ok=ok && !errors;
    printf("request=%s current_surfaceless=%d xerrors=%d\n",core?"4.6core":"legacy",ok,errors);
    if(ok){
        auto r=glGetString(0x1F01),v=glGetString(0x1F02);
        printf("direct=%d renderer=%s version=%s\n",glXIsDirect(d,c),r?(const char*)r:"?",v?(const char*)v:"?");
        if(core)ok=draw();
        glXMakeContextCurrent(d,0,0,nullptr);
    }
    if(c)glXDestroyContext(d,c);
    XSync(d,0);return ok && !errors;
}
int main(){
    static_assert(sizeof(XID)==8);
    Display*d=XOpenDisplay(nullptr);
    if(!d){printf("no display\n");return 2;}
    XSetErrorHandler(err);
    int a=0,b=0,n=0,s=XDefaultScreen(d);
    if(!glXQueryVersion(d,&a,&b)){printf("GLX absent\n");XCloseDisplay(d);return 3;}
    auto all=glXGetFBConfigs(d,s,&n);
    printf("GLX=%d.%d configs=%d\n",a,b,n);if(all)XFree(all);
    int vis[]={4,5,8,8,9,8,10,8,12,24,13,8,0};
    auto*v=glXChooseVisual(d,s,vis);
    printf("double_rgb8_depth24_stencil8=%d\n",v!=nullptr);
    bool found=v!=nullptr;if(v)XFree(v);
    Config*cfg=nullptr;
    for(int i=0;i<4;i++){
        int attrs[]={0x8010,1,0x8011,1,0x8012,1,5,1,8,8,9,8,10,8,11,i==0?8:0,12,i==3?16:24,13,i<2?8:0,0};
        n=0;auto list=glXChooseFBConfig(d,s,attrs,&n);
        int count=0;
        for(int j=0;list && j<n;j++)if(auto*vi=glXGetVisualFromFBConfig(d,list[j])){
            ++count;if(!cfg)cfg=list[j]; XFree(vi);
        }
        printf("rgb8 alpha=%d depth=%d stencil=%d window=%d\n",attrs[15],attrs[17],attrs[19],count);
        if(list)XFree(list);
    }
    if(!cfg){XCloseDisplay(d);return 4;}
    check(d,cfg,false);bool core=check(d,cfg,true);
    XCloseDisplay(d);return core && found?0:5;
}
