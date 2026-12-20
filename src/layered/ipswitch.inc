// SPDX-License-Identifier: GPL-2.0-or-later
// Convert the hex-record subset during import. A patch is never executed
// or partially published on an unknown directive or a truncated read.
namespace {
constexpr size_t TextLimit=512*1024, LineLimit=8192;
int nibble(unsigned char c) {
    if(c>='0' && c<='9') return c-'0';
    if(c>='a' && c<='f') return c-'a'+10;
    if(c>='A' && c<='F') return c-'A'+10;
    return -1;
}
bool text_number(const string &digits,unsigned base,uint32_t &value) {
    if(digits.empty()) return false;
    value=0;
    for(unsigned char c:digits) {
        const int n=nibble(c);
        if(n<0 || (unsigned)n>=base || value>(UINT32_MAX-n)/base) return false;
        value=value*base+n;
    }
    return true;
}
bool convert_ipswitch(const string &path,string &name,std::vector<unsigned char> &out,unsigned &line_no) {
    struct stat st{};
    if(lstat(path.c_str(),&st) || !S_ISREG(st.st_mode) || st.st_size<=0 || (uint64_t)st.st_size>TextLimit) return false;
    FILE *f=std::fopen(path.c_str(),"rb");
    if(!f) return false;
    string src((size_t)st.st_size,'\0');
    bool ok=std::fread(src.data(),1,src.size(),f)==src.size() && std::fgetc(f)==EOF && !std::ferror(f);
    if(std::fclose(f) || !ok || src.find('\0')!=string::npos) return false;
    size_t i=src.compare(0,3,"\xef\xbb\xbf")?0:3;
    int64_t shift=0;
    bool enabled=false,section=false,wide=false;
    string build;
    struct Record {uint32_t offset;size_t start;unsigned length;};
    std::vector<Record> items;
    std::vector<unsigned char> data;
    for(;i<src.size();) {
        ++line_no;
        const auto end=src.find('\n',i);
        if((end==string::npos?src.size():end)-i>LineLimit) return false;
        auto line=src.substr(i,end-i);
        i=end==string::npos?src.size():end+1;
        auto comment=line.find("//");
        if(comment!=string::npos) line.resize(comment);
        auto first=line.find_first_not_of(" \t\r");
        if(first==string::npos || line[first]=='#') continue;
        line=line.substr(first,line.find_last_not_of(" \t\r")-first+1);
        if(build.empty()) {
            if(line.compare(0,8,"@nsobid-")) return false;
            build=fold(line.substr(8));
            if(build.size()<16 || build.size()>64 || build.size()%2 ||
               build.find_first_not_of("0123456789abcdef")!=string::npos || build.find_first_not_of('0')==string::npos) return false;
            continue;
        }
        if(line=="@stop") break;
        if(line=="@enabled" || line=="@disabled") {section=true;enabled=line=="@enabled";continue;}
        if(line=="@flag print_values") continue;
        const string prefix="@flag offset_shift ";
        if(!line.compare(0,prefix.size(),prefix)) {
            string arg=line.substr(prefix.size());
            bool minus=!arg.empty() && arg.front()=='-';
            if(minus || (!arg.empty() && arg.front()=='+')) arg.erase(0,1);
            bool hex=arg.size()>2 && arg[0]=='0' && (arg[1]=='x'||arg[1]=='X');
            uint32_t n=0;
            if(!text_number(hex?arg.substr(2):arg,hex?16:10,n)) return false;
            shift=minus?-(int64_t)n:(int64_t)n;
            continue;
        }
        uint32_t raw=0;
        if(!section || line.find_first_of(" \t")!=8 || !text_number(line.substr(0,8),16,raw)) return false;
        const int64_t at=raw+shift;
        const size_t start=data.size();
        for(size_t j=8;j<line.size();++j) {
            if(line[j]==' ' || line[j]=='\t') continue;
            const int a=nibble(line[j]);
            if(a<0 || ++j==line.size()) return false;
            const int b=nibble(line[j]);
            if(b<0) return false;
            if(enabled) data.push_back((unsigned char)(a*16+b));
        }
        if(!enabled) continue;
        const size_t len=data.size()-start;
        if(!len || len>65535 || at<256 || at>UINT32_MAX || (uint64_t)at+len>UINT64_C(0x100000000) ||
           at==0x45454f46 || items.size()>=MaxRecords) return false;
        wide|=at==0x454f46 || at+len>0x1000000;
        items.push_back({(uint32_t)at,start,(unsigned)len});
    }
    if(items.empty()) return false;
    const auto put=[&](uint32_t n,int count){while(count--)out.push_back((unsigned char)(n>>(8*count)));};
    const char *head=wide?"IPS32":"PATCH",*tail=wide?"EEOF":"EOF";
    out.assign(head,head+5);
    for(const auto &item:items) {
        put(item.offset,wide?4:3);put(item.length,2);
        out.insert(out.end(),data.begin()+item.start,data.begin()+item.start+item.length);
    }
    out.insert(out.end(),tail,tail+(wide?4:3));
    name=build+(wide?".ips32":".ips");
    return true;
}
}
