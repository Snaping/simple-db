#pragma once
// DatabaseServer: a TCP server that accepts SQL queries from clients.
// Each client connection runs in its own thread with a transaction context.
// Uses the TransactionManager for concurrency control instead of a global mutex.

#include <string>
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>
#include <thread>
#include <vector>
#include <memory>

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
