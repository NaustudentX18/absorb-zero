#pragma once

#include "models.h"

#include <string>
#include <vector>

namespace az::data {

class AbsClient {
public:
    bool set_server(const std::string& base_url, const std::string& token);
    const std::string& base_url() const { return base_; }
    const std::string& token() const { return token_; }

    bool ping(std::string* error);
    bool login(const std::string& base_url, const std::string& username,
               const std::string& password, std::string* out_token, std::string* error);
    bool test_connection(std::string* out_username, std::string* error);
    bool list_libraries(std::vector<Library>* out, std::string* error);
    bool list_shelves(const std::string& library_id, std::vector<Shelf>* out, std::string* error);
    bool list_books(const std::string& library_id, std::vector<Book>* out, std::string* error);
    bool search_books(const std::string& library_id, const std::string& query,
                      std::vector<Book>* out, std::string* error);
    bool get_book(const std::string& item_id, Book* out, std::string* error);
    bool get_progress(std::vector<Book>* out, std::string* error);
    bool set_progress(const Book& book, double seconds, bool finished, std::string* error);
    bool get_bookmarks(const std::string& item_id, std::vector<Bookmark>* out, std::string* error);
    bool add_bookmark(const std::string& item_id, double seconds, const std::string& title,
                      std::string* error);
    bool year_stats(int year, std::vector<ListeningSession>* out, double* total_seconds,
                    std::string* error, YearStats* summary = nullptr);

    // Browse entities.
    bool list_authors(const std::string& library_id, std::vector<Author>* out,
                      std::string* error);
    bool list_series(const std::string& library_id, std::vector<Series>* out, std::string* error);
    bool list_collections(const std::string& library_id, std::vector<Collection>* out,
                          std::string* error);
    bool books_by_author(const std::string& library_id, const std::string& author_id,
                         std::vector<Book>* out, std::string* error);
    bool books_by_series(const std::string& library_id, const std::string& series_id,
                         std::vector<Book>* out, std::string* error);
    bool books_by_collection(const std::string& collection_id, std::vector<Book>* out,
                             std::string* error);

    // Bookmarks across the whole account.
    bool list_bookmarks(std::vector<Bookmark>* out, std::string* error);
    bool delete_bookmark(const std::string& item_id, double time, std::string* error);
    bool update_bookmark(const std::string& item_id, double time, const std::string& title,
                         std::string* error);
    std::string cover_url(const std::string& item_id, int width) const;
    std::string stream_url(const std::string& item_id, int offset_seconds) const;

    void set_stream_base(const std::string& url) { stream_base_ = url; }

private:
    bool get_json(const std::string& path, class JsonValue* out, std::string* error);
    static Book book_from_item(const class JsonValue& item);

    std::string base_;
    std::string stream_base_ = "http://192.168.4.219:13380";
    std::string token_;
};

}  // namespace az::data
