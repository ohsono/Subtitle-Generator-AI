#include "LlmTranslator.h"
#include "TranslationEngine.h"
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSet>
#include <QTimer>
#include <QUrl>

namespace {

// Waits for the reply. Returns false if cancel() became true first: the
// request is then aborted.
bool waitFor(QNetworkReply *reply, const std::function<bool()> &cancel) {
  bool stopped = false;
  if (!reply->isFinished()) {
    QEventLoop loop;
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QTimer poll;
    if (cancel) {
      QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
        if (cancel()) {
          stopped = true;
          reply->abort();
        }
      });
      poll.start(100);
    }
    loop.exec();
  }
  return !stopped;
}

bool timedOut(const QNetworkReply *reply) {
  return reply->error() == QNetworkReply::OperationCanceledError ||
         reply->error() == QNetworkReply::TimeoutError;
}

int httpStatus(const QNetworkReply *reply) {
  return reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
}

// The reason for a failed request. It contains no subtitle text.
QString failureReason(const QNetworkReply *reply, const QByteArray &data) {
  const int status = httpStatus(reply);
  if (status == 401 || status == 403)
    return QString("the server refused the API key (HTTP %1). Set the API key "
                   "in Settings or in the environment variable "
                   "SGA_LLM_API_KEY")
        .arg(status);
  // OpenAI and vLLM send {"error": {"message": ...}}, Ollama sends
  // {"error": "..."}.
  const QJsonValue error = QJsonDocument::fromJson(data).object().value("error");
  const QString message = error.isObject()
                              ? error.toObject().value("message").toString()
                              : error.toString();
  if (!message.isEmpty())
    return status > 0 ? QString("%1 (HTTP %2)").arg(message).arg(status)
                      : message;
  if (status > 0 && status != 200)
    return QString("HTTP %1").arg(status);
  return reply->errorString();
}

QString systemPrompt(const QString &source, const QString &target) {
  const QString from = source.isEmpty() ? QString() : source + " ";
  return QString(
             "You translate %1video subtitles into natural, short %2 "
             "subtitles. The input is a JSON object: 'context' holds earlier "
             "cues for reference only, and 'cues' maps an id to the text of "
             "one cue. Translate every cue in 'cues'. Keep the same ids. Do "
             "not merge, split, skip or add cues. Use the context to choose "
             "subjects and tone that the source text leaves out. If a cue is "
             "only a sound or a short exclamation, give a short %2 "
             "equivalent. Return only a JSON object that maps each id to its "
             "%2 text.")
      .arg(from, target);
}

// The JSON object in the text of a reply. A code fence (```json ... ```)
// around the object is accepted. Other text gives an empty object.
QJsonObject replyObject(QString content) {
  content = content.trimmed();
  if (content.startsWith("```")) {
    const int newline = content.indexOf('\n');
    content = newline < 0 ? QString() : content.mid(newline + 1).trimmed();
    if (content.endsWith("```"))
      content.chop(3);
  }
  QJsonParseError error;
  const QJsonDocument doc = QJsonDocument::fromJson(content.toUtf8(), &error);
  return error.error == QJsonParseError::NoError && doc.isObject()
             ? doc.object()
             : QJsonObject();
}

} // namespace

LlmTranslator::LlmTranslator(QObject *parent) : QObject(parent) {}

void LlmTranslator::setEndpoint(const QString &url) {
  m_endpoint = url.trimmed();
  while (m_endpoint.endsWith('/'))
    m_endpoint.chop(1);
}

void LlmTranslator::setApiKey(const QString &key) { m_apiKey = key.trimmed(); }

QNetworkRequest LlmTranslator::request(const QString &path) const {
  QNetworkRequest r(QUrl(m_endpoint + path));
  r.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
  if (!m_apiKey.isEmpty())
    r.setRawHeader("Authorization", ("Bearer " + m_apiKey).toUtf8());
  r.setTransferTimeout(m_timeoutMs);
  return r;
}

bool LlmTranslator::checkServer() {
  m_lastError.clear();
  if (m_model.trimmed().isEmpty()) {
    m_lastError = "Set the model of the LLM server in Settings (a name from "
                  "GET <endpoint>/models).";
    return false;
  }
  QNetworkRequest req = request("/models");
  req.setTransferTimeout(qMin(m_timeoutMs, 5000));
  QNetworkReply *reply = m_net.get(req);
  if (!waitFor(reply, m_cancelCheck)) {
    m_lastError = "Cancelled";
    reply->deleteLater();
    return false;
  }
  const QByteArray data = reply->readAll();
  const bool ok =
      reply->error() == QNetworkReply::NoError && httpStatus(reply) == 200;
  if (!ok) {
    const QString reason =
        timedOut(reply) ? QString("no answer in 5 s") : failureReason(reply, data);
    m_lastError = QString("Cannot use the LLM server at %1 (%2). Start the "
                          "server, check the endpoint and the API key, or "
                          "turn off Translation.")
                      .arg(m_endpoint, reason);
    reply->deleteLater();
    return false;
  }
  reply->deleteLater();

  QStringList ids;
  for (const QJsonValue &m :
       QJsonDocument::fromJson(data).object().value("data").toArray())
    ids << m.toObject().value("id").toString();
  if (!ids.contains(m_model.trimmed())) {
    m_lastError =
        QString("The LLM server at %1 has no model \"%2\". Models on the "
                "server: %3. Set one of them as the model in Settings.")
            .arg(m_endpoint, m_model.trimmed(),
                 ids.isEmpty() ? QString("none") : ids.mid(0, 5).join(", "));
    return false;
  }
  return true;
}

bool LlmTranslator::ask(const QList<int> &ids,
                        const QList<TranscriptSegment> &segments,
                        const QString &system, QMap<int, QString> &out) {
  // The context: the source text of up to kContextSize cues before the
  // first cue of the request.
  QStringList before;
  for (int i = ids.first() - 1; i >= 0 && before.size() < kContextSize; --i)
    if (!segments[i].text.trimmed().isEmpty())
      before.prepend(segments[i].text);
  QJsonObject cues;
  for (int id : ids)
    cues[QString::number(id + 1)] = segments[id].text;
  const QJsonObject user{{"context", QJsonArray::fromStringList(before)},
                         {"cues", cues}};

  QJsonObject body{
      {"model", m_model.trimmed()},
      {"messages",
       QJsonArray{
           QJsonObject{{"role", "system"}, {"content", system}},
           QJsonObject{{"role", "user"},
                       {"content", QString::fromUtf8(QJsonDocument(user).toJson(
                                       QJsonDocument::Compact))}}}},
      {"temperature", 0.2},
      {"max_tokens", 4096},
      {"response_format", QJsonObject{{"type", "json_object"}}}};
  if (m_thinkingOff)
    body["chat_template_kwargs"] = QJsonObject{{"enable_thinking", false}};

  if (m_cancelCheck && m_cancelCheck()) {
    m_lastError = "Cancelled";
    return false;
  }
  QNetworkReply *reply = m_net.post(
      request("/chat/completions"),
      QJsonDocument(body).toJson(QJsonDocument::Compact));
  const bool answered = waitFor(reply, m_cancelCheck);
  ++m_stats.requests;
  if (!answered) {
    m_lastError = "Cancelled";
    reply->deleteLater();
    return false;
  }
  const QByteArray data = reply->readAll();
  if (reply->error() != QNetworkReply::NoError || httpStatus(reply) != 200) {
    m_lastError =
        timedOut(reply)
            ? QString("No answer from the LLM server at %1 in %2 s")
                  .arg(m_endpoint)
                  .arg(m_timeoutMs / 1000.0)
            : QString("The LLM server at %1 failed: %2")
                  .arg(m_endpoint, failureReason(reply, data));
    reply->deleteLater();
    return false;
  }
  reply->deleteLater();

  const QJsonObject obj = QJsonDocument::fromJson(data).object();
  const QJsonObject usage = obj.value("usage").toObject();
  m_stats.promptTokens += usage.value("prompt_tokens").toInteger();
  m_stats.completionTokens += usage.value("completion_tokens").toInteger();
  const QString content = obj.value("choices").toArray().first().toObject()
                              .value("message").toObject()
                              .value("content").toString();
  const QJsonObject map = replyObject(content);
  const QSet<int> wanted(ids.begin(), ids.end());
  for (auto it = map.begin(); it != map.end(); ++it) {
    bool isNumber = false;
    const int id = it.key().toInt(&isNumber) - 1;
    const QString text = it.value().toString().trimmed();
    if (isNumber && wanted.contains(id) && !text.isEmpty())
      out[id] = text;
  }
  return true;
}

bool LlmTranslator::translateIds(const QList<int> &ids,
                                 const QList<TranscriptSegment> &segments,
                                 const QString &system,
                                 QMap<int, QString> &result) {
  QMap<int, QString> got;
  if (!ask(ids, segments, system, got))
    return false;
  result.insert(got);
  QList<int> missing;
  for (int id : ids)
    if (!got.contains(id))
      missing << id;
  if (missing.isEmpty() || ids.size() == 1)
    return true;
  // Send the missing cues again in two halves. A smaller request is easier
  // for the model, and one bad cue does not block the others.
  ++m_stats.retries;
  const int half = qMax(1, int(missing.size() / 2));
  for (const QList<int> &part : {missing.mid(0, half), missing.mid(half)})
    if (!part.isEmpty() && !translateIds(part, segments, system, result))
      return false;
  return true;
}

bool LlmTranslator::translate(QList<TranscriptSegment> &segments,
                              const QString &sourceLang,
                              const QString &targetLang) {
  m_lastError.clear();
  m_stats = {};
  QList<int> ids;
  for (int i = 0; i < segments.size(); ++i)
    if (!segments[i].text.trimmed().isEmpty())
      ids << i;
  if (ids.isEmpty())
    return true;

  const QString target = languageName(targetLang).isEmpty()
                             ? targetLang
                             : languageName(targetLang);
  const QString system = systemPrompt(languageName(sourceLang), target);
  emit logMessage(QString("Translating %1 cues with the LLM server [%2 -> %3], "
                          "%4 cues in each request")
                      .arg(ids.size())
                      .arg(sourceLang.isEmpty() ? QString("auto") : sourceLang,
                           targetLang)
                      .arg(kBatchSize));

  QMap<int, QString> result;
  bool ok = true;
  for (int start = 0; start < ids.size(); start += kBatchSize) {
    if (!translateIds(ids.mid(start, kBatchSize), segments, system, result)) {
      ok = false;
      break;
    }
    emit progress(int(100.0 * qMin(start + kBatchSize, int(ids.size())) /
                      ids.size()));
  }
  for (auto it = result.begin(); it != result.end(); ++it)
    segments[it.key()].text = it.value();
  m_stats.untranslated = int(ids.size() - result.size());

  emit logMessage(
      QString("LLM translation: %1 of %2 cues translated, %3 requests, %4 "
              "retries, %5 prompt and %6 completion tokens")
          .arg(result.size())
          .arg(ids.size())
          .arg(m_stats.requests)
          .arg(m_stats.retries)
          .arg(m_stats.promptTokens)
          .arg(m_stats.completionTokens));
  if (!ok) {
    emit logMessage(QString("Translation error: %1").arg(m_lastError));
    return false;
  }
  if (m_stats.untranslated > 0) {
    m_lastError = QString("%1 of %2 cues were not translated: the LLM server "
                          "gave no usable text for them after the retries")
                      .arg(m_stats.untranslated)
                      .arg(ids.size());
    emit logMessage(QString("Translation error: %1").arg(m_lastError));
    return false;
  }
  return true;
}

QString LlmTranslator::languageName(const QString &code) {
  if (code.isEmpty() || code == "auto")
    return {};
  for (const QString &name : TranslationEngine::supportedLanguages())
    if (name != "Auto Detect" && TranslationEngine::languageCode(name) == code)
      return name;
  return {};
}
