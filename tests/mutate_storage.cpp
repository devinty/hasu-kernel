// Test-only mutation via a separate connection to a disposable SQLite file.
#include "support.hpp"
#include <sqlite3.h>
#include <random>
#include <chrono>
#include <filesystem>

int main() try {
    namespace fs=std::filesystem;
    std::random_device random;
    auto dir=fs::temp_directory_path()/("hasu-mutation-"+std::to_string(random()));
    CHECK(fs::create_directory(dir));
    auto path=(dir/"fixture.sqlite").string();
    auto db=open(path);
    call(db.get(),"question.import",R"({"prompt":"N","type":"numerical","answer":0,"tolerance":0.125})");
    call(db.get(),"exam.start","{}");
    call(db.get(),"exam.checkpoint",R"({"session":1,"revision":0,"position":0,"elapsedMs":1,"responses":[{"selection":["0"]}]})");
    sqlite3 *connection=nullptr;
    CHECK(sqlite3_open(path.c_str(),&connection)==SQLITE_OK);
    std::unique_ptr<sqlite3,decltype(&sqlite3_close)> writer(connection,sqlite3_close);
    sqlite3_stmt *stmt=nullptr;
    CHECK(sqlite3_prepare_v2(connection,"SELECT snapshot FROM session",-1,&stmt,nullptr)==SQLITE_OK);
    CHECK(sqlite3_step(stmt)==SQLITE_ROW);
    std::string seed(reinterpret_cast<const char *>(sqlite3_column_text(stmt,0)));
    sqlite3_finalize(stmt);
    CHECK(sqlite3_exec(connection,"PRAGMA synchronous=OFF",nullptr,nullptr,nullptr)==SQLITE_OK);
    CHECK(sqlite3_prepare_v2(connection,"UPDATE session SET snapshot=?",-1,&stmt,nullptr)==SQLITE_OK);
    std::unique_ptr<sqlite3_stmt,decltype(&sqlite3_finalize)> update(stmt,sqlite3_finalize);
    std::mt19937 rng(981733);
    int rejected=0;
    auto start=std::chrono::steady_clock::now();
    for (int i=0;i<1000;++i) {
        auto data=seed;
        auto at=rng()%data.size();
        if (i%3==0) data.resize(at);
        else if (i%3==1) data[at]=static_cast<char>(rng()%256);
        else data.insert(at,1,'\0');
        CHECK(sqlite3_bind_text(stmt,1,data.data(),static_cast<int>(data.size()),SQLITE_TRANSIENT)==SQLITE_OK);
        CHECK(sqlite3_step(stmt)==SQLITE_DONE);
        CHECK(sqlite3_reset(stmt)==SQLITE_OK);
        char *json=nullptr,*error=nullptr;
        auto status=hasu_call(db.get(),"exam.resume",R"({"session":1})",nullptr,nullptr,&json,&error);
        std::unique_ptr<char,decltype(&hasu_free)> output(json,hasu_free), message(error,hasu_free);
        CHECK((status==HASU_STORAGE && !json && error) || (status==HASU_OK && json && !error));
        rejected+=status==HASU_STORAGE;
        auto health=call(db.get(),"workspace.health","{}");
        if (status==HASU_STORAGE) CHECK(!health.at("healthy"));
    }
    auto elapsed=std::chrono::steady_clock::now()-start;
    std::cout << "seed 981733, 1000 snapshots, " << rejected << " storage rejections, "
              << std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count() << " ms\n";
    update.reset();
    writer.reset();
    db.reset();
    fs::remove_all(dir);
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
