// SPDX-License-Identifier: MIT
// Offline classification. Deliberately does not generate wrappers.
#include <libxml/parser.h>
#include <algorithm>
#include <cctype>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>
using namespace std;
using Node = xmlNode*;
static bool tag(Node n,const char *s) {
    return n && n->type==XML_ELEMENT_NODE && xmlStrEqual(n->name,BAD_CAST s);
}
static Node child(Node n,const char *s){
    for(Node p=n?n->children:nullptr;p;p=p->next)if(tag(p,s))return p;
    return nullptr;
}
static string own(xmlChar *x){
    if(!x)throw runtime_error("missing field");
    string s(reinterpret_cast<const char*>(x));
    xmlFree(x);
    return s;
}
static string decl(Node n) {
    string s;
    for(Node p=n->children;p;p=p->next){
        if(tag(p,"name"))continue;
        if(p->type!=XML_TEXT_NODE&&!tag(p,"ptype"))throw runtime_error("unexpected type");
        s+=own(xmlNodeGetContent(p));
    }
    // Normalize whitespace, keeping token boundaries.
    string out;
    bool space=false;
    for(unsigned char c:s){
        if(isspace(c)){space=true;continue;}
        if(space&&!out.empty()&&isalnum(c)&&isalnum(static_cast<unsigned char>(out.back())))out+=' ';
        out+=c;space=false;
    }
    return out;
}
struct Entry{string alias;vector<string> sig;};
static bool complex_type(const string &d) {
    return count(d.begin(),d.end(),'*')>1||d.find("PROC")!=string::npos||
           d.find("sync")!=string::npos||d.find("struct")!=string::npos||d.find('[')!=string::npos;
}
using Registry=map<string,Entry>;
static string classify(const Registry &reg,const set<string>& invokers,const string& name) {
    if(invokers.count(name))return "already-listed";
    if(!reg.count(name))return "outside-gl-xml";
    const auto &e=reg.at(name);
    if(e.alias.empty())return "no-direct-alias";
    if(!reg.count(e.alias)||!invokers.count(e.alias))return "target-unavailable";
    if(any_of(e.sig.begin(),e.sig.end(),complex_type))return "manual-review";
    if(e.sig!=reg.at(e.alias).sig)return "prototype-differs";
    return "matching-declaration";
}
int main(int argc,char**argv) try {
    if(argc!=4)return 64;
    Registry reg;
    auto *doc=xmlReadFile(argv[1],nullptr,XML_PARSE_NONET);
    if(!doc)return 65;
    auto commands=child(xmlDocGetRootElement(doc),"commands");
    if(!commands)return 65;
    for(Node p=commands->children;p;p=p->next){
        if(!tag(p,"command"))continue;
        Node proto=child(p,"proto");
        if(!proto||!child(proto,"name"))return 65;
        Entry e;
        e.sig.push_back(decl(proto));
        for(Node q=p->children;q;q=q->next){
            if(tag(q,"param"))e.sig.push_back(decl(q));
            if(tag(q,"alias"))e.alias=own(xmlGetProp(q,BAD_CAST "name"));
        }
        if(!reg.emplace(own(xmlNodeGetContent(child(proto,"name"))),e).second)return 65;
    }
    xmlFreeDoc(doc);
    ifstream gen(argv[2]),warn(argv[3]);
    if(!gen||!warn)return 66;
    set<string> invokers,names;
    string line;
    bool in=false;
    while(getline(gen,line)){
        if(line.rfind("#define FOREACH_internal_SYMBOL(EXPAND)",0)==0){in=true;continue;}
        if(!in)continue;
        if(line.rfind("  EXPAND(",0)!=0)break;
        auto c=line.find(',');
        if(c==string::npos)return 65;
        invokers.insert(line.substr(9,c-9));
        if(line.back()!='\\')break;
    }
    if(!invokers.count("glBindVertexArray")||!invokers.count("glGetString")||gen.bad())return 65;
    map<string,unsigned> counts;
    while(getline(warn,line)){
        if(line.rfind("gl",0)!=0 || line.size()>160 || !all_of(line.begin(),line.end(),[](unsigned char c){return isalnum(c)||c=='_';})||!names.insert(line).second)return 65;
        const string category=classify(reg,invokers,line);
        ++counts[category];
        cout<<line<<'\t'<<category<<'\t'<<(reg.count(line)?reg.at(line).alias:"")<<'\n';
    }
    if(warn.bad()||names.empty()||counts.count("already-listed"))return 65;
    cerr<<"registry="<<reg.size()<<" invokers="<<invokers.size()<<" missing="<<names.size()<<'\n';
    for(auto &c:counts)cerr<<c.first<<'='<<c.second<<'\n';
    return 0;
} catch(const exception &e) {cerr<<e.what()<<'\n';return 65;}
