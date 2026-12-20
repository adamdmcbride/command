// SPDX-License-Identifier: MIT
#include "lower.h"
#define SPV_ENABLE_UTILITY_CODE
#include "spirv.h"
#include <algorithm>
#include <cstring>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
namespace {
using U=uint32_t;
using W=std::vector<U>;
using Code=std::vector<W>;
using Map=std::map<U,U>;
namespace fast {
#include "walker.inc"
}
namespace proof {
#include "proof.inc"
}
namespace matrices {
#include "matrix.inc"
}
#ifdef COMMAND_TEMPORAL
namespace historyFast {
#include "temporal.inc"
}
namespace historyMatrices {
#include "matrixTemporal.inc"
}
#endif
namespace proofMatrices {
#include "matrixProof.inc"
}
U op(const W &w) {return w[0]&65535;}
void check(bool b,const char *msg) {if(!b) throw std::runtime_error(msg);}
Code parse(const U *p,size_t n) {
    check(n>=5&&p[0]==SpvMagicNumber&&p[3]<4194304,"invalid shader");
    Code code;
    for(size_t i=5;i<n;){
        U len=p[i]>>16;
        check(len&&len<=n-i,"invalid instruction size");
        code.emplace_back(p+i,p+i+len);
        i+=len;
    }
    return code;
}
W ins(U opcode,std::initializer_list<U> args) {
    W v{U((args.size()+1)*65536+opcode)};
    v.insert(v.end(),args);
    return v;
}
bool uniqueType(U o) {
    return (o>=SpvOpTypeVoid&&o<=SpvOpTypeMatrix)||o==SpvOpTypePointer||o==SpvOpTypeFunction;
}
W key(const W &v) {
    W k{op(v)};k.insert(k.end(),v.begin()+2,v.end());return k;
}
struct Link {
    U next;
    std::map<W,U> types;
    Map constants;
    U fresh() {return next++;}
    Code extra;
    U type(W def) {
        auto &id=types[key(def)];
        if(!id){id=fresh();def[1]=id;extra.push_back(def);}
        return id;
    }
    U pointer(U t,U storage=SpvStorageClassFunction) {return type(ins(SpvOpTypePointer,{0,storage,t}));}
    U u32() {return type(ins(SpvOpTypeInt,{0,32,0}));}
    U index(U i) {
        auto &id=constants[i];
        if(!id){id=fresh();extra.push_back(ins(SpvOpConstant,{u32(),id,i}));}
        return id;
    }
};
}
std::vector<uint32_t> lowerQuery(const U *words,size_t count,uint64_t stats,bool *traversal,bool mixed,uint64_t history) {
    if(traversal)*traversal=false;
    Code app=parse(words,count);
    U query=0,as=0;
    bool queryCapability=false,extended=false;
    for(auto &v:app) {
        if(op(v)==SpvOpCapability&&v[1]==SpvCapabilityRayQueryKHR)queryCapability=true;
        switch(op(v)){
        case SpvOpRayQueryGetIntersectionObjectToWorldKHR:
        case SpvOpRayQueryGetIntersectionWorldToObjectKHR:
        case SpvOpRayQueryGetIntersectionObjectRayOriginKHR:
        case SpvOpRayQueryGetIntersectionObjectRayDirectionKHR:
        case SpvOpRayQueryGetIntersectionTriangleVertexPositionsKHR:
        case SpvOpRayQueryTerminateKHR:
        case SpvOpRayQueryGenerateIntersectionKHR:extended=true;break;
        }
        if(op(v)==SpvOpTypeRayQueryKHR) query=v[1];
        if(op(v)==SpvOpTypeAccelerationStructureKHR) as=v[1];
    }
    if(!query&&!queryCapability&&!as)return {};
    // Some compilers retain an unused acceleration descriptor and its
    // capability even when all query operations have been eliminated.
    check(queryCapability && (!query||as),"expected an inline query shader");
    if(traversal)*traversal=query!=0;
    Link l{words[3]};
    std::set<U> asTypes{as}, asPointers, removed{query}, vars,queryPointers,parameters;
    Code signatures;
    Map numbers,arrayLengths,arrayPointers,arrayVars;
    Code caps,ext,imports,model,entry,debug,decor,defs,functions,library;
    U uintId=0,vecId=0;
    for(auto &v:app) {
        U o=op(v);
        if(o==SpvOpTypeInt&&v[2]==32&&!v[3]) uintId=v[1];
        if(o==SpvOpTypeVector&&v[2]==uintId&&v[3]==2) vecId=v[1];
        if(o==SpvOpTypeArray&&asTypes.count(v[2])) asTypes.insert(v[1]);
        if(o==SpvOpTypeArray&&query&&v[2]==query){
            arrayLengths[v[1]]=v[3];
            removed.insert(v[1]);
        }
        if(o==SpvOpTypePointer) {
            if(arrayLengths.count(v[3])){
                arrayPointers[v[1]]=arrayLengths.at(v[3]);
                removed.insert(v[1]);
            }
            if(asTypes.count(v[3])) {asPointers.insert(v[1]);v[2]=SpvStorageClassStorageBuffer;}
            if(query&&v[3]==query){queryPointers.insert(v[1]);removed.insert(v[1]);}
        }
        if(o==SpvOpTypeFunction&&std::any_of(v.begin()+3,v.end(),[&](U t){return queryPointers.count(t);})){
            signatures.push_back(v);
            removed.insert(v[1]);
        }
        if(o==SpvOpVariable) {
            if(asPointers.count(v[1])) v[3]=SpvStorageClassStorageBuffer;
            if(arrayPointers.count(v[1]))arrayVars[v[2]]=arrayPointers.at(v[1]);
            if(removed.count(v[1])) {vars.insert(v[2]);removed.insert(v[2]);}
        }
        if(o==SpvOpConstant&&v.size()==4) numbers[v[2]]=v[3];
        if(uniqueType(o)&&!removed.count(v[1])) l.types[key(v)]=v[1];
    }
    check(!query||!vars.empty(),"unsupported query storage");
    if(!uintId)uintId=l.fresh();
    if(!vecId)vecId=l.fresh();
    auto hoist=[&](W v){l.types[key(v)]=v[1];defs.push_back(v);};
    hoist(ins(SpvOpTypeInt,{uintId,32,0}));
    hoist(ins(SpvOpTypeVector,{vecId,uintId,2}));
    U section=0;
    for(auto &v:app) {
        U o=op(v);
        if(o==SpvOpFunction)section=3;
        else if(section<2&&o>=SpvOpTypeVoid&&o<=SpvOpTypeForwardPointer)section=2;
        if(o==SpvOpTypeRayQueryKHR||((o==SpvOpTypePointer||o==SpvOpTypeArray||o==SpvOpTypeFunction)&&removed.count(v[1]))||
           (o==SpvOpVariable&&vars.count(v[2]))||(o==SpvOpName&&removed.count(v[1]))||
           (o==SpvOpDecorate&&removed.count(v[1]))) continue;
        if((o==SpvOpTypeInt&&v[1]==uintId)||(o==SpvOpTypeVector&&v[1]==vecId)) continue;
        if(o==SpvOpCapability) {
            if(v[1]!=SpvCapabilityRayQueryKHR&&v[1]!=SpvCapabilityRayQueryPositionFetchKHR&&
               v[1]!=SpvCapabilityRayTraversalPrimitiveCullingKHR)caps.push_back(v);
        } else if(o==SpvOpExtension) {
            if(std::strcmp((char*)&v[1],"SPV_KHR_ray_query")&&
               std::strcmp((char*)&v[1],"SPV_KHR_ray_tracing_position_fetch"))ext.push_back(v);
        } else if(o==SpvOpExtInstImport) imports.push_back(v);
        else if(o==SpvOpMemoryModel) {
            check(v[2]==SpvMemoryModelGLSL450,"unsupported memory model");
            if(query)v[1]=SpvAddressingModelPhysicalStorageBuffer64;
            model.push_back(v);
        } else if(o==SpvOpEntryPoint) {
            size_t i=3;
            while(i<v.size()) {U w=v[i++];if(!(w&255)||!(w&65280)||!(w&16711680)||!(w>>24))break;}
            v.erase(std::remove_if(v.begin()+i,v.end(),[&](U id){return vars.count(id);}),v.end());
            v[0]=U(v.size()<<16)|o;entry.push_back(v);
        } else if(o==SpvOpExecutionMode||o==SpvOpExecutionModeId) entry.push_back(v);
        else if(o==SpvOpDecorate||o==SpvOpMemberDecorate||o==SpvOpDecorateId) decor.push_back(v);
        else if(o==SpvOpTypeAccelerationStructureKHR) {
            defs.push_back(ins(SpvOpTypeStruct,{as,vecId}));
            decor.push_back(ins(SpvOpDecorate,{as,SpvDecorationBlock}));
            decor.push_back(ins(SpvOpMemberDecorate,{as,0,SpvDecorationOffset,24}));
        } else if(section==3)functions.push_back(v);
        else if(section==2)defs.push_back(v);
        else debug.push_back(v);
    }
    if(!query){
        W out(words,words+5);
        out[3]=l.next;
        for(auto *part:{&caps,&ext,&imports,&model,&entry,&debug,&decor,&defs,&functions})
            for(auto &v:*part)out.insert(out.end(),v.begin(),v.end());
        return out;
    }
    const U *blob=stats?proof::walker:fast::walker;
    size_t n=stats?std::size(proof::walker):std::size(fast::walker);
    const unsigned *offset=stats?proof::idOffsets:fast::idOffsets;
    size_t m=stats?std::size(proof::idOffsets):std::size(fast::idOffsets);
    if(extended) {
        blob=stats?proofMatrices::walker:matrices::walker;
        n=stats?std::size(proofMatrices::walker):std::size(matrices::walker);
        offset=stats?proofMatrices::idOffsets:matrices::idOffsets;
        m=stats?std::size(proofMatrices::idOffsets):std::size(matrices::idOffsets);
    }
#ifdef COMMAND_TEMPORAL
    U launch=0,entries=0;
    Map laneMembers;
    if(history && !stats && !mixed){
        for(auto &v:app){
            if(op(v)==SpvOpEntryPoint)entries+=v[1]==SpvExecutionModelGLCompute?1:2;
            if(op(v)==SpvOpDecorate&&v[2]==SpvDecorationBuiltIn&&v[3]==SpvBuiltInGlobalInvocationId)
                launch=v[1];
        }
        if(entries!=1)launch=0;
        if(launch){
            // Only load a normal, unsigned three-component Input. An
            // interface block or decoration group must use the base path.
            U vector=l.type(ins(SpvOpTypeVector,{0,uintId,3}));
            U ptr=l.pointer(vector,SpvStorageClassInput);
            if(std::none_of(app.begin(),app.end(),[&](const W &v){
                return op(v)==SpvOpVariable && v[2]==launch && v[1]==ptr;
            }))launch=0;
        }
        if(launch){
            blob=extended?historyMatrices::walker:historyFast::walker;
            n=extended?std::size(historyMatrices::walker):std::size(historyFast::walker);
            offset=extended?historyMatrices::idOffsets:historyFast::idOffsets;
            m=extended?std::size(historyMatrices::idOffsets):std::size(historyFast::idOffsets);
            stats=history;
        }
    }
#else
    (void)history;
#endif
    W lib(blob,blob+n),ids(blob[3]);
    for(auto &id:ids)id=l.fresh();
    std::map<std::string,U> names;
    U main=0;bool inFunc=false,skip=false;
    size_t cursor=0;
    for(size_t i=5;i<n;i+=blob[i]>>16) {
        U len=blob[i]>>16;
        while(cursor<m&&offset[cursor]<i+len) {
            U j=offset[cursor++];lib[j]=ids.at(blob[j]);
        }
        W v(lib.begin()+i,lib.begin()+i+len);
        U o=op(v);
        if(o==SpvOpCapability||o==SpvOpExtension) {
            auto &list=o==SpvOpCapability?caps:ext;
            if(std::find(list.begin(),list.end(),v)==list.end())list.push_back(v);
        } else if(o==SpvOpExtInstImport) {
            auto it=std::find_if(imports.begin(),imports.end(),[&](const W &x){return key(x)==key(v);});
            if(it==imports.end())imports.push_back(v);else ids[blob[i+1]]=(*it)[1];
        } else if(o==SpvOpEntryPoint)main=v[2];
#ifdef COMMAND_TEMPORAL
        else if(o==SpvOpMemberName){
            if(!std::strcmp(reinterpret_cast<const char*>(&v[3]),"lane"))laneMembers[v[1]]=v[2];
        }
#endif
        else if(o==SpvOpName) {
            std::string name((char*)&v[2]); names[name.substr(0,name.find('('))]=v[1];
        } else if(o==SpvOpDecorate||o==SpvOpMemberDecorate) {
            if(o!=SpvOpDecorate||v[2]!=SpvDecorationBuiltIn)decor.push_back(v);
        } else if(o==SpvOpMemoryModel||o==SpvOpExecutionMode||o==SpvOpMemberName||
                  o==SpvOpSource||o==SpvOpSourceExtension||o==SpvOpSourceContinued) continue;
        else if(o==SpvOpFunction||inFunc) {
            inFunc=true;
            if(o==SpvOpFunction)skip=v[2]==main;
            if(!skip)library.push_back(v);
        } else {
            if(uniqueType(o)){
                auto &id=l.types[key(v)];
                if(id){ids[blob[i+1]]=id;continue;}
                id=v[1];
            }
            if(o==SpvOpConstant&&v.size()==4&&stats) {
                if(v[3]==0xf88ab123u)v[3]=U(stats);
                else if(v[3]==0xf88ab124u)v[3]=U(stats>>32);
            }
            defs.push_back(v);
        }
    }
    U state=names.at("Query"),start=names.at("cqStart"),proceed=names.at("cqProceed"),commit=names.at("cqCommit");
    U voidType=l.type(ins(SpvOpTypeVoid,{0})),v3=l.type(ins(SpvOpTypeVector,{0,l.type(ins(SpvOpTypeFloat,{0,32})),3}));
    U real=l.type(ins(SpvOpTypeFloat,{0,32}));
    // Rebuild signatures after linking Query. Forward the same pointer for
    // aliased arguments so an inout wrapper can advance the original state.
    Map signatureIds;
    for(auto v:signatures){
        for(size_t j=3;j<v.size();++j)
            if(queryPointers.count(v[j]))v[j]=l.pointer(state);
        signatureIds[v[1]]=l.type(v);
    }
    U fields[]={vecId,uintId,uintId,v3,real,v3,real};
    Code body;
    Map used;
    size_t label=0;U fn=0,initialized=0;
    // The logical addressing rules require a memory object for the helper
    // argument. Copy a dynamically indexed element through one local per
    // function and write the modified query back to that same element.
    std::set<U> elements;
    U scratch=0;
    auto emit=[&](U o,std::initializer_list<U> a){
        W call=ins(o,a);
        if(o==SpvOpFunctionCall&&elements.count(call.back())){
            U elem=call.back();
            if(!scratch){
                scratch=l.fresh();
                body.insert(body.begin()+label,ins(SpvOpVariable,{l.pointer(state),scratch,SpvStorageClassFunction}));
            }
            body.push_back(ins(SpvOpCopyMemory,{scratch,elem}));
            call.back()=scratch;
            body.push_back(call);
            body.push_back(ins(SpvOpCopyMemory,{elem,scratch}));
        }else body.push_back(call);
    };
    auto var=[&](U id){
        if(elements.count(id)||parameters.count(id))return id;
        check(vars.count(id),"expected a query variable or array element");
        if(!used.count(id)){
            check(label!=0,"invalid query function");
            used[id]=fn;
            U type=state;
            if(arrayVars.count(id))type=l.type(ins(SpvOpTypeArray,{0,state,arrayVars.at(id)}));
            body.insert(body.begin()+label,ins(SpvOpVariable,{l.pointer(type),id,SpvStorageClassFunction}));
        }
        check(used.at(id)==fn,"cross-function query state");
        return id;
    };
    for(auto &v:functions) {
        U o=op(v);
        if(o==SpvOpFunction){
            label=0;fn=v[2];scratch=0;
            if(signatureIds.count(v[4]))v[4]=signatureIds.at(v[4]);
        }
        if(o==SpvOpFunctionParameter&&queryPointers.count(v[1])){
            v[1]=l.pointer(state);
            parameters.insert(v[2]);
        }
        if(o==SpvOpFunctionCall)
            for(size_t i=4;i<v.size();++i)if(vars.count(v[i]))var(v[i]);
        if(o==SpvOpLabel&&!label)label=body.size()+1;
        if((o==SpvOpAccessChain||o==SpvOpInBoundsAccessChain)&&arrayVars.count(v[3])){
            check(v.size()==5,"expected one query-array index");
            U array=var(v[3]);
            elements.insert(v[2]);
            emit(o,{l.pointer(state),v[2],array,v[4]});
        } else if(o==SpvOpLoad&&v[1]==as) {
            U tmp=l.fresh();
            emit(SpvOpAccessChain,{l.pointer(vecId,SpvStorageClassStorageBuffer),tmp,v[3],l.index(0)});
            emit(SpvOpLoad,{vecId,v[2],tmp});
        } else if(o==SpvOpConvertUToAccelerationStructureKHR) {
            // Only the pure compute path returns the address of our tree.
            check(!mixed,"native acceleration address requires a descriptor in mixed mode");
            emit(SpvOpBitcast,{vecId,v[2],v[3]});
        } else if(o==SpvOpRayQueryInitializeKHR) {
            U q=var(v[1]);
            for(U j=0;j<7;j++){
                U tmp=l.fresh();
                emit(SpvOpAccessChain,{l.pointer(fields[j]),tmp,q,l.index(j)});
                emit(SpvOpStore,{tmp,v[2+j]});
            }
#ifdef COMMAND_TEMPORAL
            if(launch){
                // A slot is only a predictor. Even if two dispatches or
                // two views alias, their geometry is always tested anew.
                U coord=l.fresh(),x=l.fresh(),y=l.fresh(),row=l.fresh(),pixel=l.fresh();
                U z=l.fresh(),slice=l.fresh(),plane=l.fresh();
                U slot=l.fresh(),ptr=l.fresh();
                emit(SpvOpLoad,{l.type(ins(SpvOpTypeVector,{0,uintId,3})),coord,launch});
                emit(SpvOpCompositeExtract,{uintId,x,coord,0});
                emit(SpvOpCompositeExtract,{uintId,y,coord,1});
                emit(SpvOpIMul,{uintId,row,y,l.index(521)});
                emit(SpvOpIAdd,{uintId,pixel,row,x});
                emit(SpvOpCompositeExtract,{uintId,z,coord,2});
                emit(SpvOpShiftLeftLogical,{uintId,slice,z,l.index(17)});
                emit(SpvOpBitwiseXor,{uintId,plane,pixel,slice});
                emit(SpvOpIAdd,{uintId,slot,plane,l.index(v[1]*0x9e3779b9u)});
                // Resolve the history key in the linked Query struct.
                // The adjacent slot is scratch, reset on each BLAS entry.
                check(laneMembers.count(state),"missing query history key");
                emit(SpvOpAccessChain,{l.pointer(uintId),ptr,q,l.index(laneMembers.at(state))});
                emit(SpvOpStore,{ptr,slot});
            }
#endif
            emit(SpvOpFunctionCall,{voidType,l.fresh(),start,q});++initialized;
        } else if(o==SpvOpRayQueryProceedKHR) {
            emit(SpvOpFunctionCall,{v[1],v[2],proceed,var(v[3])});
        } else if(o==SpvOpRayQueryConfirmIntersectionKHR) {
            emit(SpvOpFunctionCall,{voidType,l.fresh(),commit,var(v[1])});
        } else if(o==SpvOpRayQueryTerminateKHR) {
            emit(SpvOpFunctionCall,{voidType,l.fresh(),names.at("cqTerminate"),var(v[1])});
        } else if(o==SpvOpRayQueryGenerateIntersectionKHR) {
            U q=var(v[1]),ptr=l.fresh();
            emit(SpvOpAccessChain,{l.pointer(real),ptr,q,l.index(7),l.index(1)});
            emit(SpvOpStore,{ptr,v[2]});
            emit(SpvOpFunctionCall,{voidType,l.fresh(),names.at("cqGenerate"),q});
        } else if(o==SpvOpRayQueryGetRayTMinKHR||o==SpvOpRayQueryGetRayFlagsKHR||
                  o==SpvOpRayQueryGetWorldRayDirectionKHR||o==SpvOpRayQueryGetWorldRayOriginKHR){
            U field=o==SpvOpRayQueryGetRayTMinKHR?4:o==SpvOpRayQueryGetRayFlagsKHR?1:
                    o==SpvOpRayQueryGetWorldRayDirectionKHR?5:3;
            U ptr=l.fresh();
            emit(SpvOpAccessChain,{l.pointer(v[1]),ptr,var(v[3]),l.index(field)});
            emit(SpvOpLoad,{v[1],v[2],ptr});
        } else if(o==SpvOpRayQueryGetIntersectionObjectRayOriginKHR||
                  o==SpvOpRayQueryGetIntersectionObjectRayDirectionKHR||
                  o==SpvOpRayQueryGetIntersectionTriangleVertexPositionsKHR){
            U which=numbers.at(v[4]),q=var(v[3]);
            check(which<2,"invalid intersection selection");
            std::string name=which?"cqCommitted":"cqCandidate";
            if(o==SpvOpRayQueryGetIntersectionTriangleVertexPositionsKHR){
                U matrix=l.type(ins(SpvOpTypeMatrix,{0,v3,3})),m=l.fresh();
                emit(SpvOpFunctionCall,{matrix,m,names.at(name+"Vertices"),q});
                U corner[]={l.fresh(),l.fresh(),l.fresh()};
                for(U j=0;j<3;j++)emit(SpvOpCompositeExtract,{v3,corner[j],m,j});
                emit(SpvOpCompositeConstruct,{v[1],v[2],corner[0],corner[1],corner[2]});
            }else{
                name+=o==SpvOpRayQueryGetIntersectionObjectRayOriginKHR?"Origin":"Direction";
                emit(SpvOpFunctionCall,{v[1],v[2],names.at(name),q});
            }
        } else if(o==SpvOpRayQueryGetIntersectionObjectToWorldKHR||
                  o==SpvOpRayQueryGetIntersectionWorldToObjectKHR) {
            U which=numbers.at(v[4]);
            check(which<2,"invalid transform selector");
            auto name=o==SpvOpRayQueryGetIntersectionObjectToWorldKHR?
                      (which?"cqCommittedForward":"cqCandidateForward"):
                      (which?"cqCommittedInverse":"cqCandidateInverse");
            emit(SpvOpFunctionCall,{v[1],v[2],names.at(name),var(v[3])});
        } else if(o==SpvOpRayQueryGetIntersectionTypeKHR||(o>=6018&&o<=6026)) {
            U selector=o==6026?0:numbers.at(v[4]);
            check(selector<2,"unknown intersection selector");
            U field=o==SpvOpRayQueryGetIntersectionTypeKHR?0:o-6017;
            U tmp=l.fresh();
            emit(SpvOpAccessChain,{l.pointer(v[1]),tmp,var(v[3]),l.index(7+selector),l.index(field)});
            emit(SpvOpLoad,{v[1],v[2],tmp});
        } else {
            check(!(o>=4473&&o<=4479)&&!(o>=6016&&o<=6032),"unsupported query instruction");
            body.push_back(v);
        }
    }
    check(initialized!=0,"missing initialization");
    W out(words,words+5);
    out[1]=std::max(out[1],blob[1]);out[3]=l.next;
    for(auto *part:{&caps,&ext,&imports,&model,&entry,&debug,&decor,&defs,&l.extra,&library,&body})
        for(auto &v:*part)out.insert(out.end(),v.begin(),v.end());
    return out;
}
// Robust access for dynamic 32-bit indices into fixed-size shared arrays.
// Workgroup memory has no image or descriptor bounds checks. Keep valid
// accesses exact, including negative signed indices after their lower clamp.
W guardShared(const U *words,size_t count) {
    Code src=parse(words,count),defs,body;
    Link l{words[3]};
    Map value,type,sign,pointee,extent,element,shared;
    bool compute=false,changed=false;
    for(auto &v:src){
        U o=op(v);
        if(o==SpvOpEntryPoint){
            if(v[1]!=SpvExecutionModelGLCompute)return {};
            compute=true;
        }
        if(uniqueType(o))l.types[key(v)]=v[1];
        bool result,typed;
        SpvHasResultAndType(SpvOp(o),&result,&typed);
        if(typed)type[v[2]]=v[1];
        if(o==SpvOpTypeInt&&v[2]==32)sign[v[1]]=v[3];
        if(o==SpvOpTypePointer)pointee[v[1]]=v[3];
        if(o==SpvOpConstant&&v.size()==4)value[v[2]]=v[3];
        if(o==SpvOpTypeArray){element[v[1]]=v[2];extent[v[1]]=value[v[3]];}
        if(o==SpvOpVariable&&v[3]==SpvStorageClassWorkgroup)shared[v[2]]=pointee[v[1]];
    }
    if(!compute||shared.empty())return {};
    auto boolean=l.type(ins(SpvOpTypeBool,{0}));
    auto limit=[&](U t,U n){
        U id=l.fresh();
        l.extra.push_back(ins(SpvOpConstant,{t,id,n}));return id;
    };
    bool fn=false;
    for(auto &v:src){
        U o=op(v);
        if(o==SpvOpFunction)fn=true;
        if((o==SpvOpAccessChain||o==SpvOpInBoundsAccessChain)&&shared.count(v[3])){
            U t=shared[v[3]];
            for(size_t j=4;j<v.size()&&extent[t];++j,t=element[t]){
                auto id=v[j],it=type[id];
                if(value.count(id)||!sign.count(it))continue;
                if(sign[it]){
                    U zero=limit(it,0),negative=l.fresh(),lo=l.fresh();
                    body.push_back(ins(SpvOpSLessThan,{boolean,negative,id,zero}));
                    body.push_back(ins(SpvOpSelect,{it,lo,negative,zero,id}));
                    id=lo;
                }
                U hi=limit(it,extent[t]-1),overflow=l.fresh();
                body.push_back(ins(SpvOpUGreaterThan,{boolean,overflow,id,hi}));
                v[j]=l.fresh();
                body.push_back(ins(SpvOpSelect,{it,v[j],overflow,hi,id}));
                changed=true;
            }
        }
        (fn?body:defs).push_back(v);
    }
    if(!changed)return {};
    W out(words,words+5);out[3]=l.next;
    for(auto *p:{&defs,&l.extra,&body})for(auto &v:*p)out.insert(out.end(),v.begin(),v.end());
    return out;
}

// Run a large fixed local size as multiple slices of one physical workgroup.
// Leave dispatch counts and logical WorkgroupSize constants unchanged. Only
// accept independent lanes or two phases separated by a uniform barrier.
W foldGroups(const U *words,size_t count) {
    Code code=parse(words,count);
    Link l{words[3]};
    Map built,types,ptr,values;
    U entry=0,axis=0,parts=0,threads=0,logical=0,unit=0;
    size_t first=0,start=0,barrier=0,end=0;
    bool main=false,unsupported=false;
    for(size_t i=0;i<code.size();i++){
        auto &v=code[i]; U o=op(v);
        if(uniqueType(o))l.types[key(v)]=v[1];
        if(o==SpvOpEntryPoint){
            if(entry||v[1]!=SpvExecutionModelGLCompute)return {};
            entry=v[2];
        }
        if(o==SpvOpExecutionMode){
            if(v[2]!=SpvExecutionModeLocalSize || v.size()!=6 || parts)return {};
            threads=v[3]*v[4]*v[5];
            if(threads<=128||threads>1024)return {};
            axis=v[5]>1?2:v[4]>1?1:0;
            logical=v[3+axis];
            for(parts=2;parts<=8;parts++)if(logical%parts==0&&threads/parts<=128)break;
            if(parts>8)return {};
            unit=logical/parts;
            v[3+axis]=unit;
        }
        if(o==SpvOpDecorate&&v[2]==SpvDecorationBuiltIn)built[v[1]]=v[3];
        if(o==SpvOpTypePointer)ptr[v[1]]=v[3];
        if(o==SpvOpVariable) {
            types[v[2]]=ptr.at(v[1]);
            if(v[3]==SpvStorageClassPrivate)unsupported=true;
        }
        if(o==SpvOpConstant&&v.size()==4)values[v[2]]=v[3];
        if(o==SpvOpFunction){
            if(!first)first=i;
            main=v[2]==entry;
            if(main)start=i;
        }
        if(o==SpvOpFunctionEnd&&main){end=i;main=false;}
        if(o==SpvOpControlBarrier){
            if(!main||barrier||values[v[1]]!=SpvScopeWorkgroup)return {};
            barrier=i;
        }
        if(o==SpvOpMemoryBarrier||o==SpvOpExecutionModeId||
           (o>=SpvOpGroupNonUniformElect&&o<=SpvOpGroupNonUniformQuadSwap)||
           o==SpvOpTypeRayQueryKHR) unsupported=true;
    }
    if(unsupported||!parts||!end||words[1]<0x10400)return {};
    size_t begin=start+2;
    while(begin<end&&op(code[begin])==SpvOpVariable)++begin;
    std::set<U> live;
    if(barrier){
        // Reject loop-carried phases, data dependencies across the barrier,
        // and divergent barriers. Prefix selections must already have merged.
        std::set<U> defs,locals,declared,merges;
        for(size_t i=start+2;i<barrier;i++){
            auto &v=code[i];U o=op(v);
            if(o==SpvOpLoopMerge||o==SpvOpReturn||o==SpvOpUnreachable)return {};
            if(o==SpvOpSelectionMerge)merges.insert(v[1]);
            if(o==SpvOpLabel)merges.erase(v[1]);
            bool result,typed;
            SpvHasResultAndType(SpvOp(o),&result,&typed);
            if(o==SpvOpVariable)declared.insert(v[2]);
            else {
                if(result)defs.insert(v[typed?2:1]);
                for(size_t j=1;j<v.size();j++)if(declared.count(v[j]))locals.insert(v[j]);
            }
        }
        if(!merges.empty())return {};
        for(size_t i=barrier+1;i<end;i++){
            auto &v=code[i];
            for(size_t j=1;j<v.size();j++)
                if(defs.count(v[j]))return {};
                else if(locals.count(v[j]))live.insert(v[j]);
        }
    }
    U wrapper=l.fresh(),group=0;
    U scalar=l.u32(),vec=l.type(ins(SpvOpTypeVector,{0,scalar,3}));
    U boolean=l.type(ins(SpvOpTypeBool,{0}));
    Code priv,body,pre;
    auto variable=[&](U t){
        U id=l.fresh();
        priv.push_back(ins(SpvOpVariable,{l.pointer(t,SpvStorageClassPrivate),id,SpvStorageClassPrivate}));
        return id;
    };
    U phase=barrier?variable(boolean):0;
    U slice=live.empty()?0:variable(scalar);
    Map spill,mirror;
    for(U id:live){
        U array=l.fresh();
        l.extra.push_back(ins(SpvOpTypeArray,{array,types.at(id),l.index(parts)}));
        spill[id]=variable(array);
    }
    for(auto [id,kind]:built){
        switch(kind){
        case SpvBuiltInLocalInvocationIndex:
        case SpvBuiltInLocalInvocationId:
        case SpvBuiltInGlobalInvocationId:
            mirror[id]=variable(types.at(id));break;
        case SpvBuiltInWorkgroupId:group=id;break;
        case SpvBuiltInWorkgroupSize:
        case SpvBuiltInNumWorkgroups:break;
        default:return {};
        }
    }
    if(mirror.empty())return {};
    U ret=code[start][1];
    body.push_back(ins(SpvOpFunction,{ret,wrapper,0,code[start][4]}));
    body.push_back(ins(SpvOpLabel,{l.fresh()}));
    auto expr=[&](U o,U t,U x,U y){
        U id=l.fresh();body.push_back(ins(o,{t,id,x,y}));return id;
    };
    auto load=[&](U t,U p){
        U id=l.fresh();body.push_back(ins(SpvOpLoad,{t,id,p}));return id;
    };
    auto delta=[&](U n){
        U xyz[]={l.index(0),l.index(0),l.index(0)};
        xyz[axis]=l.index(n);
        U id=l.fresh();
        l.extra.push_back(ins(SpvOpConstantComposite,{vec,id,xyz[0],xyz[1],xyz[2]}));return id;
    };
    Map base;
    for(auto [id,dst]:mirror){
        base[id]=load(types.at(id),id);
        if(built[id]==SpvBuiltInGlobalInvocationId){
            U groupId;
            if(group)groupId=load(vec,group);
            else {
                U component=l.fresh();
                body.push_back(ins(SpvOpCompositeExtract,{scalar,component,base[id],axis}));
                U coord=expr(SpvOpUDiv,scalar,component,l.index(unit));
                U xyz[]={l.index(0),l.index(0),l.index(0)};
                xyz[axis]=coord;
                groupId=l.fresh();
                body.push_back(ins(SpvOpCompositeConstruct,{vec,groupId,xyz[0],xyz[1],xyz[2]}));
            }
            U off=expr(SpvOpIMul,vec,groupId,delta(logical-unit));
            base[id]=expr(SpvOpIAdd,vec,base[id],off);
        }
    }
    for(U step=0;step<=(barrier?1u:0u);step++){
        if(step)body.push_back(code[barrier]);
        if(phase){
            U id=l.fresh();
            l.extra.push_back(ins(step?SpvOpConstantFalse:SpvOpConstantTrue,{boolean,id}));
            body.push_back(ins(SpvOpStore,{phase,id}));
        }
        for(U k=0;k<parts;k++){
            if(slice)body.push_back(ins(SpvOpStore,{slice,l.index(k)}));
            for(auto [id,dst]:mirror){
                U shift=built[id]==SpvBuiltInLocalInvocationIndex?l.index(k*(threads/parts)):delta(k*unit);
                U value=expr(SpvOpIAdd,types[id],base[id],shift);
                body.push_back(ins(SpvOpStore,{dst,value}));
            }
            body.push_back(ins(SpvOpFunctionCall,{ret,l.fresh(),entry}));
        }
    }
    body.push_back(ins(SpvOpReturn,{}));body.push_back(ins(SpvOpFunctionEnd,{}));
    U merge=l.fresh(),prefix=l.fresh(),prior=code[start+1][1];
    Code app;
    for(size_t i=0;i<code.size();i++){
        auto &v=code[i];U o=op(v);
        if(o==SpvOpDecorate&&v[2]==SpvDecorationBuiltIn&&v[3]==SpvBuiltInWorkgroupSize)continue;
        if(o==SpvOpEntryPoint){
            v[2]=wrapper;
            for(auto &p:priv)v.push_back(p[2]);
            v[0]=U(v.size()<<16)|o;
        }
        if(o==SpvOpExecutionMode)v[1]=wrapper;
        if(i>=first&&(o==SpvOpAccessChain||o==SpvOpInBoundsAccessChain||o==SpvOpLoad)&&mirror.count(v[3])){
            v[3]=mirror.at(v[3]);
            if(o!=SpvOpLoad)v[1]=l.pointer(ptr.at(v[1]),SpvStorageClassPrivate);
        }
        if(i>=first&&o==SpvOpFunctionCall)
            for(size_t j=4;j<v.size();j++)if(mirror.count(v[j]))return {};
        if(barrier&&i>=begin&&i<barrier&&o==SpvOpLabel)prior=v[1];
        if(barrier&&i>=begin&&i<end&&o==SpvOpPhi){
            for(size_t j=4;j<v.size();j+=2){
                if(i>barrier&&v[j]==prior)v[j]=merge;
                else if(i<barrier&&v[j]==code[start+1][1])v[j]=prefix;
            }
        }
        if(barrier&&i==begin){
            U cond=l.fresh(),then=prefix;
            app.push_back(ins(SpvOpLoad,{boolean,cond,phase}));
            app.push_back(ins(SpvOpSelectionMerge,{merge,0}));
            app.push_back(ins(SpvOpBranchConditional,{cond,then,merge}));
            app.push_back(ins(SpvOpLabel,{then}));
        }
        if(barrier&&i==barrier){
            auto save=[&](bool restore){
                if(!slice)return;
                U index=l.fresh();
                app.push_back(ins(SpvOpLoad,{scalar,index,slice}));
                for(auto [id,storage]:spill){
                    U t=types[id],slot=l.fresh(),v=l.fresh();
                    app.push_back(ins(SpvOpAccessChain,{l.pointer(t,SpvStorageClassPrivate),slot,storage,index}));
                    app.push_back(ins(SpvOpLoad,{t,v,restore?slot:id}));
                    app.push_back(ins(SpvOpStore,{restore?id:slot,v}));
                }
            };
            save(false);
            app.push_back(ins(SpvOpReturn,{}));
            app.push_back(ins(SpvOpLabel,{merge}));
            save(true);
            continue;
        }
        (i<first?pre:app).push_back(v);
    }
    W out(words,words+5);out[3]=l.next;
    for(auto *p:{&pre,&l.extra,&priv,&app,&body})for(auto &v:*p)out.insert(out.end(),v.begin(),v.end());
    return out;
}

#ifdef COMMAND_QUERY_RELAY
// Speculative passes may compute different branches on misses. Suppress
// external stores and decline kernels with externally visible atomics or
// effects that cannot be replayed. Only use with trusted compute modules.
W gatherQuery(const U *words,size_t count,uint64_t address) {
    auto code=parse(words,count);
    Map pointer,types;
    W stripped(words,words+5);
    // Re-run the original candidate code on cached triangle events. A
    // newly gathered ray always has an empty traversal until the next pass.
    for(auto &v:code) {
        const U o=op(v);
        bool id=false,type=false;
        SpvHasResultAndType(SpvOp(o),&id,&type);
        if(id&&type)types[v[2]]=v[1];
        if(o==SpvOpTypePointer)pointer[v[1]]=v[2];
        if(o==SpvOpStore){
            auto i=types.find(v[1]);
            if(i==types.end()||!pointer.count(i->second))return {};
            U storage=pointer.at(i->second);
            if(storage==SpvStorageClassStorageBuffer||storage==SpvStorageClassPhysicalStorageBuffer||
               storage==SpvStorageClassUniform)continue;
            if(storage!=SpvStorageClassFunction&&storage!=SpvStorageClassPrivate&&storage!=SpvStorageClassWorkgroup)
                return {};
        }
        if(o==SpvOpImageWrite)continue;
        if(o==SpvOpAtomicIAdd){
            // Remove only dead-result counter increments. Check conservatively
            // for any function operand that might consume the old value.
            bool body=false;
            for(const auto &u:code){
                if(op(u)==SpvOpFunction)body=true;
                if(body && &u!=&v&&std::find(u.begin()+1,u.end(),v[2])!=u.end())return {};
                if(op(u)==SpvOpFunctionEnd)body=false;
            }
            continue;
        }
        if(o==SpvOpRayQueryGetIntersectionTriangleVertexPositionsKHR||
           (o>=SpvOpAtomicLoad&&o<=SpvOpAtomicXor)||o==SpvOpCopyMemory||o==SpvOpCopyMemorySized||
           o==SpvOpAtomicFlagTestAndSet||o==SpvOpAtomicFlagClear||o==SpvOpAtomicFAddEXT||
           o==SpvOpAtomicFMinEXT||o==SpvOpAtomicFMaxEXT)return {};
        stripped.insert(stripped.end(),v.begin(),v.end());
    }
    return lowerQuery(stripped.data(),stripped.size(),address);
}
#endif

// In lane mode, swap one local X bit with the low Y bit. Eight
// consecutive X-major invocations then cover a 4 by 2 footprint.
// The alternative moves whole workgroups. Both leave ragged edges safe.
// Only transform shaders whose entire logical launch identity is known.
W coherentQueries(const U *words, size_t count, QueryTile layout) {
    const bool vertical=layout==QueryTile::Vertical;
    const bool groups=layout==QueryTile::Groups||layout==QueryTile::Nested;
    Code code=parse(words,count);
    Link l{words[3]};
    U global=0, width=0, height=0, vector=0, entry=0, grid=0;
    Map pointers,components;
    bool query=false;
    for(auto &v:code) {
        U o=op(v);
        if(uniqueType(o))l.types[key(v)]=v[1];
        if(o==SpvOpRayQueryInitializeKHR)query=true;
        if(o==SpvOpEntryPoint){
            if(entry||v[1]!=SpvExecutionModelGLCompute)return {};
            entry=v[2];
        }
        if(o==SpvOpExecutionMode){
            if(v[2]!=SpvExecutionModeLocalSize||v.size()!=6||width)return {};
            width=v[3];height=v[4];
        }
        if(o==SpvOpExecutionModeId||o==SpvOpGroupDecorate||o==SpvOpGroupMemberDecorate||
           (o==SpvOpMemberDecorate&&v[3]==SpvDecorationBuiltIn)||
           (o==SpvOpCapability&&v[1]==SpvCapabilityGroups)||
           (o>=SpvOpGroupNonUniformElect&&o<=SpvOpGroupNonUniformQuadSwap))return {};
        // Exclude subgroup, derivative and cooperative extensions, including
        // vendor operations that do not declare core GroupNonUniform.
        if(o==SpvOpCapability && v[1]>=SpvCapabilitySubgroupDispatch &&
           v[1]!=SpvCapabilityRayQueryKHR && v[1]!=SpvCapabilityPhysicalStorageBufferAddresses &&
           !(v[1]>=SpvCapabilityShaderNonUniform && v[1]<=SpvCapabilityStorageTexelBufferArrayNonUniformIndexing))
            return {};
        if(o==SpvOpDecorate&&v[2]==SpvDecorationBuiltIn){
            switch(v[3]){
            case SpvBuiltInGlobalInvocationId:if(global)return {};global=v[1];break;
            case SpvBuiltInWorkgroupId:if(groups)return {};break;
            case SpvBuiltInNumWorkgroups:grid=v[1];break;
            case SpvBuiltInWorkgroupSize:components[v[1]]=0;break;
            default:return {};
            }
        }
        if(o==SpvOpTypePointer&&v[2]==SpvStorageClassInput)pointers[v[1]]=v[3];
        if(o==SpvOpVariable&&v[2]==global&&pointers.count(v[1]))vector=pointers[v[1]];
        if((o==SpvOpSpecConstantComposite||o==SpvOpSpecConstantOp)&&components.count(v[2]))return {};
    }
    if(!entry||!query||!vector||!width||!height||width%8||height%2)return {};
    if(vertical&&height%4)return {};
    U scalar=l.u32();
    if(vector!=l.type(ins(SpvOpTypeVector,{0,scalar,3})))return {};
    if(groups){
        // Swap bit 2 of the workgroup X with bit 0 of workgroup Y.
        // Whole workgroups move together so the lane neighborhoods and
        // the ordering inside each subgroup are unchanged.
        if((width&(width-1))||(height&(height-1)))return {};
        if(!grid){
            grid=l.fresh();
            for(auto &v:code)if(op(v)==SpvOpEntryPoint){
                v.push_back(grid);v[0]+=1u<<16;
            }
            auto at=std::find_if(code.begin(),code.end(),[](const W &v){return op(v)==SpvOpDecorate;});
            if(at==code.end())return {};
            code.insert(at,ins(SpvOpDecorate,{grid,SpvDecorationBuiltIn,SpvBuiltInNumWorkgroups}));
            l.extra.push_back(ins(SpvOpVariable,{l.pointer(vector,SpvStorageClassInput),grid,SpvStorageClassInput}));
        }
    }
    Code body;
    Map fields;
    size_t first=0;
    bool mapped=false;
    for(auto &v:code){
        U o=op(v);
        if(o==SpvOpFunction&&!first)first=body.size();
        if(!first){body.push_back(v);continue;}
        if((o==SpvOpAccessChain||o==SpvOpInBoundsAccessChain)&&v[3]==global&&v.size()==5){
            fields[v[2]]=v[4];
            body.push_back(v);
            continue;
        }
        if(o==SpvOpLoad&&(v[3]==global||fields.count(v[3]))){
            if(v.size()!=4)return {};
            auto expr=[&](U op,U a,U b){
                U id=l.fresh();body.push_back(ins(op,{scalar,id,a,b}));return id;
            };
            U raw=l.fresh();
            body.push_back(ins(SpvOpLoad,{vector,raw,global}));
            U x=expr(SpvOpCompositeExtract,raw,0), y=expr(SpvOpCompositeExtract,raw,1);
            U sx=2,sy=0,swap=0;
            if(groups){
                for(U i=width;i>1;i>>=1)++sx;
                for(U i=height;i>1;i>>=1)++sy;
                U dims=l.fresh();
                body.push_back(ins(SpvOpLoad,{vector,dims,grid}));
                U test=l.type(ins(SpvOpTypeBool,{0}));
                auto less=[&](U a,U b){
                    U id=l.fresh();body.push_back(ins(SpvOpULessThan,{test,id,a,b}));return id;
                };
                // Both ends of the XOR permutation must be in range.
                // Odd rows and partial strips stay in linear order.
                U lastX=expr(SpvOpBitwiseOr,expr(SpvOpShiftRightLogical,x,l.index(sx-2)),l.index(7));
                U lastY=expr(SpvOpBitwiseOr,expr(SpvOpShiftRightLogical,y,l.index(sy)),l.index(1));
                U okX=less(lastX,expr(SpvOpCompositeExtract,dims,0));
                U okY=less(lastY,expr(SpvOpCompositeExtract,dims,1));
                U full=l.fresh();
                body.push_back(ins(SpvOpLogicalAnd,{test,full,okX,okY}));
                U delta=expr(SpvOpBitwiseXor,expr(SpvOpShiftRightLogical,x,l.index(sx)),
                             expr(SpvOpShiftRightLogical,y,l.index(sy)));
                U bit=expr(SpvOpBitwiseAnd,delta,l.index(1));
                swap=l.fresh();
                body.push_back(ins(SpvOpSelect,{scalar,swap,full,bit,l.index(0)}));
            }else{
                // Exchange one bit for a 4x2 patch or two for 2x4. Each
                // permutation is its own inverse and keeps every invocation
                // in its workgroup, including through a padded dispatch.
                sx=vertical?1u:2u;
                swap=expr(SpvOpBitwiseAnd,expr(SpvOpBitwiseXor,
                    expr(SpvOpShiftRightLogical,x,l.index(sx)),y),l.index(vertical?3:1));
            }
            U dx=expr(SpvOpShiftLeftLogical,swap,l.index(sx));
            U dy=sy?expr(SpvOpShiftLeftLogical,swap,l.index(sy)):swap;
            if(layout==QueryTile::Nested){
                // The group swap touches only bits above the local ID.
                // A second, disjoint 4x2 lane swap remains valid even when
                // an incomplete strip makes the group permutation identity.
                U bit=expr(SpvOpBitwiseAnd,expr(SpvOpBitwiseXor,
                    expr(SpvOpShiftRightLogical,x,l.index(2)),y),l.index(1));
                dx=expr(SpvOpBitwiseOr,dx,expr(SpvOpShiftLeftLogical,bit,l.index(2)));
                dy=expr(SpvOpBitwiseOr,dy,bit);
            }
            U nx=expr(SpvOpBitwiseXor,x,dx);
            U ny=expr(SpvOpBitwiseXor,y,dy);
            U z=expr(SpvOpCompositeExtract,raw,2), coord=v[3]==global?v[2]:l.fresh();
            body.push_back(ins(SpvOpCompositeConstruct,{vector,coord,nx,ny,z}));
            if(v[3]!=global)body.push_back(ins(SpvOpVectorExtractDynamic,{scalar,v[2],coord,fields.at(v[3])}));
            mapped=true;
            continue;
        }
        // Pointer aliasing or an unrecognized way of reading an ID. A
        // literal matching an input ID can only disable the optimization.
        for(size_t j=1;j<v.size();j++)if(v[j]==global||fields.count(v[j]))return {};
        body.push_back(v);
    }
    if(!mapped||!first||l.next>=4194304)return {};
    body.insert(body.begin()+first,l.extra.begin(),l.extra.end());
    W out(words,words+5);out[3]=l.next;
    for(auto &v:body)out.insert(out.end(),v.begin(),v.end());
    return out;
}

W stabilizeGroups(const U *words,size_t count) {
    auto safe=guardShared(words,count);
    auto split=safe.empty()?foldGroups(words,count):foldGroups(safe.data(),safe.size());
    return split.empty()?std::move(safe):std::move(split);
}
#ifdef COMMAND_LOWER_TOOL
#include <fstream>
#include <iostream>
int main(int argc,char **argv) try {
    if(argc<3)return 2;
    std::ifstream f(argv[1],std::ios::binary|std::ios::ate);
    if(!f||f.tellg()<20)return 2;
    W w(size_t(f.tellg())/4);
    if(!f.seekg(0).read((char*)w.data(),w.size()*4))return 2;
    const std::string mode=argc==4?argv[3]:"";
    const bool history=mode=="temporal"||mode=="both"||mode=="group-history";
    if(history)argc=3;
    bool groups=mode=="groups"||mode=="group-history";
    if(mode=="coherent"||mode=="both"||mode=="vertical"||mode=="nested"||groups){
        auto mapped=coherentQueries(w.data(),w.size(),mode=="nested"?QueryTile::Nested:
            groups?QueryTile::Groups:mode=="vertical"?QueryTile::Vertical:QueryTile::Lanes);
        if(!mapped.empty())w.swap(mapped);
        argc=3;
    }
#ifdef COMMAND_QUERY_RELAY
    W out=argc==4&&std::string(argv[3])=="gather"?gatherQuery(w.data(),w.size(),0x100002000ull):
#else
    W out=
#endif
        argc==4&&std::string(argv[3])=="fold"?stabilizeGroups(w.data(),w.size()):lowerQuery(w.data(),w.size(),argc==4?0x100002000ull:0,nullptr,false,history?0x100002000ull:0);
    std::ofstream sink(argv[2],std::ios::binary);
    return out.empty()||!sink.write((char*)out.data(),out.size()*4);
} catch(const std::exception &e) {std::cerr<<e.what()<<'\n';return 1;}
#endif

#ifdef COMMAND_DESCRIPTOR_PAGES
#include "page_lower.h"
#endif
