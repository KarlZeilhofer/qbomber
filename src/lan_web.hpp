#pragma once
#include <filesystem>
#include <cstdint>
struct mg_context;
struct mg_connection;
struct SDL_mutex;
namespace qb {
class LanWeb {
    mg_context* context{};
    std::filesystem::path root;
    std::string packages[3];
    SDL_mutex* lock{};
    static int request(mg_connection*,void*);
public:
    ~LanWeb() { stop(); }
    int start(const std::filesystem::path& base);
    void stop();
};
}
