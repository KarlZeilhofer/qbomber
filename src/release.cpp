#include "release.hpp"
#include <algorithm>
#include <zlib.h>
#include <cstdio>
#include <fstream>
#include <stdexcept>
#include <string_view>

namespace qb {
namespace {
// Assemble both downloads from a fixed release file list. An installed copy
// can host the same files again without nesting packages inside packages.
using namespace std::literals;
std::string load(const std::filesystem::path& path) {
    std::ifstream in(path,std::ios::binary|std::ios::ate);
    auto n=in.tellg();
    if (n<0 || n>64*1024*1024) throw std::runtime_error("Missing or oversized release file");
    std::string data(static_cast<size_t>(n),'\0');
    in.seekg(0);
    if (!in.read(data.data(),n)) throw std::runtime_error("Cannot read release file");
    return data;
}
std::string compressData(const std::string& data,bool gzip) {
    z_stream z{};
    if (deflateInit2(&z,2,Z_DEFLATED,gzip?31:-15,8,Z_DEFAULT_STRATEGY)!=Z_OK)
        throw std::runtime_error("Cannot initialize compression");
    struct Cleanup { z_stream* z; ~Cleanup(){deflateEnd(z);} } cleanup{&z};
    std::string out(deflateBound(&z,data.size()),'\0');
    z.next_in=(Bytef*)data.data();
    z.avail_in=data.size();
    z.next_out=reinterpret_cast<Bytef*>(out.data());
    z.avail_out=out.size();
    if (deflate(&z,Z_FINISH)!=Z_STREAM_END) throw std::runtime_error("Compression failed");
    out.resize(z.total_out);
    return out;
}
void u16(std::string& s,unsigned x) { s+=char(x); s+=char(x>>8); }
void u32(std::string& s,unsigned x) { u16(s,x); u16(s,x>>16); }
struct Zip {
    std::string bytes,directory;
    unsigned count{};
    void add(std::string name,const std::string& data) {
        auto body=compressData(data,false);
        auto offset=bytes.size();
        std::string entry;
        u16(entry,20); u16(entry,0); u16(entry,8); u16(entry,0); u16(entry,33);
        u32(entry,crc32(0,reinterpret_cast<const Bytef*>(data.data()),data.size()));
        u32(entry,body.size()); u32(entry,data.size()); u16(entry,name.size()); u16(entry,0);
        u32(bytes,0x04034b50); bytes+=entry; bytes+=name; bytes+=body;
        u32(directory,0x02014b50); u16(directory,20); directory+=entry;
        directory.append(10,'\0'); u32(directory,offset); directory+=name;
        ++count;
    }
    std::string finish() {
        auto offset=bytes.size();
        bytes+=directory;
        u32(bytes,0x06054b50); u32(bytes,0); u16(bytes,count); u16(bytes,count);
        u32(bytes,directory.size()); u32(bytes,offset); u16(bytes,0);
        return std::move(bytes);
    }
};
struct Tar {
    std::string bytes;
    void add(const std::string& name,const std::string& data,bool executable=false) {
        char h[512]{};
        if (name.size()>=100) throw std::runtime_error("Release path too long");
        bool directory=name.ends_with("/");
        name.copy(h,name.size());
        std::snprintf(h+100,8,"%07o",(executable || directory)?0755:0644);
        for (auto off:{108,116,136}) std::snprintf(h+off,8,"%07o",0);
        std::snprintf(h+124,12,"%011o",unsigned(data.size()));
        std::fill_n(h+148,8,' '); h[156]=directory?'5':'0';
        std::copy_n("ustar\00000",8,h+257);
        unsigned sum=0;
        for (unsigned char c:h) sum+=c;
        std::snprintf(h+148,7,"%06o",sum);
        bytes.append(h,512); bytes+=data;
        bytes.resize((bytes.size()+511)/512*512);
    }
    std::string finish() { bytes.append(1024,'\0'); return compressData(bytes,true); }
};
void ar(std::string& out,const char* name,const std::string& data) {
    char h[61];
    std::snprintf(h,sizeof(h),"%-16s%-12u%-6u%-6u%-8s%-10u`\n",name,0u,0u,0u,"100644",unsigned(data.size()));
    out.append(h,60); out+=data;
    if (data.size()%2) out+='\n';
}
}
std::string releasePackage(const std::filesystem::path& base,bool windows) {
    Zip zip;
    Tar tar;
    if (!windows) {
        for (auto dir:{"./","./opt/","./opt/qbomber/","./opt/qbomber/assets/","./opt/qbomber/web/",
                       "./usr/","./usr/bin/","./usr/share/","./usr/share/applications/","./usr/share/icons/",
                       "./usr/share/icons/hicolor/","./usr/share/icons/hicolor/scalable/",
                       "./usr/share/icons/hicolor/scalable/apps/"}) tar.add(dir,"");
    }
    auto add=[&](const std::string& path) {
        auto data=load(base/path);
        if (windows) zip.add("QBomber-" QB_VERSION "-Windows/"+path,data);
        else tar.add("./opt/qbomber/"+path,data,path=="qbomber");
    };
    for (auto name:assetNames) add("assets/"s+name);
    for (auto name:{"qbomber","qbomber.exe","SDL2.dll","LICENSE","README.md","CivetWeb-LICENSE.md",
                    "web/qbomber.js","web/qbomber.wasm","web/qbomber.svg","web/play.html","web/index.html",
                    "web/qbomber.desktop","web/control","web/zlib-LICENSE.txt"}) add(name);
    if (windows) return zip.finish();
    tar.add("./usr/bin/qbomber","#!/bin/sh\nexec /opt/qbomber/qbomber \"$@\"\n",true);
    tar.add("./usr/share/applications/qbomber.desktop",load(base/"web/qbomber.desktop"));
    tar.add("./usr/share/icons/hicolor/scalable/apps/qbomber.svg",load(base/"web/qbomber.svg"));
    Tar control;
    control.add("./control",load(base/"web/control"));
    std::string deb="!<arch>\n";
    ar(deb,"debian-binary","2.0\n");
    ar(deb,"control.tar.gz",control.finish());
    ar(deb,"data.tar.gz",tar.finish());
    return deb;
}
}
