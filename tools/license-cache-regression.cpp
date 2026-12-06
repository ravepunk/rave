// Isolated Windows credential: never reads or changes the real license.
#define RAVE_LICENSE_CREDENTIAL_TARGET L"rave/tests/credential-regression/v1"
#include "../launcher/saved_license.hpp"
#include "../launcher/process.hpp"
#include <cassert>
#include <cstdio>

int wmain(int argc, wchar_t**)
{
    if (argc == 2)
        return saved_license::load() == "fixture-only-not-a-license" ? 0 : 1;
    saved_license::clear();
    assert(saved_license::load().empty());
    assert(!saved_license::save("  "));
    assert(!saved_license::save(std::string(257, 'x')));
    assert(!saved_license::save(std::string_view("bad\0key", 7)));
    assert(saved_license::save(" \tfixture-only-not-a-license\r\n"));
    assert(saved_license::load() == "fixture-only-not-a-license");
    const auto dir = launch_support::module_directory();
    launch_support::child_process child;
    assert(child.start(dir + L"license-cache-regression.exe", dir, {L"--read"}));
    for (unsigned i = 0; child.running() && i < 500; ++i) { (void)child.poll(); Sleep(10); }
    assert(!child.running() && child.exit_code() == 0);
    saved_license::clear();
    assert(saved_license::load().empty());
    std::puts("PASS: Windows credential save/load, normalization, invalid input, cross-process persistence, removal; isolated test credential");
}
