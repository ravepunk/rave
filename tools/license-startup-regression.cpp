// Exercises the real product's early-exit gate without starting the overlay.
// Never overwrites an existing saved license. A live fixture arrives via stdin.
#include "../launcher/saved_license.hpp"
#include "../launcher/process.hpp"
#include <cstdio>
#include <iostream>
#include <stdexcept>

int check_gate()
{
    const auto dir = launch_support::module_directory();
    launch_support::child_process child;
    if (!child.start(dir + L"..\\roblox-ext\\x64\\Release\\rave.exe", dir, {L"--license-check"}))
        throw std::runtime_error("Cannot start product gate diagnostic");
    for (unsigned i = 0; child.running() && i < 3000; ++i) { (void)child.poll(); Sleep(10); }
    if (child.running()) throw std::runtime_error("Gate diagnostic timed out");
    return static_cast<int>(child.exit_code());
}

int main(int argc, char**) try
{
    if (!saved_license::load().empty())
    {
        std::puts("SKIP: existing saved license preserved; no product started");
        return argc == 1 ? 0 : 77;
    }
    if (check_gate() != 10) throw std::runtime_error("Product did not deny startup without a saved license");
    std::puts("PASS: actual rave.exe denies startup without saved license; no overlay started");
    if (argc == 1) return 0;
    std::string fixture;
    std::getline(std::cin, fixture);
    struct cleanup { ~cleanup() { saved_license::clear(); } } remove_fixture;
    if (!saved_license::save(fixture)) throw std::runtime_error("Could not save temporary fixture credential");
    SecureZeroMemory(fixture.data(), fixture.size());
    fixture.clear();
    if (check_gate() != 0) throw std::runtime_error("Product did not authorize saved live fixture");
    std::puts("PASS: actual rave.exe authorizes a saved key through live service; no overlay started");
    saved_license::clear();
    if (check_gate() != 10) throw std::runtime_error("Product retained authorization after credential removal");
    std::puts("PASS: removing saved credential blocks next execution");
    return 0;
}
catch(const std::exception& error)
{
    std::fprintf(stderr, "FAIL: %s\n", error.what());
    return 1;
}
