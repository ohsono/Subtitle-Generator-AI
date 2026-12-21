#pragma once
// A small HTTP server for tests. It acts as a LibreTranslate server on
// 127.0.0.1 and records each request. It needs no network access.
#include <QByteArray>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QTcpServer>
#include <QTcpSocket>
#include <functional>

class FakeTranslateServer {
public:
  struct Request {
    QByteArray method, path;
    QMap<QByteArray, QByteArray> headers; // Names in lower case.
    QJsonObject body;
  };
  struct Reply {
    int status = 200;
    QJsonObject body;
    QByteArray serverHeader; // Empty: no Server header.
    bool noReply = false;    // Send nothing, to test a timeout.
  };
  // Makes the reply for each request. The default adds "[<target>] " in
  // front of the text.
  std::function<Reply(const Request &)> handler = [](const Request &r) {
    Reply rep;
    rep.body["translatedText"] = QString("[%1] %2").arg(
        r.body.value("target").toString(), r.body.value("q").toString());
    return rep;
  };
  QList<Request> requests;

  FakeTranslateServer() {
    QObject::connect(&m_server, &QTcpServer::newConnection, [this] {
      while (QTcpSocket *s = m_server.nextPendingConnection()) {
        auto *buf = new QByteArray;
        QObject::connect(s, &QTcpSocket::disconnected, s, [s, buf] {
          delete buf;
          s->deleteLater();
        });
        QObject::connect(s, &QTcpSocket::readyRead, s,
                         [this, s, buf] { onData(s, *buf); });
      }
    });
    m_server.listen(QHostAddress::LocalHost, 0);
  }
  bool isListening() const { return m_server.isListening(); }
  QString url() const {
    return QString("http://127.0.0.1:%1").arg(m_server.serverPort());
  }

private:
  void onData(QTcpSocket *s, QByteArray &buf) {
    buf += s->readAll();
    const int end = buf.indexOf("\r\n\r\n");
    if (end < 0)
      return;
    Request req;
    const QList<QByteArray> lines = buf.left(end).split('\n');
    const QList<QByteArray> first = lines.value(0).trimmed().split(' ');
    req.method = first.value(0);
    req.path = first.value(1);
    for (int i = 1; i < lines.size(); ++i) {
      const int colon = lines[i].indexOf(':');
      if (colon > 0)
        req.headers[lines[i].left(colon).trimmed().toLower()] =
            lines[i].mid(colon + 1).trimmed();
    }
    const int length = req.headers.value("content-length").toInt();
    if (buf.size() < end + 4 + length)
      return; // Wait for the rest of the body.
    req.body = QJsonDocument::fromJson(buf.mid(end + 4, length)).object();
    buf.clear();
    requests.append(req);

    const Reply rep = handler(req);
    if (rep.noReply)
      return;
    const QByteArray body = QJsonDocument(rep.body).toJson(QJsonDocument::Compact);
    QByteArray out = "HTTP/1.1 " + QByteArray::number(rep.status) +
                     (rep.status == 200 ? " OK" : " Error") + "\r\n";
    if (!rep.serverHeader.isEmpty())
      out += "Server: " + rep.serverHeader + "\r\n";
    out += "Content-Type: application/json\r\nContent-Length: " +
           QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" +
           body;
    s->write(out);
    s->disconnectFromHost();
  }

  QTcpServer m_server;
};
