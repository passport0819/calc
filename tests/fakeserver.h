#pragma once

// A stand-in for OpenRouter on localhost, shared by the AI and UI tests.

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>

namespace {

// A stand-in for OpenRouter on localhost: answers every request with the
// given status and body, after an optional delay, and keeps the last request.
class FakeServer : public QObject {
public:
    explicit FakeServer(int status = 200, QByteArray body = {}, int delayMs = 0)
        : m_status(status), m_body(std::move(body)), m_delay(delayMs) {
        m_server.listen(QHostAddress::LocalHost);
        QObject::connect(&m_server, &QTcpServer::newConnection, this, [this] {
            QTcpSocket *s = m_server.nextPendingConnection();
            QObject::connect(s, &QTcpSocket::readyRead, this, [this, s] {
                m_request += s->readAll();
                const int headerEnd = m_request.indexOf("\r\n\r\n");
                if (headerEnd < 0)
                    return;
                const QRegularExpression lengthRe("content-length:\\s*(\\d+)", QRegularExpression::CaseInsensitiveOption);
                const auto m = lengthRe.match(QString::fromLatin1(m_request.left(headerEnd)));
                const int length = m.hasMatch() ? m.captured(1).toInt() : 0;
                if (m_request.size() < headerEnd + 4 + length)
                    return;
                ++requests;
                QTimer::singleShot(m_delay, s, [this, s] {
                    QByteArray reply = "HTTP/1.1 " + QByteArray::number(m_status) + " X\r\nContent-Type: application/json\r\n"
                                       "Content-Length: " + QByteArray::number(m_body.size()) + "\r\nConnection: close\r\n\r\n" + m_body;
                    s->write(reply);
                    s->disconnectFromHost();
                });
            });
        });
    }
    QUrl url() const { return QUrl(QStringLiteral("http://127.0.0.1:%1/api/v1/chat/completions").arg(m_server.serverPort())); }
    QByteArray headers() const { return m_request.left(m_request.indexOf("\r\n\r\n")); }
    QJsonObject body() const { return QJsonDocument::fromJson(m_request.mid(m_request.indexOf("\r\n\r\n") + 4)).object(); }
    int requests = 0;

private:
    QTcpServer m_server;
    int m_status;
    QByteArray m_body;
    int m_delay;
    QByteArray m_request;
};

QByteArray completion(const QString &content, const QString &provider = "DeepInfra", double cost = 0.00002) {
    const QJsonObject o{{"provider", provider},
                        {"choices", QJsonArray{QJsonObject{{"message", QJsonObject{{"role", "assistant"}, {"content", content}}}}}},
                        {"usage", QJsonObject{{"cost", cost}}}};
    return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

} // namespace
