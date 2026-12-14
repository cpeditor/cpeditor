/*
 * Copyright (C) 2019-2026 CP Editor contributors
 *
 * This file is part of CP Editor.
 *
 * CP Editor is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "Util/AiClient.hpp"
#include "Util/MacTextExtract.hpp"
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QTimer>

namespace Util
{
namespace
{
const char *const KEYCHAIN_SERVICE = "CP Editor Gemini API Key";
const char *const KEYCHAIN_ACCOUNT = "gemini-api-key";
const char *const BASE_URL = "https://generativelanguage.googleapis.com/v1beta/openai/";

QString tr(const char *text)
{
    return QCoreApplication::translate("Util::AiClient", text);
}

// Google sends errors as {"error": {...}} or [{"error": {...}}]
QString errorMessage(const QByteArray &data)
{
    const QJsonDocument doc = QJsonDocument::fromJson(data);
    QJsonObject error =
        doc.isArray() ? doc.array().at(0).toObject().value("error").toObject() : doc.object().value("error").toObject();
    return error.value("message").toString();
}

// Waits for a network reply, polling cancelled; false when it did not finish
bool waitFor(QNetworkReply *network, const std::function<bool()> &cancelled, int timeoutMs)
{
    QEventLoop loop;
    QTimer poll;
    QElapsedTimer elapsed;
    elapsed.start();
    QObject::connect(network, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
        if ((cancelled && cancelled()) || elapsed.elapsed() > timeoutMs)
            loop.quit();
    });
    poll.start(100);
    if (!network->isFinished())
        loop.exec();
    poll.stop();
    return network->isFinished();
}
} // namespace

AiReply askAI(const AiRequest &request)
{
    AiReply reply;

    QJsonArray messages;
    messages.append(QJsonObject{{"role", "system"}, {"content", request.system}});
    if (request.imagePng.isEmpty())
    {
        messages.append(QJsonObject{{"role", "user"}, {"content", request.user}});
    }
    else
    {
        QJsonArray content;
        content.append(QJsonObject{{"type", "text"}, {"text", request.user}});
        content.append(QJsonObject{
            {"type", "image_url"},
            {"image_url",
             QJsonObject{{"url", "data:image/png;base64," + QString::fromLatin1(request.imagePng.toBase64())}}}});
        messages.append(QJsonObject{{"role", "user"}, {"content", content}});
    }
    QJsonObject body{{"model", request.model}, {"messages", messages}};
    if (!request.reasoningEffort.isEmpty())
        body["reasoning_effort"] = request.reasoningEffort;

    QNetworkRequest http(QUrl(QString(BASE_URL) + "chat/completions"));
    http.setRawHeader("Authorization", "Bearer " + request.key.toUtf8());
    http.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");

    QNetworkAccessManager manager;
    QNetworkReply *network = manager.post(http, QJsonDocument(body).toJson(QJsonDocument::Compact));
    if (!waitFor(network, request.cancelled, 300000))
    {
        reply.cancelled = request.cancelled && request.cancelled();
        reply.error = reply.cancelled ? tr("Stopped.") : tr("Gemini did not answer within 5 minutes.");
        network->abort();
        network->deleteLater();
        return reply;
    }

    const int status = network->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QByteArray data = network->readAll();
    const QString networkError = network->errorString();
    network->deleteLater();

    if (status != 200)
    {
        const QString message = errorMessage(data);
        if (status == 429)
        {
            reply.rateLimited = true;
            reply.error = tr("Gemini's free limit for %1 is reached for now (it resets every minute and every day).")
                              .arg(request.model);
        }
        else if (status == 401 || status == 403 || message.contains("API key", Qt::CaseInsensitive))
        {
            reply.unauthorized = true;
            reply.error = tr("Google refused the API key. Make a new one at aistudio.google.com (Get API key) and "
                             "set it again. (%1)")
                              .arg(message);
        }
        else if (status == 404)
        {
            reply.modelMissing = true;
            reply.error = tr("The model %1 is not available: %2").arg(request.model, message);
        }
        else
        {
            reply.error = tr("Gemini request failed (%1): %2")
                              .arg(status)
                              .arg(message.isEmpty() ? (status == 0 ? networkError : QString::fromUtf8(data.left(300)))
                                                     : message);
        }
        return reply;
    }

    // Keep the last answer for checking (it holds only the AI's reply, never the token)
    {
        QFile last(QDir::temp().filePath("cpeditor-ai-last-answer.json"));
        if (last.open(QIODevice::WriteOnly | QIODevice::Truncate))
            last.write(data);
    }

    QJsonParseError parseError{};
    const QJsonObject root = QJsonDocument::fromJson(data, &parseError).object();
    const auto choices = root.value("choices").toArray();
    QString finishReason;
    for (const auto &choiceValue : choices)
    {
        const QJsonObject choice = choiceValue.toObject();
        const QJsonObject message = choice.value("message").toObject();
        finishReason = choice.value("finish_reason").toString();
        const QJsonValue content = message.value("content");
        if (content.isString())
        {
            reply.text += content.toString();
        }
        else if (content.isArray()) // content parts: [{"type": "text", "text": "..."}]
        {
            for (const auto &part : content.toArray())
                reply.text += part.toObject().value("text").toString();
        }
        if (reply.text.isEmpty() && message.value("refusal").isString())
            reply.error = "Gemini refused: " + message.value("refusal").toString();
        if (!reply.text.isEmpty())
            break;
    }
    reply.ok = !reply.text.trimmed().isEmpty();
    if (!reply.ok && reply.error.isEmpty())
    {
        if (finishReason == "content_filter")
            reply.error = "Gemini's safety filter blocked the answer. Edit the statement text (remove unusual "
                          "parts) and try again.";
        else if (finishReason == "length")
            reply.error = "Gemini ran out of answer length. Shorten the statement text and try again.";
        else
            reply.error =
                QString("Gemini sent an empty answer (finish reason: %1%2). The answer was saved in %3. "
                        "Start of the answer: %4")
                    .arg(finishReason.isEmpty() ? QString("none") : finishReason,
                         parseError.error != QJsonParseError::NoError ? ", not valid JSON" : "",
                         QDir::temp().filePath("cpeditor-ai-last-answer.json"), QString::fromUtf8(data.left(300)));
    }
    return reply;
}

QStringList listAiModels(const QString &key)
{
    QNetworkRequest http(QUrl(QString(BASE_URL) + "models"));
    http.setRawHeader("Authorization", "Bearer " + key.toUtf8());
    QNetworkAccessManager manager;
    QNetworkReply *network = manager.get(http);
    QStringList models;
    if (waitFor(network, {}, 30000) && network->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200)
    {
        for (const auto &value : QJsonDocument::fromJson(network->readAll()).object().value("data").toArray())
        {
            QString id = value.toObject().value("id").toString();
            if (id.startsWith("models/"))
                id = id.mid(7);
            if (id.startsWith("gemini-"))
                models.push_back(id);
        }
    }
    network->deleteLater();
    return models;
}

QString pickAiModel(const QStringList &models, bool lite)
{
    static const QRegularExpression version(R"(^gemini-(\d+(?:\.\d+)?)-flash(-lite)?$)");
    QString best;
    double bestVersion = -1;
    for (const auto &model : models)
    {
        const auto m = version.match(model); // only stable names: no -preview, -image, -tts, -live ...
        if (!m.hasMatch() || m.captured(2).isEmpty() == lite)
            continue;
        const double v = m.captured(1).toDouble();
        if (v > bestVersion)
        {
            bestVersion = v;
            best = model;
        }
    }
    return best;
}

QString codeBlock(const QString &reply, const QString &marker)
{
    static const QRegularExpression block(R"(```[a-zA-Z+]*\s*\n(.*?)```)",
                                          QRegularExpression::DotMatchesEverythingOption);
    auto it = block.globalMatch(reply);
    QString first;
    while (it.hasNext())
    {
        const QString code = it.next().captured(1);
        if (first.isEmpty())
            first = code;
        if (!marker.isEmpty() && code.left(300).contains(marker, Qt::CaseInsensitive))
            return code;
    }
    return marker.isEmpty() ? first : QString();
}

QString loadAiKey()
{
    return keychainGet(KEYCHAIN_SERVICE, KEYCHAIN_ACCOUNT);
}

bool saveAiKey(const QString &key)
{
    return keychainSet(KEYCHAIN_SERVICE, KEYCHAIN_ACCOUNT, key.trimmed());
}

bool removeAiKey()
{
    return keychainRemove(KEYCHAIN_SERVICE, KEYCHAIN_ACCOUNT);
}
} // namespace Util
