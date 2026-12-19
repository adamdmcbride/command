#include "../dozen_identity.h"
using namespace DozenIdentity;
constexpr bool exercise(Adapter a, uint32_t index) {
    // Synthetic boot tokens and unfiltered slots, not an authorization.
    constexpr Boot boot{1,2};
    const Intent i{boot,a,index};
    const Facts f{boot,a,index,4};
    Dxgi dx{};
    dx.observe(a,{0x1414,0x008c,0x16a3d},true);
    dx.observe(a,a,false);
    if (!confirm(i,index,f,dx) || prepare(i,boot,-1) || prepare(i,{1,3},index) ||
            confirm(i,index,{{2,2},a,index,4},dx) || confirm(i,index+1,f,dx) ||
            confirm(i,index,{boot,a,index-1,4},dx) || confirm(i,index,{boot,a,4,4},dx) ||
            confirm(i,index,{boot,{a.vendor,a.device+1,a.luid},index,4},dx) ||
            confirm(i,index,{boot,{a.vendor+1,a.device,a.luid},index,4},dx) ||
            confirm(i,index,{boot,{a.vendor,a.device,a.luid+(1ULL<<32)},index,4},dx) ||
            confirm(i,index,f,{})) return false;
    Dxgi software{};
    software.observe(a,a,true);
    if (confirm(i,index,f,software)) return false;
    Dxgi duplicate=dx;
    duplicate.observe(a,a,false);
    if (confirm(i,index,f,duplicate)) return false;
    dx.observe(a,{a.vendor,a.device+1,a.luid},false);
    return !confirm(i,index,f,dx);
}
static_assert(exercise({0x10de,0x1b82,0x15a0b},1));
static_assert(exercise({0x1002,0x164e,0x16e54},2));
static_assert(exercise({0x8086,0xe20b,0x16a7a},3));
static_assert(!prepare({{1,1},{0x1414,0x008c,1},0},{1,1},0));
static_assert(!prepare({{0,0},{0x10de,0x1b82,1},0},{0,0},0));
static_assert(!prepare({{1,1},{0x10de,0x1b82,0},0},{1,1},0));

// Explicit zero and absence have different meanings at the provider boundary.
constexpr bool once_only() {
    constexpr Boot boot{11,12};
    constexpr Adapter a{0x10de,0x1b82,0x15a0b};
    constexpr Facts f{boot,a,0,4};
    Dxgi dx{};
    dx.observe(a,a,false);
    auto receive = [=](Grant &g, Boot &b) {
        g = Grant{{boot,a,0},1,2};
        b = boot;
        return true;
    };
    auto missing = [=](Grant &g, Boot &b) {
        g.intent.boot = b = boot;
        g.intent.target = a;
        g.nonce_low = 1;
        return true; // No slot.
    };
    auto no_nonce = [=](Grant &g, Boot &b) {
        g.intent = Intent{boot,a,0};
        b = boot;
        return true;
    };
    unsigned calls = 0;
    auto consume = [&](const Grant &g, Boot &b) {
        ++calls;
        b = boot;
        return g.nonce_low == 1 && g.nonce_high == 2 && g.intent.slot && *g.intent.slot == 0;
    };
    Attempt empty, reused, duplicate, denied, changed, absent, late, no_id;
    if (empty.begin(0,missing) || empty.begin(0,receive) || no_id.begin(0,no_nonce)) return false;
    if (late.finish(0,f,dx,consume) || late.begin(0,receive)) return false;
    if (!duplicate.begin(0,receive) || duplicate.begin(0,receive) || duplicate.finish(0,f,dx,consume)) return false;
    if (!reused.begin(0,receive) || !reused.finish(0,f,dx,consume) ||
            reused.finish(0,f,dx,consume) || reused.begin(0,receive) || calls != 1) return false;
    if (!denied.begin(0,receive) || denied.finish(0,f,dx,[](const Grant &, Boot &) { return false; }) ||
            denied.finish(0,f,dx,consume) || calls != 1) return false;
    if (!changed.begin(0,receive) ||
            changed.finish(0,f,dx,[](const Grant &, Boot &b) { b = {11,13}; return true; }) ||
            changed.finish(0,f,dx,consume)) return false;
    return absent.begin(0,receive) && !absent.finish(0,{boot,a,{},4},dx,consume);
}
static_assert(once_only());

template<class... Args>
constexpr int32_t parse(Args... args) {
    const wchar_t *argv[]{L"C:\\game.exe", args...};
    return raw_gpu_index(sizeof...(args) + 1, argv);
}
static_assert(parse(L"--gpu-index", L"0") == 0);
static_assert(parse(L"--path", L"project", L"--gpu-index", L"3", L"--", L"user") == 3);
static_assert(parse(L"--gpu-index", L"1", L"++", L"game") == 1);
static_assert(parse() == -1 && parse(L"--gpu-index") == -1);
static_assert(parse(L"--gpu-index", L"0", L"--gpu-index", L"0") == -1);
static_assert(parse(L"--gpu-index", L"0", L"--gpu-index", L"1") == -1);
static_assert(parse(L"--gpu-index", L"0", L"--", L"--gpu-index", L"1") == -1);
static_assert(parse(L"--gpu-index", L"1", L" --gpu-index ", L"1") == -1);
static_assert(parse(L"--gpu-index", L"1", L"--gpu-index=0") == -1);
static_assert(parse(L" --gpu-index", L"0") == -1);
static_assert(parse(L"--gpu-index", L"01") == -1);
static_assert(parse(L"--gpu-index", L"4") == -1);
static_assert(parse(L"--gpu-index", L" 0") == -1);
static_assert(parse(L"--gpu-index", L"0 ") == -1);
static_assert(parse(L"--gpu-index", L"+0") == -1);
static_assert(parse(L"--gpu-index", L"-1") == -1);
static_assert(parse(L"--gpu-index", L"") == -1);
static_assert(parse(L"--gpu-index", L"junk") == -1);
static_assert(parse(L"--gpu-index", L"0suffix") == -1);
static_assert(parse(L"--gpu-index", nullptr) == -1);
static_assert(parse(L"--", L"--gpu-index", L"1") == -1);
static_assert(parse(L"++", L"--gpu-index", L"1") == -1);
static_assert(parse(L" -- ", L"--gpu-index", L"1") == -1);
static_assert(raw_gpu_index(3,nullptr) == -1);
