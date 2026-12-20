// SPDX-License-Identifier: MIT
// Independent comparison of per-submit application allocation identities.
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

#include <array>
#include <sstream>
struct Count {unsigned missing[5]{}, draws=0, changes=0, copies=0, indirect=0, reuse=0;};

Count verify(const Lines &rows, bool repaired, bool describe=false) {
    size_t at=0;
    auto take=[&]() -> const string& {
        expect(at<rows.size(),at+1);
        return rows[at++];
    };
    Count totals;
    for(unsigned k=0;k<5;++k) for(unsigned mask=0;mask<4;++mask) for(unsigned len=0;len<=3;++len) {
        expect(take()=="CASE "+to_string(k)+" "+to_string(mask)+" "+to_string(len),at+1);
        std::array<uint32_t,7> id{};
        for(auto &v:id) v=Cursor{take(),at}.allocation();
        std::set<uint32_t> first(id.begin(),id.begin()+6);
        expect(first.size()==6,at);
        first.erase(id[3]);
        expect(first.insert(id[6]).second,at);
        totals.reuse+=id[3]==id[6];
        for(unsigned pass=1;pass<=2;++pass) for(unsigned path=0;path<2;++path) {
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
            expect(handles.count(id[4])==1,at);
            expect(!handles.count(id[5]) && !handles.count(id[6]),at);
            for(unsigned j=0;j<3;++j) if(j!=chosen) expect(!handles.count(id[j]),at);
            const bool missing=!handles.count(id[chosen]);
            if (describe) {
                std::cout<<k<<' '<<mask<<' '<<len<<' '<<pass<<' '<<path<<" missing="<<missing
                         <<" others="<<handles.size()-2+missing<<'\n';
            } else expect(missing==(!repaired && (mask!=0 || len!=0)),at);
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
    if(mode!="fixed" && mode!="control" && mode!="describe")return 2;
    std::ifstream f(argv[2]);
    Lines rows;
    for(string row;getline(f,row);)rows.push_back(row);
    expect(f.eof() && !f.bad(),0);
    const auto totals=verify(rows,mode=="fixed",mode=="describe");
    unsigned rejected=0;
    if(mode=="fixed") {
        auto bad=[&](size_t i,string replace){
            std::swap(rows.at(i),replace);
            try {verify(rows,true);} catch(const Mismatch&) {
                ++rejected;
                std::swap(rows.at(i),replace);
                return;
            }
            throw std::runtime_error("accepted modified row "+to_string(i));
        };
        for(size_t i=0;i+13<rows.size();i+=13) {
            const auto wrong=Cursor{rows[i+7],i+8}.allocation();
            for(unsigned j=8;j<=11;++j) {
                bad(i+j,rows[i+j]+" "+to_string(wrong));
                bad(i+j,rows[i+(j==8?9:8)]);
                bad(i+j,rows[i+j]+" 0");
            }
            bad(i+1,rows[i+2]);
        }
    }
    std::cout<<"mode="<<mode<<" dispatches="<<totals.draws<<" indirect="<<totals.indirect
             <<" changed="<<totals.changes<<" copied="<<totals.copies<<" reused_name="<<totals.reuse<<" missing=";
    for(auto v:totals.missing) std::cout<<v<<' ';
    std::cout<<"refused="<<rejected<<'\n';
} catch (const std::exception &e) {std::cerr<<e.what()<<'\n';return 1;}
