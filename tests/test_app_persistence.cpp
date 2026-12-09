// Host unit test for queue persistence, per-book speed persistence, and offline book scan.
#include "data/app_persistence.h"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sys/stat.h>
#include <unistd.h>

int main() {
    char home[] = "/tmp/az_persist_test_XXXXXX";
    const char* dir = ::mkdtemp(home);
    assert(dir != nullptr);
    ::setenv("HOME", dir, 1);

    // Queue round-trip.
    std::vector<az::data::Book> q(2);
    q[0].id = "b1";
    q[0].title = "First Book";
    q[0].author = "Author One";
    q[0].series = "Series X";
    q[0].series_sequence = "1";
    q[0].duration = 7200.0;
    q[1].id = "b2";
    q[1].title = "Second Book";
    q[1].author = "Author Two";
    assert(az::data::save_queue(q));

    std::vector<az::data::Book> loaded_q;
    assert(az::data::load_queue(&loaded_q));
    assert(loaded_q.size() == 2);
    assert(loaded_q[0].id == "b1");
    assert(loaded_q[0].series_sequence == "1");
    assert(loaded_q[1].title == "Second Book");

    // Per-book speed round-trip.
    std::map<std::string, double> speeds{{"b1", 1.5}, {"b2", 1.25}};
    assert(az::data::save_book_speeds(speeds));
    std::map<std::string, double> loaded_speeds;
    assert(az::data::load_book_speeds(&loaded_speeds));
    assert(std::fabs(loaded_speeds["b1"] - 1.5) < 0.001);
    assert(std::fabs(loaded_speeds["b2"] - 1.25) < 0.001);

    // Offline book scan requires book.mp3 + meta.json/book.json.
    az::data::Book off;
    off.id = "off1";
    off.title = "Offline Title";
    off.author = "Offline Author";
    off.duration = 3600.0;
    assert(az::data::save_offline_book_meta(off));
    {
        const std::string mp3_path = std::string(dir) + "/.local/share/absorb-zero/books/off1/book.mp3";
        std::ofstream f(mp3_path, std::ios::binary);
        f << "MP3DATA";
    }
    const auto offline = az::data::load_offline_books();
    assert(offline.size() == 1);
    assert(offline[0].id == "off1");
    assert(offline[0].title == "Offline Title");
    assert(offline[0].downloaded);

    std::printf("PASS test_app_persistence\n");
    return 0;
}
