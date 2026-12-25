#include "ui.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) { return qb::run(0, nullptr); }
#else
int main(int argc, char** argv) { return qb::run(argc, argv); }
#endif
