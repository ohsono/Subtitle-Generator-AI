#include "HttpJson.h"
#include <QEventLoop>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QTimer>
#include <QUrl>

namespace Http {
namespace {

Result finish(QNetworkReply *reply, const std::function<bool()> &cancel) {
  Result r;
  if (!reply->isFinished()) {
    QEventLoop loop;
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QTimer poll;
    if (cancel) {
      QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
        if (cancel()) {
          r.cancelled = true;
          reply->abort();
        }
      });
      poll.start(100);
    }
    loop.exec();
  }
  r.status =
      reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
  r.body = reply->readAll();
  r.server = reply->rawHeader("Server");
  r.error = reply->error();
  r.errorString = reply->errorString();
  reply->deleteLater();
  return r;
}

} // namespace

QJsonObject Result::json() const {
  return QJsonDocument::fromJson(body).object();
}

QNetworkRequest jsonRequest(const QString &url, const QString &apiKey,
                            int timeoutMs) {
  QNetworkRequest r{QUrl(url)};
  r.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
  if (!apiKey.isEmpty())
    r.setRawHeader("Authorization", ("Bearer " + apiKey).toUtf8());
  r.setTransferTimeout(timeoutMs);
  return r;
}

Result get(QNetworkAccessManager &net, const QNetworkRequest &request,
           const std::function<bool()> &cancel) {
  return finish(net.get(request), cancel);
}

Result post(QNetworkAccessManager &net, const QNetworkRequest &request,
            const QByteArray &body, const std::function<bool()> &cancel) {
  return finish(net.post(request, body), cancel);
}

} // namespace Http
