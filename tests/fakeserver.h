#pragma once

// A stand-in for OpenRouter on localhost, shared by the AI and UI tests.

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QRegularExpression>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

namespace {

// A stand-in for OpenRouter on localhost. Answers every request with the
// given status and body after an optional delay, or, after setReplies(),
// the n-th request with the n-th reply (the last one repeats). Keeps every
// request it received, each read on its own connection.
class FakeServer : public QObject {
public:
    struct Reply {
        int status = 200;
        QByteArray body;
        int delayMs = 0;
        QByteArray extraHeaders; // "Set-Cookie: a=b\r\n"
    };

    explicit FakeServer(int status = 200, QByteArray body = {}, int delayMs = 0) {
        m_replies << Reply{status, std::move(body), delayMs, {}};
        m_server.listen(QHostAddress::LocalHost);
        QObject::connect(&m_server, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket *s = m_server.nextPendingConnection()) {
                QObject::connect(s, &QTcpSocket::readyRead, this, [this, s] {
                    QByteArray &buffer = m_buffers[s];
                    buffer += s->readAll();
                    const int headerEnd = buffer.indexOf("\r\n\r\n");
                    if (headerEnd < 0)
                        return;
                    const QRegularExpression lengthRe("content-length:\\s*(\\d+)", QRegularExpression::CaseInsensitiveOption);
                    const auto m = lengthRe.match(QString::fromLatin1(buffer.left(headerEnd)));
                    const int length = m.hasMatch() ? m.captured(1).toInt() : 0;
                    if (buffer.size() < headerEnd + 4 + length)
                        return;
                    const QByteArray request = buffer.left(headerEnd + 4 + length);
                    buffer.remove(0, request.size());
                    m_requests << request;
                    const Reply r = m_replies.value(qMin(requests, int(m_replies.size()) - 1));
                    ++requests;
                    QTimer::singleShot(r.delayMs, s, [s, r] {
                        QByteArray reply = "HTTP/1.1 " + QByteArray::number(r.status) + " X\r\nContent-Type: application/json\r\n"
                                           + r.extraHeaders + "Content-Length: " + QByteArray::number(r.body.size())
                                           + "\r\nConnection: close\r\n\r\n" + r.body;
                        s->write(reply);
                        s->disconnectFromHost();
                    });
                });
                QObject::connect(s, &QTcpSocket::disconnected, this, [this, s] {
                    m_buffers.remove(s);
                    s->deleteLater();
                });
            }
        });
    }
    void setReplies(const QList<Reply> &replies) { m_replies = replies; }
    QUrl url() const { return QUrl(QStringLiteral("http://127.0.0.1:%1/api/v1/chat/completions").arg(m_server.serverPort())); }
    // The headers and body of request n (0 is the first); the latest by default.
    QByteArray headers(int n = -1) const {
        const QByteArray r = request(n);
        return r.left(r.indexOf("\r\n\r\n"));
    }
    QJsonObject body(int n = -1) const {
        const QByteArray r = request(n);
        return QJsonDocument::fromJson(r.mid(r.indexOf("\r\n\r\n") + 4)).object();
    }
    int requests = 0;

private:
    QByteArray request(int n) const {
        if (m_requests.isEmpty())
            return {};
        return n < 0 ? m_requests.last() : m_requests.value(n);
    }

    QList<Reply> m_replies;
    QHash<QTcpSocket *, QByteArray> m_buffers;
    QList<QByteArray> m_requests;
    // Last, so it goes first: its sockets still find the buffers above
    // when they report their disconnection.
    QTcpServer m_server;
};

// A localhost port that refuses every connection for as long as this object
// lives: the socket is bound but never listens, so a connect gets
// ECONNREFUSED and no other process can take the port in the meantime
// (unlike a QTcpServer that listened and was closed again).
class ClosedPort {
public:
    ClosedPort() {
        m_fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (m_fd < 0)
            return;
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        address.sin_port = 0;
        socklen_t length = sizeof address;
        if (::bind(m_fd, reinterpret_cast<sockaddr *>(&address), sizeof address) == 0
            && ::getsockname(m_fd, reinterpret_cast<sockaddr *>(&address), &length) == 0)
            m_port = ntohs(address.sin_port);
    }
    ~ClosedPort() {
        if (m_fd >= 0)
            ::close(m_fd);
    }
    ClosedPort(const ClosedPort &) = delete;
    ClosedPort &operator=(const ClosedPort &) = delete;
    // 0 if no port could be reserved.
    quint16 port() const { return m_port; }

private:
    int m_fd = -1;
    quint16 m_port = 0;
};

QByteArray completion(const QString &content, const QString &provider = "DeepInfra", double cost = 0.00002) {
    const QJsonObject o{{"provider", provider},
                        {"choices", QJsonArray{QJsonObject{{"message", QJsonObject{{"role", "assistant"}, {"content", content}}}}}},
                        {"usage", QJsonObject{{"cost", cost}}}};
    return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

} // namespace
