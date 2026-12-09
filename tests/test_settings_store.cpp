// Host test for the settings store.
//
// The settings file holds the server token, so it has to belong to its owner
// alone. The test writes the file in a temporary home and checks the mode
// it was left with, and that a saved setting survives a load.

#include "app/settings_store.h"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

int main() {
    // A private home for the test, so the real settings are untouched.
    char home[] = "/tmp/az_settings_test_XXXXXX";
    const char* dir = ::mkdtemp(home);
    assert(dir != nullptr);
    ::setenv("HOME", dir, 1);

    sc::app::Settings settings;
    settings.server = "http://192.0.2.1:13378";
    settings.stream = "http://192.0.2.1:13380";
    settings.token = "a-token-for-the-test";
    settings.library_id = "lib-1";
    settings.theme = "crimson";
    settings.sort_key = "author";
    settings.cover_cache_mb = 256;

    std::string error;
    assert(sc::app::SettingsStore{}.save(settings, &error));
    assert(error.empty());

    // The file exists where the store says it does.
    const std::string path = std::string(dir) + "/.config/shelfcast/settings.json";
    struct stat info {};
    assert(::stat(path.c_str(), &info) == 0);

    // The token is in the file, so only its owner may read it.
    assert((info.st_mode & 0777) == 0600);

    // The settings survive the round trip.
    sc::app::Settings loaded;
    assert(sc::app::SettingsStore{}.load(&loaded, &error));
    assert(error.empty());
    assert(loaded.token == settings.token);
    assert(loaded.server == settings.server);
    assert(loaded.stream == settings.stream);
    assert(loaded.library_id == settings.library_id);
    assert(loaded.theme == "crimson");
    assert(loaded.sort_key == "author");
    assert(loaded.cover_cache_mb == 256);

    // A second save keeps the permissions.
    loaded.theme = "cobalt";
    assert(sc::app::SettingsStore{}.save(loaded, &error));
    assert(::stat(path.c_str(), &info) == 0);
    assert((info.st_mode & 0777) == 0600);

    ::unlink(path.c_str());
    std::printf("PASS test_settings_store\n");
    return 0;
}
