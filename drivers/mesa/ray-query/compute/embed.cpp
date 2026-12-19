// SPDX-License-Identifier: MIT
// Mark result and operand IDs once on the build host. The runtime linker
// does not need a SPIR-V toolchain or the source of the application.
#include <spirv-tools/libspirv.h>
#include <cstdint>
#include <fstream>
#include <cstdio>
#include <vector>
struct Table {
    const uint32_t *words;
    std::vector<unsigned> ids;
};
int main(int argc,char **argv) {
    if(argc!=3) return 1;
    std::ifstream f(argv[1],std::ios::binary|std::ios::ate);
    if(!f || f.tellg()<20) return 2;
    std::vector<uint32_t> w(size_t(f.tellg())/4);
    if(!f.seekg(0).read((char*)w.data(),w.size()*4)) return 3;
    Table t{w.data(),{}};
    auto ctx=spvContextCreate(SPV_ENV_VULKAN_1_2);
    auto result=spvBinaryParse(ctx,&t,w.data(),w.size(),nullptr,
        [](void *data,const spv_parsed_instruction_t *in){
            Table &s=*static_cast<Table*>(data);
            for(unsigned i=0;i<in->num_operands;++i) {
                auto &o=in->operands[i];
                if(o.type>=SPV_OPERAND_TYPE_ID && o.type<=SPV_OPERAND_TYPE_SCOPE_ID)
                    s.ids.push_back(unsigned(in->words-s.words)+o.offset);
            }
            return SPV_SUCCESS;
        },nullptr);
    spvContextDestroy(ctx);
    if(result!=SPV_SUCCESS) return 4;
    std::ofstream out(argv[2]);
    out<<"static const uint32_t walker[]={\n";
    unsigned k=0;
    for(auto v:w) {out<<v<<"u,";if(++k%12==0)out<<'\n';}
    out<<"};\nstatic const unsigned idOffsets[]={\n";
    for(auto v:t.ids) {out<<v<<",";if(++k%16==0)out<<'\n';}
    out<<"};\n";
    return !out;
}
