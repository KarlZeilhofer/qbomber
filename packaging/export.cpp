#include "release.hpp"
#include <fstream>
#include <iostream>

int main(int argc,char** argv) {
    if (argc!=3) return 2;
    try {
        for (bool windows:{false,true}) {
            auto name=windows?"QBomber-" QB_VERSION "-Windows.zip":"qbomber_" QB_VERSION "_amd64.deb";
            auto bytes=qb::releasePackage(argv[1],windows);
            std::ofstream out(std::filesystem::path(argv[2])/name,std::ios::binary);
            out.write(bytes.data(),bytes.size());
            out.close();
            if (!out) return 1;
            std::cout << name << " (" << bytes.size() << ")\n";
        }
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
