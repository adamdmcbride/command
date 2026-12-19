// SPDX-License-Identifier: BSD-2-Clause
#include "haswell/shader.hpp"
#include <spirv-tools/libspirv.hpp>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
using haswell::Words;
spvtools::SpirvTools tools(SPV_ENV_VULKAN_1_2);
int passed = 0;
void check(bool ok, const std::string &name) {
    if (!ok) throw std::runtime_error(name);
    ++passed;
}
std::string replace(std::string s, const std::string &from, const std::string &to) {
    const auto i = s.find(from);
    if (i == std::string::npos) throw std::runtime_error("bad fixture edit");
    return s.replace(i,from.size(),to);
}
Words assemble(const std::string &s) {
    Words w;
    if (!tools.Assemble(s,&w) || !tools.Validate(w))
        throw std::runtime_error("invalid fixture");
    return w;
}

const std::string grid = R"(
OpCapability Shader
OpMemoryModel Logical GLSL450
OpEntryPoint Fragment %main "main"
OpExecutionMode %main OriginUpperLeft
%void = OpTypeVoid
%fn = OpTypeFunction %void
%u = OpTypeInt 32 0
%b = OpTypeBool
%yes = OpConstantTrue %b
%begin = OpConstant %u 4294967295
%delta = OpConstant %u 1
%end = OpConstant %u 2
%main = OpFunction %void None %fn
%entry = OpLabel
OpBranch %row
%row = OpLabel
%y = OpPhi %u %begin %entry %yn %row_continue
OpLoopMerge %exit %row_continue None
OpBranch %column
%column = OpLabel
%x = OpPhi %u %xn %col_continue %begin %row
OpLoopMerge %col_done %col_continue None
OpBranch %decision
%decision = OpLabel
OpSelectionMerge %latch None
OpBranchConditional %yes %body %latch
%body = OpLabel
OpBranch %latch
%latch = OpLabel
%xn = OpIAdd %u %x %delta
%xeq = OpIEqual %b %xn %end
OpBranchConditional %xeq %col_done %col_continue
%col_continue = OpLabel
OpBranch %column
%col_done = OpLabel
%yn = OpIAdd %u %y %delta
%yeq = OpIEqual %b %yn %end
OpBranchConditional %yeq %exit %row_continue
%row_continue = OpLabel
OpBranch %row
%exit = OpLabel
OpReturn
OpFunctionEnd
)";
const std::string infinity = R"(
OpCapability Shader
OpCapability Float16
OpCapability Int16
OpMemoryModel Logical GLSL450
OpEntryPoint Fragment %main "main" %in %out
OpExecutionMode %main OriginUpperLeft
OpDecorate %in Location 0
OpDecorate %out Location 0
%void = OpTypeVoid
%fn = OpTypeFunction %void
%bool = OpTypeBool
%u = OpTypeInt 16 0
%h = OpTypeFloat 16
%f = OpTypeFloat 32
%ptr = OpTypePointer Input %f
%outptr = OpTypePointer Output %f
%in = OpVariable %ptr Input
%out = OpVariable %outptr Output
%mask = OpConstant %u 32767
%inf = OpConstant %u 31744
%one = OpConstant %f 1
%zero = OpConstant %f 0
%main = OpFunction %void None %fn
%block = OpLabel
%src = OpLoad %f %in
%narrow = OpFConvert %h %src
%bits = OpBitcast %u %narrow
%abs = OpBitwiseAnd %u %bits %mask
%test = OpIEqual %bool %abs %inf
%value = OpSelect %f %test %one %zero
OpStore %out %value
OpReturn
OpFunctionEnd
)";
void loops() {
    auto w = assemble(grid);
    auto proof = haswell::prove_counted_loops(w);
    check(proof.loops==2 && proof.max_iterations==9,"two wrapping counters");
    auto max = assemble(replace(replace(grid,"4294967295","0"),"%u 2","%u 8"));
    check(haswell::prove_counted_loops(max).max_iterations==64,"8 by 8");
    auto reject=[](const std::string &s){
        check(!haswell::prove_counted_loops(assemble(s)).loops,"unproven loop accepted");
    };
    reject(replace(grid,"%u 2","%u 8"));
    reject(replace(grid,"4294967295","2"));
    reject(replace(grid,"%u 1\n","%u 0\n"));
    reject(replace(grid,"OpIAdd %u %x","OpIAdd %u %y"));
    reject(replace(grid,"%xn %col_continue","%begin %col_continue"));
    reject(replace(grid,"%xeq %col_done %col_continue","%xeq %col_continue %col_done"));
    reject(replace(grid,"%yeq %exit %row_continue","%yes %exit %row_continue"));
    reject(replace(grid,"OpIEqual %b %xn %end","OpIEqual %b %xn %y"));
    reject(replace(grid,"%end = OpConstant","%end = OpSpecConstant"));
    reject(replace(grid,"OpIEqual %b %yn","OpINotEqual %b %yn"));
    reject(replace(grid,"OpLoopMerge %exit %row_continue None","OpLoopMerge %exit %row_continue Unroll"));
    for(size_t i=0;i<w.size();++i){
        Words prefix(w.begin(),w.begin()+i);
        check(!haswell::prove_counted_loops(prefix).loops,"truncated loop");
    }
}
void half() {
    using haswell::Fold;
    for(int order=0;order<4;++order){
        auto s=infinity;
        if(order&1)s=replace(s,"%bits %mask","%mask %bits");
        if(order&2)s=replace(s,"%abs %inf","%inf %abs");
        auto w=assemble(s);
        check(haswell::fold_half_infinity(w)==Fold::changed,"infinity comparison");
        std::string dis;
        check(tools.Validate(w) && tools.Disassemble(w,&dis),"invalid output");
        check(dis.find("OpIsInf")!=std::string::npos &&
              dis.find("OpTypeInt 16")==std::string::npos,"narrow integer remains");
        auto saved=w;
        check(haswell::fold_half_infinity(w)==Fold::unchanged && saved==w,"idempotent");
    }
    for(const auto &s:{replace(infinity,"31744","31745"),replace(infinity,"32767","31744"),
                       replace(infinity,"OpIEqual","OpINotEqual")}){
        auto w=assemble(s), original=w;
        check(haswell::fold_half_infinity(w)==Fold::unchanged && w==original,"near miss");
    }
    auto w=assemble(infinity);
    w[3]=65537;auto saved=w;
    check(haswell::fold_half_infinity(w)==Fold::invalid && saved==w,"excessive ID bound");
    unsigned differences=0;
    for(unsigned bits=0;bits<65536;++bits){
        const bool before=(bits&0x7fff)==0x7c00;
        const bool infinite=((bits>>10)&31)==31 && (bits&1023)==0;
        differences+=before!=infinite;
    }
    check(differences==0,"half classification");
}
}
static void indices(){
    using haswell::Fold;
    const std::string kernel=R"(
OpCapability Shader
OpCapability Int64
OpMemoryModel Logical GLSL450
OpEntryPoint GLCompute %main "main" %dst
OpExecutionMode %main LocalSize 1 1 1
OpDecorate %dst DescriptorSet 0
OpDecorate %dst Binding 0
OpDecorate %block Block
OpMemberDecorate %block 0 Offset 0
OpDecorate %arr ArrayStride 4
%void = OpTypeVoid
%fn = OpTypeFunction %void
%u = OpTypeInt 32 0
%wide = OpTypeInt 64 0
%zero = OpConstant %u 0
%one = OpConstant %u 1
%arr = OpTypeRuntimeArray %u
%block = OpTypeStruct %arr
%bp = OpTypePointer StorageBuffer %block
%up = OpTypePointer StorageBuffer %u
%dst = OpVariable %bp StorageBuffer
%main = OpFunction %void None %fn
%entry = OpLabel
%x = OpUConvert %wide %one
%ptr = OpInBoundsAccessChain %up %dst %zero %x
OpStore %ptr %one
OpReturn
OpFunctionEnd
)";
    auto original=assemble(kernel), w=original;
    using haswell::ComputeSets;
    check(haswell::compute_sets(original)==ComputeSets::first,"single compute set");
    check(haswell::compute_sets(assemble(replace(kernel,"DescriptorSet 0","DescriptorSet 1")))
          ==ComputeSets::full,"second compute set");
    check(haswell::compute_sets({})==ComputeSets::full,"invalid descriptor analysis");
    auto bare=assemble(R"(
OpCapability Shader
OpMemoryModel Logical GLSL450
OpEntryPoint GLCompute %main "main"
OpExecutionMode %main LocalSize 1 1 1
%void = OpTypeVoid
%fn = OpTypeFunction %void
%main = OpFunction %void None %fn
%entry = OpLabel
OpReturn
OpFunctionEnd
)");
    check(haswell::compute_sets(bare)==ComputeSets::none,"no resource bindings");
    check(haswell::fold_buffer_indices(w,0)==Fold::unchanged && w==original,"unknown range");
    check(haswell::fold_buffer_indices(w,1ull<<31)==Fold::unchanged && w==original,"large range");
    check(haswell::fold_buffer_indices(w,1048576)==Fold::changed && tools.Validate(w),"logical index");
    std::string text;
    check(tools.Disassemble(w,&text) && text.find("Int64")==std::string::npos &&
          text.find("OpUConvert")==std::string::npos,"remove unused widening");
    auto once=w;
    check(haswell::fold_buffer_indices(w,1024)==Fold::unchanged && w==once,"index idempotence");
    for (const auto &s : {replace(kernel,"OpInBoundsAccessChain","OpAccessChain"),
                         replace(kernel,"%ptr =","%next = OpIAdd %wide %x %x\n%ptr =")}){
        auto input=assemble(s),saved=input;
        check(haswell::fold_buffer_indices(input,1024)==Fold::unchanged &&
              input==saved,"preserve unrelated operations");
    }
    original.pop_back();
    auto saved=original;
    check(haswell::fold_buffer_indices(original,1024)==Fold::invalid &&
          original==saved,"invalid index shader");
}
int main(){
    tools.SetMessageConsumer([](auto,auto,const auto &pos,const char *msg){
        std::cerr<<pos.index<<" "<<msg<<"\n";
    });
    try { loops(); half(); indices(); }
    catch(const std::exception &e){std::cerr<<e.what()<<"\n";return 1;}
    std::cout<<passed<<" checks passed, 65536 half bit patterns compared\n";
}
