#include <cassert>
#include <cstdio>
#include <functional>
#include <vector>
#include <string>
using String=std::string;
struct RID {int n=0; bool operator!=(RID o)const{return n!=o.n;}};
struct Size2i {int x,y; Size2i(int a,int b):x(a),y(b){} bool operator!=(Size2i o)const{return x!=o.x||y!=o.y;}};
struct OS{static OS *get_singleton(){static OS os;return &os;} String get_environment(String){return "1";}};
struct ProjectSettings{static ProjectSettings *get_singleton(){static ProjectSettings p;return &p;} bool get_setting(String,bool){return true;}};
template<typename T> struct Vector:std::vector<T>{std::vector<T>&write=*this;};
constexpr int OK=0;
struct RD{
 int n=0,calls=0;
 enum {TEXTURE_SAMPLES_1, TEXTURE_USAGE_COLOR_ATTACHMENT_BIT, COLOR_SPACE_REC709_NONLINEAR_SRGB,DATA_FORMAT_B8G8R8A8_UNORM,DATA_FORMAT_R8G8B8A8_UNORM};
 struct AttachmentFormat{int format,samples,usage_flags;};
 static RD *get_singleton(){static RD rd;return &rd;}
 int screen_prepare_for_drawing(){calls++;return n&1;}
 int screen_get_width(){return n&2?1919:1920;}
 int screen_get_height(){return n&4?1081:1080;}
 int screen_get_pre_rotation_degrees(){return n&8?90:0;}
 int screen_get_color_space(){return n&16?100:COLOR_SPACE_REC709_NONLINEAR_SRGB;}
 int screen_get_framebuffer_format(){return n&32?99:n&64?DATA_FORMAT_B8G8R8A8_UNORM:DATA_FORMAT_R8G8B8A8_UNORM;}
 int framebuffer_format_create(const Vector<AttachmentFormat>& f){return f[0].format;}
};
#include "policy.inc"
int main(){
 auto *rd=RD::get_singleton();
 for(int i=0;i<1024;i++){
  OneDirect::reset();
  rd->n=i;rd->calls=0;
  OneDirect::target={1};
  OneDirect::final_batch=i&128;
  OneDirect::last_canvas=i&256;
  RID r{i&512?1:2};
  bool ok=OneDirect::begin(r,{1920,1080});
  bool attempt=(i&896)==896;
  assert(ok==(attempt && !(i&63)));
  assert(OneDirect::attempted==attempt);
  assert(OneDirect::acquired==(attempt && !(i&1)));
  assert(!OneDirect::begin(r,{1920,1080}));
  assert(rd->calls==int(attempt));
 }
 puts("PASS 1024 direct decision states, including failed acquisition and one-attempt invariant");
}
