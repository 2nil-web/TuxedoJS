#include "ssh/SshService.h"
#include "core/Base64.h"

#include <libssh2.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#endif

#include <cstring>
#include <stdexcept>
#include <chrono>

namespace sm {

namespace {

#ifdef _WIN32
using SocketT = SOCKET;
static constexpr SocketT kInvalidSocket = INVALID_SOCKET;
static inline int sm_close_socket(SocketT s) { return closesocket(s); }
static void sm_init_winsock() { static bool done=false; if(!done){ WSADATA w; WSAStartup(MAKEWORD(2,2), &w); done=true; } }
static void waitSocket(SocketT sock, LIBSSH2_SESSION* session) {
    int dir = libssh2_session_block_directions(session);
    fd_set rf, wf; FD_ZERO(&rf); FD_ZERO(&wf);
    if (dir & LIBSSH2_SESSION_BLOCK_INBOUND) FD_SET(sock, &rf);
    if (dir & LIBSSH2_SESSION_BLOCK_OUTBOUND) FD_SET(sock, &wf);
    if (!FD_ISSET(sock,&rf) && !FD_ISSET(sock,&wf)) FD_SET(sock,&rf);
    timeval tv{0,100000}; select(0, &rf, &wf, nullptr, &tv);
}
#else
using SocketT = int;
static constexpr SocketT kInvalidSocket = -1;
static inline int sm_close_socket(SocketT s) { return ::close(s); }
static void waitSocket(SocketT sock, LIBSSH2_SESSION* session) {
    int dir = libssh2_session_block_directions(session);
    pollfd pfd{sock, 0, 0};
    if (dir & LIBSSH2_SESSION_BLOCK_INBOUND) pfd.events |= POLLIN;
    if (dir & LIBSSH2_SESSION_BLOCK_OUTBOUND) pfd.events |= POLLOUT;
    if (pfd.events == 0) pfd.events = POLLIN;
    poll(&pfd, 1, 100);
}
#endif

SocketT connectTcp(const std::string& host, int port, std::string& err) {
#ifdef _WIN32
    sm_init_winsock();
#endif
    addrinfo hints{}; hints.ai_family = AF_UNSPEC; hints.ai_socktype = SOCK_STREAM;
    addrinfo* res = nullptr;
    const std::string ps = std::to_string(port);
    if (getaddrinfo(host.c_str(), ps.c_str(), &hints, &res) != 0) {
        err = "Cannot resolve host: " + host;
        return kInvalidSocket;
    }
    SocketT s = kInvalidSocket;
    for (auto* p = res; p; p = p->ai_next) {
        s = ::socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (s == kInvalidSocket) continue;
#ifdef _WIN32
        u_long nb = 1; ioctlsocket(s, FIONBIO, &nb);
        int rc = ::connect(s, p->ai_addr, (int)p->ai_addrlen);
        if (rc < 0 && WSAGetLastError() != WSAEWOULDBLOCK && WSAGetLastError() != WSAEINPROGRESS) { sm_close_socket(s); s = kInvalidSocket; continue; }
        fd_set wf; FD_ZERO(&wf); FD_SET(s, &wf); timeval tv{15,0};
        if (select(0, nullptr, &wf, nullptr, &tv) <= 0) { sm_close_socket(s); s = kInvalidSocket; continue; }
        int soerr = 0; socklen_t el = sizeof(soerr); getsockopt(s, SOL_SOCKET, SO_ERROR, (char*)&soerr, &el);
        if (soerr) { sm_close_socket(s); s = kInvalidSocket; continue; }
        nb = 0; ioctlsocket(s, FIONBIO, &nb);
#else
        int flags = fcntl(s, F_GETFL, 0); fcntl(s, F_SETFL, flags | O_NONBLOCK);
        int rc = ::connect(s, p->ai_addr, p->ai_addrlen);
        if (rc < 0 && errno != EINPROGRESS) { sm_close_socket(s); s = kInvalidSocket; continue; }
        pollfd pfd{ s, POLLOUT, 0 };
        if (poll(&pfd, 1, 15000) <= 0) { sm_close_socket(s); s = kInvalidSocket; continue; }
        int soerr = 0; socklen_t el = sizeof(soerr); getsockopt(s, SOL_SOCKET, SO_ERROR, &soerr, &el);
        if (soerr) { sm_close_socket(s); s = kInvalidSocket; continue; }
        fcntl(s, F_SETFL, flags);
#endif
        break;
    }
    freeaddrinfo(res);
    if (s == kInvalidSocket) err = "Cannot connect to " + host + ":" + std::to_string(port);
    return s;
}

std::string lastSshError(LIBSSH2_SESSION* session, const std::string& fallback) {
    if (!session) return fallback;
    char* msg = nullptr;
    int len = 0;
    libssh2_session_last_error(session, &msg, &len, 0);
    if (msg && len > 0) return std::string(msg, msg + len);
    return fallback;
}

void initLibSsh2Once() {
    static bool init = false;
    static std::mutex m;
    std::lock_guard<std::mutex> lk(m);
    if (!init) { libssh2_init(0); init = true; }
}

} // namespace

// ---------------------------------------------------------------------------
// SshConnection
// ---------------------------------------------------------------------------

SshConnection::SshConnection(SshService& svc, std::string connId, SshProfileRecord profile, std::string keyPem,
                             std::string password, std::string knownHostPolicy)
    : svc_(svc), connId_(std::move(connId)), profile_(std::move(profile)), keyPem_(std::move(keyPem)),
      password_(std::move(password)), knownHostPolicy_(std::move(knownHostPolicy)) {}

SshConnection::~SshConnection() {
    requestClose();
    if (thread_.joinable()) thread_.join();
    std::vector<std::shared_ptr<ShellState>> shells;
    {
        std::lock_guard<std::mutex> lk(shellsMtx_);
        for (auto& kv : shells_) shells.push_back(kv.second);
        shells_.clear();
    }
    for (auto& sh : shells) {
        sh->closed.store(true);
        if (sh->reader.joinable()) sh->reader.join();
        // channel freed by reader/close path
    }
    cleanup();
}

void SshConnection::start(int reqId) {
    thread_ = std::thread([this, reqId]() { threadMain(reqId); });
}

void SshConnection::push(SshEvent ev) { svc_.push(std::move(ev)); }

std::string SshConnection::hostPort() const {
    return profile_.host + ":" + std::to_string(profile_.port);
}

std::string SshConnection::fingerprintFor(LIBSSH2_SESSION* session) {
    const char* hash = libssh2_hostkey_hash(session, LIBSSH2_HOSTKEY_HASH_SHA256);
    if (hash) return "SHA256:" + Base64::encode(reinterpret_cast<const uint8_t*>(hash), 32);
    return {};
}

std::string SshConnection::verifyHostKey() {
    const std::string fp = fingerprintFor(session_);
    const std::string hp = hostPort();
    if (fp.empty()) return {};
    const std::string known = svc_.store().knownHost(hp);
    if (knownHostPolicy_ == "ignore") return {};
    if (known.empty()) {
        if (knownHostPolicy_ == "strict") return "Host key unknown for " + hp;
        try { svc_.store().saveKnownHost(hp, fp); } catch (...) {}
        return {};
    }
    if (known != fp) {
        return "Host key changed for " + hp + " (expected " + known + ", got " + fp + ")";
    }
    return {};
}

bool SshConnection::doConnect(int reqId) {
    initLibSsh2Once();
    std::string err;
    SocketT s = connectTcp(profile_.host, profile_.port, err);
    if (s == kInvalidSocket) {
        SshEvent ev; ev.kind = SshEvent::Kind::ConnectError; ev.reqId = reqId; ev.connId = connId_;
        ev.name = "NetworkError"; ev.message = err;
        push(std::move(ev));
        return false;
    }
#ifdef _WIN32
    sockWin_ = (uintptr_t)s;
    sock_ = (int)s;
#else
    sock_ = (int)s;
#endif

    session_ = libssh2_session_init();
    if (!session_) {
        sm_close_socket(s); sock_ = -1;
        SshEvent ev; ev.kind = SshEvent::Kind::ConnectError; ev.reqId = reqId; ev.connId = connId_;
        ev.name = "SshError"; ev.message = "libssh2_session_init failed";
        push(std::move(ev));
        return false;
    }
    libssh2_session_set_blocking(session_, 1);

    if (libssh2_session_handshake(session_, sock_) != 0) {
        const std::string msg = lastSshError(session_, "SSH handshake failed");
        cleanup();
        SshEvent ev; ev.kind = SshEvent::Kind::ConnectError; ev.reqId = reqId; ev.connId = connId_;
        ev.name = "SshError"; ev.message = msg;
        push(std::move(ev));
        return false;
    }

    const std::string hostKeyErr = verifyHostKey();
    if (!hostKeyErr.empty()) {
        cleanup();
        SshEvent ev; ev.kind = SshEvent::Kind::ConnectError; ev.reqId = reqId; ev.connId = connId_;
        ev.name = "HostKeyError"; ev.message = hostKeyErr;
        push(std::move(ev));
        return false;
    }

    bool authed = false;
    if (profile_.useKey && !keyPem_.empty()) {
        const char* pass = password_.empty() ? nullptr : password_.c_str();
        int rc = libssh2_userauth_publickey_frommemory(session_, profile_.user.c_str(), profile_.user.size(),
                                                       nullptr, 0, keyPem_.c_str(), keyPem_.size(), pass);
        authed = (rc == 0);
    }
    if (!authed && !password_.empty()) {
        int rc = libssh2_userauth_password(session_, profile_.user.c_str(), password_.c_str());
        authed = (rc == 0);
    }

    if (!authed) {
        const std::string msg = lastSshError(session_, "Authentication failed");
        cleanup();
        SshEvent ev; ev.kind = SshEvent::Kind::ConnectError; ev.reqId = reqId; ev.connId = connId_;
        ev.name = "AuthError"; ev.message = msg;
        push(std::move(ev));
        return false;
    }

    connected_.store(true);
    SshEvent ev; ev.kind = SshEvent::Kind::Connected; ev.reqId = reqId; ev.connId = connId_;
    push(std::move(ev));
    return true;
}

void SshConnection::cleanup() {
    std::lock_guard<std::mutex> lk(mtx_);
    if (session_) {
        libssh2_session_disconnect(session_, "bye");
        libssh2_session_free(session_);
        session_ = nullptr;
    }
    if (sock_ != -1) {
#ifdef _WIN32
        sm_close_socket((SocketT)sockWin_);
#else
        sm_close_socket((SocketT)sock_);
#endif
        sock_ = -1;
    }
    connected_.store(false);
}

void SshConnection::requestClose() {
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (stop_.exchange(true)) return;
        queue_.push_back(Command{Command::Kind::Close, 0, {}, 0, 0, {}, {}, {}, 0, 0, {}});
    }
    cv_.notify_all();
}

void SshConnection::requestExec(int reqId, std::string command, int timeoutMs, size_t maxBytes, std::string stdinData) {
    Command c; c.kind = Command::Kind::Exec; c.reqId = reqId; c.command = std::move(command);
    c.timeoutMs = timeoutMs; c.maxBytes = maxBytes; c.stdinData = std::move(stdinData);
    { std::lock_guard<std::mutex> lk(mtx_); queue_.push_back(std::move(c)); }
    cv_.notify_all();
}

void SshConnection::requestOpenShell(int reqId, int cols, int rows, std::string term) {
    Command c; c.kind = Command::Kind::OpenShell; c.reqId = reqId; c.cols = cols; c.rows = rows; c.term = std::move(term);
    { std::lock_guard<std::mutex> lk(mtx_); queue_.push_back(std::move(c)); }
    cv_.notify_all();
}
void SshConnection::requestShellWrite(const std::string& shellId, std::string data) {
    Command c; c.kind = Command::Kind::ShellWrite; c.shellId = shellId; c.data = std::move(data);
    { std::lock_guard<std::mutex> lk(mtx_); queue_.push_back(std::move(c)); }
    cv_.notify_all();
}
void SshConnection::requestShellResize(const std::string& shellId, int cols, int rows) {
    Command c; c.kind = Command::Kind::ShellResize; c.shellId = shellId; c.cols = cols; c.rows = rows;
    { std::lock_guard<std::mutex> lk(mtx_); queue_.push_back(std::move(c)); }
    cv_.notify_all();
}
void SshConnection::requestShellClose(const std::string& shellId) {
    Command c; c.kind = Command::Kind::ShellClose; c.shellId = shellId;
    { std::lock_guard<std::mutex> lk(mtx_); queue_.push_back(std::move(c)); }
    cv_.notify_all();
}

void SshConnection::doExec(const Command& cmd) {
    SshEvent ev; ev.kind = SshEvent::Kind::ExecDone; ev.reqId = cmd.reqId; ev.connId = connId_;
    if (!session_ || !connected_.load()) {
        ev.exec.ok = false; ev.exec.name = "SshError"; ev.exec.message = "Not connected";
        push(std::move(ev)); return;
    }

    LIBSSH2_CHANNEL* ch = libssh2_channel_open_session(session_);
    if (!ch) { ev.exec.ok = false; ev.exec.name = "SshError"; ev.exec.message = lastSshError(session_, "Cannot open channel"); push(std::move(ev)); return; }

    // exec
    while (libssh2_channel_exec(ch, cmd.command.c_str()) == LIBSSH2_ERROR_EAGAIN) {
        waitSocket((SocketT)sock_, session_);
        if (stop_.load()) break;
    }

    if (!cmd.stdinData.empty()) {
        const char* p = cmd.stdinData.data(); size_t left = cmd.stdinData.size();
        while (left > 0) {
            ssize_t n = libssh2_channel_write(ch, p, left);
            if (n == LIBSSH2_ERROR_EAGAIN) { waitSocket((SocketT)sock_, session_); continue; }
            if (n < 0) break;
            p += n; left -= (size_t)n;
        }
        while (libssh2_channel_send_eof(ch) == LIBSSH2_ERROR_EAGAIN) waitSocket((SocketT)sock_, session_);
    }

    // read stdout/stderr
    std::string outBuf, errBuf;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(cmd.timeoutMs > 0 ? cmd.timeoutMs : 30000);
    bool timedOut = false;
    for (;;) {
        bool did = false;
        char buf[4096];
        ssize_t n = libssh2_channel_read(ch, buf, sizeof(buf));
        if (n > 0) { did = true; if (outBuf.size() + (size_t)n <= cmd.maxBytes) outBuf.append(buf, buf + n); else { ev.exec.truncated = true; size_t can = (outBuf.size() < cmd.maxBytes) ? (cmd.maxBytes - outBuf.size()) : 0; if (can) outBuf.append(buf, buf + can); } }
        char ebuf[2048];
        ssize_t ne = libssh2_channel_read_stderr(ch, ebuf, sizeof(ebuf));
        if (ne > 0) { did = true; if (errBuf.size() + (size_t)ne <= cmd.maxBytes) errBuf.append(ebuf, ebuf + ne); else { ev.exec.truncated = true; } }

        if (libssh2_channel_eof(ch)) break;
        if (std::chrono::steady_clock::now() > deadline) { timedOut = true; break; }
        if (!did) {
            if (n == LIBSSH2_ERROR_EAGAIN || ne == LIBSSH2_ERROR_EAGAIN || n == 0 || ne == 0) {
                waitSocket((SocketT)sock_, session_);
            } else {
                break;
            }
        }
    }

    if (timedOut) {
        libssh2_channel_close(ch);
        libssh2_channel_free(ch);
        ev.exec.ok = false; ev.exec.name = "TimeoutError"; ev.exec.message = "exec timeout";
        ev.exec.out = outBuf; ev.exec.err = errBuf;
        push(std::move(ev));
        return;
    }

    int exitCode = 127;
    char* exitsignal = nullptr;
    if (libssh2_channel_get_exit_status(ch) != 0 || true) {
        exitCode = libssh2_channel_get_exit_status(ch);
    }
    // drain exit signal call for completeness
    libssh2_channel_get_exit_signal(ch, &exitsignal, nullptr, nullptr, nullptr, nullptr, nullptr);
    (void)exitsignal;

    libssh2_channel_close(ch);
    libssh2_channel_free(ch);

    ev.exec.ok = true;
    ev.exec.code = exitCode;
    ev.exec.hasCode = true;
    ev.exec.out = outBuf;
    ev.exec.err = errBuf;
    push(std::move(ev));
}
void SshConnection::doOpenShell(const Command& cmd) {
    SshEvent ev; ev.kind = SshEvent::Kind::ShellError; ev.reqId = cmd.reqId; ev.connId = connId_;
    if (!session_ || !connected_.load()) { ev.name = "SshError"; ev.message = "Not connected"; push(std::move(ev)); return; }

    LIBSSH2_CHANNEL* ch = libssh2_channel_open_session(session_);
    if (!ch) { ev.name = "SshError"; ev.message = lastSshError(session_, "Cannot open channel"); push(std::move(ev)); return; }

    const std::string term = cmd.term.empty() ? "xterm-256color" : cmd.term;
    int rc = 0;
    while ((rc = libssh2_channel_request_pty_ex(ch, term.c_str(), (unsigned int)term.size(), nullptr, 0, cmd.cols, cmd.rows, 0, 0)) == LIBSSH2_ERROR_EAGAIN) {
        waitSocket((SocketT)sock_, session_);
    }
    if (rc != 0) { libssh2_channel_free(ch); ev.name = "SshError"; ev.message = lastSshError(session_, "PTY request failed"); push(std::move(ev)); return; }
    while ((rc = libssh2_channel_shell(ch)) == LIBSSH2_ERROR_EAGAIN) { waitSocket((SocketT)sock_, session_); }
    if (rc != 0) { libssh2_channel_free(ch); ev.name = "SshError"; ev.message = lastSshError(session_, "Shell request failed"); push(std::move(ev)); return; }

    libssh2_session_set_blocking(session_, 0);

    auto sh = std::make_shared<ShellState>();
    sh->channel = ch;
    sh->cols = cmd.cols; sh->rows = cmd.rows;
    {
        std::lock_guard<std::mutex> lk(shellsMtx_);
        sh->id = connId_ + ":sh:" + std::to_string(nextShell_++);
        shells_[sh->id] = sh;
    }

    SshEvent ok; ok.kind = SshEvent::Kind::ShellOpened; ok.reqId = cmd.reqId; ok.connId = connId_; ok.shellId = sh->id; ok.cols = cmd.cols; ok.rows = cmd.rows;
    push(std::move(ok));
}

void SshConnection::doShellWrite(const Command& cmd) {
    std::shared_ptr<ShellState> sh;
    { std::lock_guard<std::mutex> lk(shellsMtx_); auto it = shells_.find(cmd.shellId); if (it != shells_.end()) sh = it->second; }
    if (!sh || !sh->channel || sh->closed.load()) return;
    const char* p = cmd.data.data(); size_t left = cmd.data.size();
    while (left > 0) {
        ssize_t n = libssh2_channel_write(sh->channel, p, left);
        if (n == LIBSSH2_ERROR_EAGAIN) { waitSocket((SocketT)sock_, session_); continue; }
        if (n < 0) break;
        p += n; left -= (size_t)n;
    }
}

void SshConnection::doShellResize(const Command& cmd) {
    std::shared_ptr<ShellState> sh;
    { std::lock_guard<std::mutex> lk(shellsMtx_); auto it = shells_.find(cmd.shellId); if (it != shells_.end()) sh = it->second; }
    if (!sh || !sh->channel || sh->closed.load()) return;
    while (libssh2_channel_request_pty_size(sh->channel, cmd.cols, cmd.rows) == LIBSSH2_ERROR_EAGAIN) {
        waitSocket((SocketT)sock_, session_);
    }
    sh->cols = cmd.cols; sh->rows = cmd.rows;
}

void SshConnection::doShellClose(const Command& cmd) {
    std::shared_ptr<ShellState> sh;
    { std::lock_guard<std::mutex> lk(shellsMtx_); auto it = shells_.find(cmd.shellId); if (it != shells_.end()) { sh = it->second; shells_.erase(it); } }
    if (!sh) return;
    sh->closed.store(true);
    if (sh->channel) {
        libssh2_channel_send_eof(sh->channel);
        libssh2_channel_close(sh->channel);
        libssh2_channel_free(sh->channel);
        sh->channel = nullptr;
    }
    SshEvent c; c.kind = SshEvent::Kind::ShellClose; c.connId = connId_; c.shellId = cmd.shellId;
    push(std::move(c));
}

void SshConnection::threadMain(int connectReqId) {
    if (!doConnect(connectReqId)) return;
    libssh2_session_set_blocking(session_, 1);

    for (;;) {
        // Poll shell data (session en non-bloquant quand des shells sont actifs).
        std::vector<std::shared_ptr<ShellState>> active;
        {
            std::lock_guard<std::mutex> lk(shellsMtx_);
            for (auto& kv : shells_) if (!kv.second->closed.load() && kv.second->channel) active.push_back(kv.second);
        }
        if (!active.empty()) {
            libssh2_session_set_blocking(session_, 0);
            for (auto& sh : active) {
                for (;;) {
                    char buf[4096];
                    ssize_t n = libssh2_channel_read(sh->channel, buf, sizeof(buf));
                    if (n > 0) {
                        SshEvent d; d.kind = SshEvent::Kind::ShellData; d.connId = connId_; d.shellId = sh->id; d.text.assign(buf, buf + n);
                        push(std::move(d));
                        continue;
                    }
                    if (n == LIBSSH2_ERROR_EAGAIN) break;
                    // EOF/erreur
                    sh->closed.store(true);
                    {
                        SshEvent c; c.kind = SshEvent::Kind::ShellClose; c.connId = connId_; c.shellId = sh->id; push(std::move(c));
                    }
                    break;
                }
            }
            // reap closed
            {
                std::lock_guard<std::mutex> lk(shellsMtx_);
                for (auto it = shells_.begin(); it != shells_.end();) {
                    if (it->second->closed.load()) {
                        if (it->second->channel) { libssh2_channel_free(it->second->channel); it->second->channel = nullptr; }
                        it = shells_.erase(it);
                    } else ++it;
                }
            }
        }

        Command cmd;
        bool hasCmd = false;
        {
            std::unique_lock<std::mutex> lk(mtx_);
            if (active.empty()) {
                cv_.wait(lk, [&]() { return !queue_.empty() || stop_.load(); });
            } else {
                cv_.wait_for(lk, std::chrono::milliseconds(40), [&]() { return !queue_.empty() || stop_.load(); });
            }
            if (stop_.load() && queue_.empty()) break;
            if (!queue_.empty()) { cmd = std::move(queue_.front()); queue_.erase(queue_.begin()); hasCmd = true; }
        }
        if (!hasCmd) continue;
        if (cmd.kind == Command::Kind::Close) break;

        if (session_) libssh2_session_set_blocking(session_, 1);
        switch (cmd.kind) {
            case Command::Kind::Exec: doExec(cmd); break;
            case Command::Kind::OpenShell: doOpenShell(cmd); break;
            case Command::Kind::ShellWrite: doShellWrite(cmd); break;
            case Command::Kind::ShellResize: doShellResize(cmd); break;
            case Command::Kind::ShellClose: doShellClose(cmd); break;
            case Command::Kind::Close: goto done;
        }
    }
done:
    {
        std::vector<std::shared_ptr<ShellState>> shells;
        { std::lock_guard<std::mutex> lk(shellsMtx_); for (auto& kv : shells_) shells.push_back(kv.second); shells_.clear(); }
        for (auto& sh : shells) {
            if (sh->channel) { libssh2_channel_close(sh->channel); libssh2_channel_free(sh->channel); sh->channel = nullptr; }
        }
    }
    SshEvent ev; ev.kind = SshEvent::Kind::ConnClosed; ev.connId = connId_;
    push(std::move(ev));
    cleanup();
}

// ---------------------------------------------------------------------------
// SshService
// ---------------------------------------------------------------------------

SshService::SshService(TuxSshStore store) : store_(std::move(store)) {}
SshService::~SshService() { shutdown(); }

std::string SshService::nextConnId() {
    return "conn_" + std::to_string(nextConn_++);
}

std::vector<SshProfileInfo> SshService::listProfiles() const {
    std::vector<SshProfileInfo> out;
    for (auto& p : store_.loadProfiles()) {
        SshProfileInfo i;
        i.id = p.id; i.name = p.displayName(); i.host = p.host; i.port = p.port; i.user = p.user;
        i.auth = p.useKey ? "key" : "password";
        i.hasSecret = p.useKey ? !p.keyFile.empty() : false; // password not stored in profile
        out.push_back(std::move(i));
    }
    return out;
}

std::optional<SshProfileInfo> SshService::profileInfo(const std::string& id) const {
    auto p = store_.findProfile(id);
    if (!p) return std::nullopt;
    SshProfileInfo i;
    i.id = p->id; i.name = p->displayName(); i.host = p->host; i.port = p->port; i.user = p->user;
    i.auth = p->useKey ? "key" : "password";
    i.hasSecret = p->useKey ? !p->keyFile.empty() : false;
    return i;
}

std::shared_ptr<SshConnection> SshService::get(const std::string& connId) {
    std::lock_guard<std::mutex> lk(mtx_);
    auto it = conns_.find(connId);
    return it == conns_.end() ? nullptr : it->second;
}

void SshService::remove(const std::string& connId) {
    std::lock_guard<std::mutex> lk(mtx_);
    conns_.erase(connId);
}

void SshService::push(SshEvent ev) {
    std::lock_guard<std::mutex> lk(mtx_);
    events_.push_back(std::move(ev));
}

std::vector<SshEvent> SshService::poll() {
    std::lock_guard<std::mutex> lk(mtx_);
    std::vector<SshEvent> out;
    out.swap(events_);
    return out;
}

void SshService::shutdown() {
    std::vector<std::shared_ptr<SshConnection>> conns;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        for (auto& kv : conns_) conns.push_back(kv.second);
        conns_.clear();
    }
    for (auto& c : conns) c->requestClose();
    // destructors join
}

std::string SshService::connectProfile(const std::string& profileId, int reqId,
                                       std::string& errorName, std::string& errorMsg,
                                       const std::string& knownHostPolicy) {
    auto p = store_.findProfile(profileId);
    if (!p) { errorName = "ProfileError"; errorMsg = "Profil SSH introuvable: " + profileId; return {}; }
    if (p->host.empty() || p->user.empty()) { errorName = "ProfileError"; errorMsg = "Profil SSH incomplet (host/user)"; return {}; }

    std::string keyPem;
    if (p->useKey) {
        if (p->keyFile.empty()) { errorName = "ProfileError"; errorMsg = "Profil SSH sans cle configuree"; return {}; }
        try {
            keyPem = store_.readKey(p->keyFile);
        } catch (const std::exception& e) {
            errorName = "ProfileError"; errorMsg = std::string("Cle SSH illisible: ") + e.what(); return {};
        }
    }

    const std::string connId = nextConnId();
    auto conn = std::make_shared<SshConnection>(*this, connId, *p, keyPem, std::string(), knownHostPolicy);
    {
        std::lock_guard<std::mutex> lk(mtx_);
        conns_[connId] = conn;
    }
    conn->start(reqId);
    return connId;
}

std::string SshService::connectAdHoc(const std::string& host, int port, const std::string& user,
                                     const std::string& password, int reqId,
                                     std::string& errorName, std::string& errorMsg,
                                     const std::string& knownHostPolicy) {
    if (host.empty() || user.empty()) { errorName = "SshError"; errorMsg = "host/user requis"; return {}; }
    SshProfileRecord p;
    p.id = ""; p.name = host; p.host = host; p.port = port; p.user = user; p.useKey = false;
    const std::string connId = nextConnId();
    auto conn = std::make_shared<SshConnection>(*this, connId, p, std::string(), password, knownHostPolicy);
    { std::lock_guard<std::mutex> lk(mtx_); conns_[connId] = conn; }
    conn->start(reqId);
    return connId;
}

} // namespace sm
