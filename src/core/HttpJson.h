#pragma once
#include <QByteArray>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QString>
#include <functional>

class QNetworkAccessManager;

// One HTTP request that waits for its reply. The translators use it in the
// worker thread. The result has all that a caller needs, so a caller does
// not handle a QNetworkReply.
namespace Http {

struct Result {
  int status = 0;     // The HTTP status. 0: no HTTP reply.
  QByteArray body;
  QByteArray server;  // The Server header.
  QNetworkReply::NetworkError error = QNetworkReply::NoError;
  QString errorString;
  bool cancelled = false; // cancel() became true, and the request stopped.

  bool ok() const {
    return !cancelled && error == QNetworkReply::NoError && status == 200;
  }
  bool timedOut() const {
    return !cancelled && (error == QNetworkReply::OperationCanceledError ||
                          error == QNetworkReply::TimeoutError);
  }
  // The body as a JSON object. Another body gives an empty object.
  QJsonObject json() const;
};

// A request with the JSON content type, a Bearer key (if the key is not
// empty) and a timeout for the transfer.
QNetworkRequest jsonRequest(const QString &url, const QString &apiKey,
                            int timeoutMs);

// Sends the request and waits for the reply. If cancel is set, it is called
// every 100 ms. When it returns true, the request stops and the result has
// cancelled = true.
Result get(QNetworkAccessManager &net, const QNetworkRequest &request,
           const std::function<bool()> &cancel = {});
Result post(QNetworkAccessManager &net, const QNetworkRequest &request,
            const QByteArray &body, const std::function<bool()> &cancel = {});

} // namespace Http
