#pragma once
#include "data/Store.h"
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

struct _LIBSSH2_SESSION;
struct _LIBSSH2_CHANNEL;
typedef struct _LIBSSH2_SESSION LIBSSH2_SESSION;
typedef struct _LIBSSH2_CHANNEL LIBSSH2_CHANNEL;

namespace sm {

struct SshExecResult {
    bool ok = false;
    std::string name;      // on error
    std::string message;   // on error
    int code = 0;
    bool hasCode = false;
    std::string out;
    std::string err;
    bool truncated = false;
};

struct SshEvent {
    enum class Kind { Connected, ConnectError, ExecDone, ShellOpened, ShellError, ShellData, ShellClose, ConnClosed, ConnError } kind;
    int reqId = 0;
    std::string connId;
    std::string shellId;
    std::string text;
    std::string name;
    std::string message;
    SshExecResult exec;
    int cols = 0;
    int rows = 0;
};

// Représentation exposable au JS (jamais de secret).
struct SshConnectionInfo {
    std::string host;
    int port = 22;
    std::string user;
    std::string auth;      // "key" | "password" | "none"
    bool hasSecret = false; // mot de passe/passphrase fourni côté appelant (non exposé)
    std::string keyId;     // id de clé (si auth key), jamais le contenu
};

struct SshKeyInfo {
    std::string id;
    std::string label;
};

class SshService;

class SshConnection : public std::enable_shared_from_this<SshConnection> {
public:
    SshConnection(SshService& svc, std::string connId, SshConnectionInfo info, std::string keyPem,
                  std::string password, std::string knownHostPolicy, int connectTimeoutMs = 15000);
    ~SshConnection();

    void start(int reqId);
    void requestExec(int reqId, std::string command, int timeoutMs, size_t maxBytes, std::string stdinData);
    void requestOpenShell(int reqId, int cols, int rows, std::string term);
    void requestShellWrite(const std::string& shellId, std::string data);
    void requestShellResize(const std::string& shellId, int cols, int rows);
    void requestShellClose(const std::string& shellId);
    void requestClose();

    const std::string& id() const { return connId_; }
    const SshConnectionInfo& info() const { return info_; }
    bool connected() const { return connected_.load(); }

private:
    struct ShellState {
        std::string id;
        LIBSSH2_CHANNEL* channel = nullptr;
        std::atomic<bool> closed{false};
        int cols = 0;
        int rows = 0;
        std::thread reader;
    };

    struct Command {
        enum class Kind { Exec, OpenShell, ShellWrite, ShellResize, ShellClose, Close } kind;
        int reqId = 0;
        std::string command;
        int timeoutMs = 30000;
        size_t maxBytes = 1024 * 1024;
        std::string stdinData;
        std::string shellId;
        std::string data;
        int cols = 0;
        int rows = 0;
        std::string term;
    };

    void threadMain(int connectReqId);
    bool doConnect(int reqId);
    void doExec(const Command& cmd);
    void doOpenShell(const Command& cmd);
    void doShellWrite(const Command& cmd);
    void doShellResize(const Command& cmd);
    void doShellClose(const Command& cmd);
    void cleanup();
    void push(SshEvent ev);
    std::string hostPort() const;
    std::string verifyHostKey();
    static std::string fingerprintFor(LIBSSH2_SESSION* session);

    SshService& svc_;
    std::string connId_;
    SshConnectionInfo info_;
    std::string keyPem_;      // gardé en mémoire côté C++, jamais exposé au JS
    std::string password_;    // mot de passe/passphrase éventuel
    std::string knownHostPolicy_; // "strict" | "tofu" | "ignore"
    int connectTimeoutMs_ = 15000; // budget TCP + handshake + auth (ms)

    std::atomic<bool> connected_{false};
    std::atomic<bool> stop_{false};

    std::mutex mtx_;
    std::condition_variable cv_;
    std::vector<Command> queue_;
    std::thread thread_;

    // objets libssh2 protégés par mtx_ (utilisés par le thread connexion)
    LIBSSH2_SESSION* session_ = nullptr;
    int sock_ = -1;
#ifdef _WIN32
    uintptr_t sockWin_ = static_cast<uintptr_t>(-1);
#endif

    std::mutex shellsMtx_;
    std::map<std::string, std::shared_ptr<ShellState>> shells_;
    int nextShell_ = 1;
};

class SshService {
public:
    explicit SshService(TuxSshStore store = TuxSshStore());
    ~SshService();

    TuxSshStore& store() { return store_; }
    const TuxSshStore& store() const { return store_; }

    std::vector<SshKeyInfo> listKeys() const;

    // Connexion SSH ad hoc (style client ssh).
    // - host/user requis
    // - auth: clé (keyId -> PEM lu dans le store local) et/ou password
    // - knownHostPolicy: "strict" | "tofu" (défaut) | "ignore" (comme StrictHostKeyChecking=no)
    std::string connect(const std::string& host, int port, const std::string& user,
                        const std::string& password, const std::string& keyId,
                        int reqId, std::string& errorName, std::string& errorMsg,
                        const std::string& knownHostPolicy, int timeoutMs = 15000);

    std::shared_ptr<SshConnection> get(const std::string& connId);
    void remove(const std::string& connId);

    void push(SshEvent ev);
    std::vector<SshEvent> poll();

    void shutdown();

private:
    std::string nextConnId();

    TuxSshStore store_;
    mutable std::mutex mtx_;
    std::map<std::string, std::shared_ptr<SshConnection>> conns_;
    std::vector<SshEvent> events_;
    int nextConn_ = 1;
};

} // namespace sm
