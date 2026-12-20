// SPDX-License-Identifier: MIT
// Independent comparison of per-submit application allocation identities.
#include <array>
#include <charconv>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using std::string;
using std::to_string;
using Lines = std::vector<string>;
struct Mismatch : std::runtime_error { using std::runtime_error::runtime_error; };
static void expect(bool pass, size_t line) {
    if (!pass) throw Mismatch("mismatch at line " + to_string(line));
}

struct Cursor {
    std::string_view text;
    size_t line;
    void eat(std::string_view field) {
        expect(text.substr(0, field.size()) == field, line);
        text.remove_prefix(field.size());
    }
    uint32_t handle() {
        uint32_t n = 0;
        expect(!text.empty() && text.front() != '0', line);
        const auto end = text.data() + text.size();
        const auto parsed = std::from_chars(text.data(), end, n);
        expect(parsed.ec == std::errc{} && n != 0, line);
        text.remove_prefix(parsed.ptr - text.data());
        return n;
    }
    uint32_t allocation() {
        eat("RES_ALLOC ");
        const auto n = handle();
        eat(" address=0");
        expect(text.empty(), line);
        return n;
    }
};

struct Count {unsigned missing[5]{}, draws=0, changes=0, copies=0, indirect=0, reuse=0, tables=0, neighbors=0;};

Count verify(const Lines &rows, bool repaired, bool indexed, bool distinct, bool describe=false) {
    size_t at=0;
    auto take=[&]() -> const string& {
        expect(at<rows.size(),at+1);
        return rows[at++];
    };
    Count totals;
    // The pool observer also sees one internal set before the first case.
    if(distinct) {
        Cursor internal{take(),at};
        internal.eat("RES_POOL ");
        internal.handle();
        expect(internal.text.empty(),at);
    }
    for(unsigned k=0;k<5;++k) for(unsigned mask=0;mask<4;++mask) for(unsigned len=0;len<=3;++len) {
        expect(take()=="CASE "+to_string(k)+" "+to_string(mask)+" "+to_string(len),at+1);
        std::array<uint32_t,7> id{};
        for(unsigned j=0;j<6;++j) id[j]=Cursor{take(),at}.allocation();
        std::set<uint32_t> first(id.begin(),id.begin()+6);
        expect(first.size()==6,at);
        std::array<uint32_t,2> neighbor{},pool{};
        if(distinct) {
            for(auto &v:neighbor) {
                v=Cursor{take(),at}.allocation();
                expect(first.insert(v).second,at);
            }
            for(auto &v:pool) {
                Cursor info{take(),at};
                info.eat("RES_POOL ");
                v=info.handle();
                expect(info.text.empty() && first.insert(v).second,at);
            }
        }
        id[6]=Cursor{take(),at}.allocation();
        first.erase(id[3]);
        expect(first.insert(id[6]).second,at);
        totals.reuse+=id[3]==id[6];
        const bool bindless = k==0 || mask!=0 || len!=0;
        uint32_t table=0;
        for(unsigned pass=1;pass<=2;++pass) for(unsigned path=0;path<2;++path) {
            if(indexed && bindless) {
                Cursor marker{take(),at};
                marker.eat("RES_TABLE ");
                const auto handle=marker.handle();
                marker.eat(" 1");
                expect(marker.text.empty() && (!table || table==handle),at);
                if(distinct) expect(handle==pool[0],at);
                for(auto allocation:id) expect(handle!=allocation,at);
                table=handle;
                ++totals.tables;
            }
            Cursor line{take(),at};
            if(path) {
                line.eat("RES_INDIRECT ");
                expect(line.handle()==id[5],at);
                ++totals.indirect;
            } else line.eat("RES_CSD");
            std::set<uint32_t> handles;
            while(!line.text.empty()) {
                line.eat(" ");
                expect(handles.insert(line.handle()).second,at);
            }
            unsigned chosen=(mask&1)?pass:0;
            if(table) expect(handles.count(table)==1,at);
            expect(handles.count(id[4])==1,at);
            expect(!handles.count(id[3]) && !handles.count(id[5]) && !handles.count(id[6]),at);
            for(unsigned j=0;j<3;++j) if(j!=chosen) expect(!handles.count(id[j]),at);
            const bool missing=!handles.count(id[chosen]);
            const unsigned aux = k>=3 && mask==0 && len==0 ? 2u : 3u;
            unsigned extra=0;
            if(distinct) {
                expect(!handles.count(pool[1]),at);
                if(k<3 || bindless) expect(handles.count(pool[0])==1,at);
                extra=(mask&2)?0:(len?len:3)-1;
                for(unsigned j=0;j<2;++j) expect(handles.count(neighbor[j])==unsigned(j<extra),at);
                totals.neighbors+=extra;
            }
            expect(handles.size()==aux+2u+extra-unsigned(missing),at);
            if (describe) {
                std::cout<<k<<' '<<mask<<' '<<len<<' '<<pass<<' '<<path<<" missing="<<missing
                         <<" others="<<handles.size()-2+missing<<'\n';
            } else expect(missing==(!repaired && bindless),at);
            totals.missing[k]+=missing;
            totals.changes+=chosen==1;
            totals.copies+=chosen==2;
            ++totals.draws;
        }
        expect(take()=="END",at);
    }
    expect(take()=="MOCK_COMPLETE" && at==rows.size(),at);
    return totals;
}
int main(int argc,char **argv) try {
    if(argc!=3) return 2;
    const string mode=argv[1];
    const bool distinct=mode=="distinct";
    const bool indexed=mode=="indexed" || distinct;
    const bool repaired=indexed || mode=="fixed";
    if(!repaired && mode!="control" && mode!="describe")return 2;
    std::ifstream f(argv[2]);
    Lines rows;
    for(string row;getline(f,row);) {
        expect(!f.eof(), rows.size()+1);
        rows.push_back(row);
    }
    expect(f.eof() && !f.bad(),0);
    const auto totals=verify(rows,repaired,indexed,distinct,mode=="describe");
    unsigned rejected=0;
    if(repaired) {
        auto bad=[&](size_t i,string replace){
            std::swap(rows.at(i),replace);
            try {verify(rows,true,indexed,distinct);} catch(const Mismatch&) {
                ++rejected;
                std::swap(rows.at(i),replace);
                return;
            }
            throw std::runtime_error("accepted modified row "+to_string(i));
        };
        if(indexed) {
            for(size_t i=0;i<rows.size();++i) {
                if(rows[i].find("RES_TABLE ")!=0) continue;
                Cursor marker{rows[i],i+1};
                marker.eat("RES_TABLE ");
                auto token=" "+to_string(marker.handle());
                bad(i,"RES_TABLE 0 1");
                bad(i,rows[i]+"0");
                bad(i,"RES_TABLE 4294967295 1");
                bad(i,rows[i+1]);
                if(!distinct) continue;
                auto line=rows.at(i+1)+" ";
                auto pos=line.find(token+" ");
                expect(pos!=string::npos,i+2);
                line.replace(pos,token.size()," 4294967295");
                line.pop_back();
                bad(i+1,line);
            }
            expect(totals.tables==304 && rejected==(distinct?1520u:1216u),0);
            if(distinct) {
                expect(totals.neighbors==200,0);
                for(size_t i=0;i<rows.size();++i) {
                    if(rows[i].find("CASE ")!=0) continue;
                    bad(i+9,rows[i+10]);
                    bad(i+7,rows[i+8]);
                    for(size_t j=i+12;rows.at(j)!="END";++j) {
                        if(rows[j].find("RES_TABLE ")==0) continue;
                        for(size_t offset:{7u,8u}) {
                            const auto id=Cursor{rows.at(i+offset),i+offset+1}.allocation();
                            auto line=rows[j]+" ";
                            const auto token=" "+to_string(id);
                            const auto pos=line.find(token+" ");
                            if(pos==string::npos) continue;
                            line.replace(pos,token.size()," 4294967295");
                            line.pop_back();
                            bad(j,line);
                        }
                    }
                }
                expect(rejected==1880,0);
            }
        } else for(size_t i=0;i+13<rows.size();i+=13) {
            const auto wrong=Cursor{rows[i+7],i+8}.allocation();
            for(unsigned j=8;j<=11;++j) {
                bad(i+j,rows[i+j]+" "+to_string(wrong));
                bad(i+j,rows[i+(j%2?8:9)]);
                bad(i+j,rows[i+j]+" 0");
            }
            bad(i+1,rows[i+2]);
        }
    }
    std::cout<<"mode="<<mode<<" dispatches="<<totals.draws<<" indirect="<<totals.indirect
             <<" changed="<<totals.changes<<" copied="<<totals.copies<<" reused_name="<<totals.reuse<<" missing=";
    for(auto v:totals.missing) std::cout<<v<<' ';
    if(indexed) std::cout<<"tables="<<totals.tables<<' ';
    if(distinct) std::cout<<"adjacent="<<totals.neighbors<<' ';
    std::cout<<"refused="<<rejected<<'\n';
} catch (const std::exception &e) {std::cerr<<e.what()<<'\n';return 1;}
