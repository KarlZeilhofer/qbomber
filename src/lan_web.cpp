#include "lan_web.hpp"
#include "release.hpp"
#include "socket.hpp"
#include "session.hpp"
#include <SDL.h>
#include <civetweb.h>
#include <array>
#include <fstream>
#include <string_view>

namespace qb {
namespace {
// The WebSocket endpoint only ever connects to our local game port.
// CivetWeb handles HTTP and framing outside the simulation thread.
struct Bridge {
    net::Socket game;
    mg_connection* ws{};
    SDL_Thread* reader{};
    static int receive(void* state) {
        auto& self=*static_cast<Bridge*>(state);
        std::array<char,16384> bytes;
        for (;;) {
            int n=recv(self.game.get(),bytes.data(),int(bytes.size()),0);
            if (n<=0 || mg_websocket_write(self.ws,MG_WEBSOCKET_OPCODE_BINARY,bytes.data(),n)<=0) break;
        }
        mg_websocket_write(self.ws,MG_WEBSOCKET_OPCODE_CONNECTION_CLOSE,"",0);
        return 0;
    }
};
int checkOrigin(const mg_connection* conn,void*) {
    const char* origin=mg_get_header(conn,"Origin");
    const char* host=mg_get_header(conn,"Host");
    if (!origin || !host || std::string("http://")+host!=origin) return 1;
    return std::string_view(mg_get_request_info(conn)->local_uri)!="/game";
}
void connected(mg_connection* conn,void*) {
    auto link=std::make_unique<Bridge>();
    link->game=net::Socket(socket(AF_INET,SOCK_STREAM,0));
    auto dest=net::endpoint(htonl(INADDR_LOOPBACK),gamePort);
    if (link->game && connect(link->game.get(),reinterpret_cast<sockaddr*>(&dest),sizeof(dest))==0) {
        net::option(link->game.get(),IPPROTO_TCP,TCP_NODELAY,1);
        link->ws=conn;
        link->reader=SDL_CreateThread(Bridge::receive,"qb-stream",link.get());
        if (link->reader) {
            mg_set_user_connection_data(conn,link.release());
            return;
        }
    }
    mg_websocket_write(conn,MG_WEBSOCKET_OPCODE_CONNECTION_CLOSE,"",0);
}
int message(mg_connection* conn,int bits,char* bytes,size_t size,void*) {
    auto link=static_cast<Bridge*>(mg_get_user_connection_data(conn));
    if (!link || (bits&15)!=MG_WEBSOCKET_OPCODE_BINARY || size>1024) return 0;
    while (size) {
        int n=send(link->game.get(),bytes,int(size),net::sendFlags);
        if (n<=0) return 0;
        size-=n;
        bytes+=n;
    }
    return 1;
}
void disconnected(const mg_connection* conn,void*) {
    auto link=static_cast<Bridge*>(mg_get_user_connection_data(conn));
    if (!link) return;
    shutdown(link->game.get(),2);
    SDL_WaitThread(link->reader,nullptr);
    delete link;
    mg_set_user_connection_data(conn,nullptr);
}
int sendBytes(mg_connection* conn,std::string_view data,bool head) {
    mg_printf(conn,"HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Length: %zu\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n",data.size());
    if (!head) mg_write(conn,data.data(),data.size());
    return 200;
}
}
int LanWeb::request(mg_connection* conn,void* state) {
    auto& server=*static_cast<LanWeb*>(state);
    auto& root=server.root;
    auto info=mg_get_request_info(conn);
    std::string_view path=info->local_uri, method=info->request_method;
    if (method!="GET" && method!="HEAD") {
        mg_send_http_error(conn,405,"Method not allowed");
        return 405;
    }
    if (path=="/") path="/index.html";
    constexpr std::string_view files[]={"/index.html","/qbomber.svg","/arena.bmp","/play.html",
        "/qbomber.js","/qbomber.data","/qbomber.wasm","/qbomber_" QB_VERSION "_amd64.deb",
        "/QBomber-" QB_VERSION "-Windows.zip"};
    if (std::ranges::find(files,path)==std::end(files)) {
        mg_send_http_error(conn,404,"Not found");
        return 404;
    }
    if (path.ends_with(".zip") || path.ends_with(".deb") || path=="/qbomber.data") {
        int index=path=="/qbomber.data"?2:int(path.ends_with(".zip"));
        auto& bytes=server.packages[index];
        SDL_LockMutex(server.lock);
        try {
            if (bytes.empty()) {
                if (index==2) {
                    std::string buffer;
                    for (auto asset:assetNames) {
                        std::ifstream in(root.parent_path()/"assets"/asset,std::ios::binary);
                        if (!in) throw std::runtime_error("Missing asset");
                        buffer.append(std::istreambuf_iterator<char>(in),{});
                    }
                    bytes=std::move(buffer);
                } else bytes=releasePackage(root.parent_path(),index==1);
            }
        } catch (...) {
            SDL_UnlockMutex(server.lock);
            mg_send_http_error(conn,503,"Package unavailable");
            return 503;
        }
        SDL_UnlockMutex(server.lock);
        return sendBytes(conn,bytes,method=="HEAD");
    }
    auto file=(path=="/arena.bmp"?root.parent_path()/"assets/arena.bmp":root/path.substr(1)).u8string();
    auto mime=path.ends_with(".wasm")?"application/wasm":path.ends_with(".js")?"text/javascript":nullptr;
    mg_send_mime_file2(conn,reinterpret_cast<const char*>(file.c_str()),mime,"Cache-Control: no-store\r\n");
    return 200;
}
int LanWeb::start(const std::filesystem::path& base) {
    stop();
    root=base/"web";
    std::error_code ec;
    for (auto file:{"web/index.html","web/play.html","web/qbomber.js","web/qbomber.wasm",
                    "qbomber","qbomber.exe","SDL2.dll"})
        if (!std::filesystem::is_regular_file(base/file,ec)) return 0;
    lock=SDL_CreateMutex();
    if (!lock) return 0;
    mg_init_library(0);
    for (int port=8000;port<=8010;++port) {
        auto name=std::to_string(port);
        const char* options[]={"listening_ports",name.c_str(),"num_threads","72",
            "request_timeout_ms","5000","websocket_timeout_ms","12000",
            "enable_directory_listing","no","tcp_nodelay","1",nullptr};
        context=mg_start(nullptr,nullptr,options);
        if (!context) continue;
        mg_set_request_handler(context,"/",request,this);
        mg_set_websocket_handler(context,"/game",checkOrigin,connected,message,disconnected,nullptr);
        return port;
    }
    SDL_DestroyMutex(lock);
    mg_exit_library();
    return 0;
}
void LanWeb::stop() {
    if (!context) return;
    mg_stop(context);
    context=nullptr;
    SDL_DestroyMutex(lock);
    for (auto& package:packages) std::string{}.swap(package);
    mg_exit_library();
}
}
