#pragma once
#include <string>
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>
#include <thread>
#include <vector>
#include <memory>
#include <mutex>

using namespace std;

namespace simpledb {
class Database;
class Executor;
}

class DatabaseServer {
private:
    int server_fd;
    int port;
    bool running;
    vector<thread> client_threads;

    std::unique_ptr<simpledb::Database> db_;
    std::unique_ptr<simpledb::Executor> executor_;
    std::mutex db_mutex_; // Phase 0 stopgap: serialize execution (replaced by 2PL locking in Phase 3)

    void handleClient(int client_socket);
    string processQuery(const string& query);
    void logMessage(const string& message, bool isError = false);
    bool processExit(const string& query); // Check for exit/quit commands

public:
    DatabaseServer(int port);
    ~DatabaseServer();

    void start();
    void stop();
};
