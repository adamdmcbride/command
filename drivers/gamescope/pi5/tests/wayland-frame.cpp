#include "WaylandFrame.h"
#include <cassert>
#include <cstdio>
struct Fb {
    bool imported=true, buffer=true;
    Fb *EnsureImported() { return imported?this:nullptr; }
    void *GetHostBuffer() { return buffer?this:nullptr; }
};
struct Texture { Fb *fb; Fb *GetBackendFb() { return fb; } };
struct Layer {
    Texture *tex{};
    bool screen=true, alpha=false;
    bool isScreenSize() const {return screen;}
    bool hasAlpha() const {return alpha;}
};
struct Layers {
    Layer data[8]{};
    int n=0;
    const Layer& operator[](int i)const { assert(i<n);return data[i]; }
    int count()const {return n;}
};
int main() {
    Fb ok,failed{false,true},empty{true,false};
    Texture direct{&ok}, linear{nullptr}, rejected{&failed}, lost{&empty};
    Layers layers;
    auto scanout=[&]{return gamescope::CanPresentWaylandLayers(layers,8,&ok);};
    assert(!scanout());
    layers.n=1;
    assert(!scanout());
    layers.data[0].tex=&direct;
    assert(scanout());
    layers.n=2;
    layers.data[1].tex=&linear;
    assert(!scanout());
    layers.data[1].tex=&rejected;
    assert(!scanout());
    layers.data[1].tex=&lost;
    assert(!scanout());
    for (auto& l:layers.data) l.tex=&direct;
    layers.n=8;
    assert(scanout());
    layers.data[0].alpha=true;
    assert(!scanout());
    layers.n=7;
    assert(scanout());
    assert(!gamescope::CanPresentWaylandLayers(layers,8,&empty));
    layers.data[0].alpha=false;layers.data[0].screen=false;
    assert(!gamescope::CanPresentWaylandLayers<Fb>(layers,8,nullptr));
    layers.data[0].tex=&linear;
    assert(!scanout());
    layers.data[0].tex=&direct;
    assert(scanout());
    puts("PASS 13 Wayland cases including transfer-only, mixed stack, backing and recovery");
}
