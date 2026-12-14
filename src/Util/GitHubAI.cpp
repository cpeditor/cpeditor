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

#include "Util/GitHubAI.hpp"
#include "Util/MacTextExtract.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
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
const char *const KEYCHAIN_SERVICE = "CP Editor GitHub Models";
const char *const KEYCHAIN_ACCOUNT = "github-models-token";
} // namespace

AiReply askGitHubAI(const AiRequest &request)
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
             QJsonObject{{"url", "data:image/png;base64," + QString::fromLatin1(request.imagePng.toBase64())},
                         {"detail", "high"}}}});
        messages.append(QJsonObject{{"role", "user"}, {"content", content}});
    }
    const QJsonObject body{
        {"model", request.model}, {"messages", messages}, {"temperature", 0.2}, {"max_tokens", request.maxTokens}};

    QNetworkRequest http(QUrl("https://models.github.ai/inference/chat/completions"));
    http.setRawHeader("Authorization", "Bearer " + request.token.toUtf8());
    http.setRawHeader("Accept", "application/vnd.github+json");
    http.setRawHeader("X-GitHub-Api-Version", "2022-11-28");
    http.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");

    QNetworkAccessManager manager;
    QNetworkReply *network = manager.post(http, QJsonDocument(body).toJson(QJsonDocument::Compact));

    QEventLoop loop;
    QTimer poll;
    QElapsedTimer elapsed;
    elapsed.start();
    QObject::connect(network, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
        if ((request.cancelled && request.cancelled()) || elapsed.elapsed() > 180000)
            loop.quit();
    });
    poll.start(100);
    loop.exec();
    poll.stop();

    if (!network->isFinished())
    {
        reply.cancelled = request.cancelled && request.cancelled();
        reply.error = reply.cancelled ? QString("Stopped.") : QString("GitHub did not answer in time.");
        network->abort();
        network->deleteLater();
        return reply;
    }

    const int status = network->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QByteArray data = network->readAll();
    const QString networkError = network->errorString();
    network->deleteLater();

    if (status == 429)
    {
        reply.rateLimited = true;
        reply.error =
            QCoreApplication::translate("Util::GitHubAI", "GitHub's free AI limit for this model is reached. It resets "
                                                          "within 24 hours; you can also choose another model.");
        return reply;
    }
    if (status == 401 || status == 403)
    {
        reply.unauthorized = true;
        reply.error = QCoreApplication::translate(
            "Util::GitHubAI", "GitHub refused the token. Check that it has not expired and that it has the "
                              "\"Models: Read-only\" permission.");
        return reply;
    }
    if (status != 200)
    {
        const QString message =
            QJsonDocument::fromJson(data).object().value("error").toObject().value("message").toString();
        reply.error =
            QString("GitHub AI request failed (%1): %2")
                .arg(status)
                .arg(message.isEmpty() ? (status == 0 ? networkError : QString::fromUtf8(data.left(300))) : message);
        return reply;
    }

    const auto choices = QJsonDocument::fromJson(data).object().value("choices").toArray();
    reply.text =
        choices.isEmpty() ? QString() : choices[0].toObject().value("message").toObject().value("content").toString();
    reply.ok = !reply.text.isEmpty();
    if (!reply.ok)
        reply.error = "GitHub AI sent an empty answer.";
    return reply;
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

QString loadGitHubToken()
{
    return keychainGet(KEYCHAIN_SERVICE, KEYCHAIN_ACCOUNT);
}

bool saveGitHubToken(const QString &token)
{
    return keychainSet(KEYCHAIN_SERVICE, KEYCHAIN_ACCOUNT, token.trimmed());
}

bool removeGitHubToken()
{
    return keychainRemove(KEYCHAIN_SERVICE, KEYCHAIN_ACCOUNT);
}
} // namespace Util
