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
#include "Settings/SettingsManager.hpp"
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
const char *const KEYCHAIN_SERVICE = "CP Editor AI Key";

QString tr(const char *text)
{
    return QCoreApplication::translate("Util::AiClient", text);
}

// The OpenAI-compatible endpoint of each service (Claude has its own API)
QString baseUrl(const QString &provider)
{
    // For CP Editor's own tests: a local mock server
    const QString test = qEnvironmentVariable("CPEDITOR_AI_TEST_URL");
    if (!test.isEmpty())
        return test;
    if (provider == "Groq")
        return "https://api.groq.com/openai/v1/";
    if (provider == "OpenAI")
        return "https://api.openai.com/v1/";
    if (provider == "Claude")
        return "https://api.anthropic.com/v1/";
    return "https://generativelanguage.googleapis.com/v1beta/openai/";
}

void authorize(QNetworkRequest *http, const QString &provider, const QString &key)
{
    if (provider == "Claude")
    {
        http->setRawHeader("x-api-key", key.toUtf8());
        http->setRawHeader("anthropic-version", "2023-06-01");
    }
    else
    {
        http->setRawHeader("Authorization", "Bearer " + key.toUtf8());
    }
}

// Errors come as {"error": {...}}, [{"error": {...}}] or {"type": "error", "error": {...}}
QString errorMessage(const QByteArray &data)
{
    const QJsonDocument doc = QJsonDocument::fromJson(data);
    const QJsonValue error = doc.isArray() ? doc.array().at(0).toObject().value("error") : doc.object().value("error");
    if (error.isString())
        return error.toString();
    return error.toObject().value("message").toString();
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

// Only reasoning models accept reasoning_effort; others reject the request
bool acceptsReasoningEffort(const QString &provider, const QString &model)
{
    if (provider == "Gemini")
        return true;
    if (provider == "Groq")
        return model.contains("gpt-oss") || model.contains("qwen");
    if (provider == "OpenAI")
        return QRegularExpression(R"(^(gpt-[5-9]|gpt-\d\d|o\d))").match(model).hasMatch();
    return false;
}

bool readsPictures(const QString &provider, const QString &model)
{
    if (provider == "Groq")
        return model.contains("qwen") || model.contains("llama-4") || model.contains("vision") ||
               model.contains("scout") || model.contains("maverick");
    return true; // Gemini, current OpenAI and Claude models read pictures
}
} // namespace

const QList<AiProvider> &aiProviders()
{
    static const QList<AiProvider> providers = {
        {"Gemini", "Google AI Studio (Gemini)", "https://aistudio.google.com/apikey", "gemini-3.8-flash", QString()},
        {"Groq", "Groq", "https://console.groq.com/keys", "openai/gpt-oss-120b", "qwen/qwen3.8-27b"},
        {"OpenAI", "OpenAI", "https://platform.openai.com/api-keys", "gpt-6.2-sol", QString()},
        {"Claude", "Claude (Anthropic)", "https://console.anthropic.com/settings/keys", "claude-sonnet-5-5", QString()},
    };
    return providers;
}

const AiProvider &aiProvider(const QString &id)
{
    for (const auto &p : aiProviders())
    {
        if (p.id == id)
            return p;
    }
    return aiProviders().first();
}

QString currentAiProvider()
{
    return aiProvider(SettingsManager::get("AI/Provider").toString()).id;
}

QString currentAiModel(const QString &provider)
{
    const QString model = SettingsManager::get(QString("AI/%1 Model").arg(provider)).toString().trimmed();
    return model.isEmpty() ? aiProvider(provider).defaultModel : model;
}

void setCurrentAiModel(const QString &provider, const QString &model)
{
    SettingsManager::set(QString("AI/%1 Model").arg(provider), model);
}

AiReply askAI(const AiRequest &request)
{
    AiReply reply;
    const bool claude = request.provider == "Claude";
    QString model = request.model;
    if (!request.imagePng.isEmpty() && !readsPictures(request.provider, model) &&
        !aiProvider(request.provider).visionModel.isEmpty())
        model = aiProvider(request.provider).visionModel; // this model cannot read the photo

    QJsonObject body{{"model", model}};
    if (claude)
    {
        QJsonArray content;
        if (!request.imagePng.isEmpty())
            content.append(
                QJsonObject{{"type", "image"},
                            {"source", QJsonObject{{"type", "base64"},
                                                   {"media_type", "image/png"},
                                                   {"data", QString::fromLatin1(request.imagePng.toBase64())}}}});
        content.append(QJsonObject{{"type", "text"}, {"text", request.user}});
        body["system"] = request.system;
        body["max_tokens"] = 16000;
        body["messages"] = QJsonArray{QJsonObject{{"role", "user"}, {"content", content}}};
    }
    else
    {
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
        body["messages"] = messages;
        if (!request.reasoningEffort.isEmpty() && acceptsReasoningEffort(request.provider, model))
            body["reasoning_effort"] = request.reasoningEffort;
    }

    QNetworkRequest http(QUrl(baseUrl(request.provider) + (claude ? "messages" : "chat/completions")));
    authorize(&http, request.provider, request.key);
    http.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");

    QNetworkAccessManager manager;
    QNetworkReply *network = manager.post(http, QJsonDocument(body).toJson(QJsonDocument::Compact));
    if (!waitFor(network, request.cancelled, 300000))
    {
        reply.cancelled = request.cancelled && request.cancelled();
        reply.error =
            reply.cancelled ? tr("Stopped.") : tr("%1 did not answer within 5 minutes.").arg(request.provider);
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
        if (status == 429 || message.contains("rate limit", Qt::CaseInsensitive) ||
            message.contains("quota", Qt::CaseInsensitive))
        {
            reply.rateLimited = true;
            reply.error = tr("The free limit of %1 (%2) is reached for now: %3").arg(request.provider, model, message);
        }
        else if (status == 401 || status == 403 || message.contains("API key", Qt::CaseInsensitive))
        {
            reply.unauthorized = true;
            reply.error = tr("%1 refused the API key. Set a new key. (%2)").arg(request.provider, message);
        }
        else if (status == 404 || (message.contains("model", Qt::CaseInsensitive) &&
                                   (message.contains("not found", Qt::CaseInsensitive) ||
                                    message.contains("does not exist", Qt::CaseInsensitive) ||
                                    message.contains("decommissioned", Qt::CaseInsensitive))))
        {
            reply.modelMissing = true;
            reply.error = tr("The model %1 is not available: %2").arg(model, message);
        }
        else
        {
            reply.error = tr("%1 request failed (%2): %3")
                              .arg(request.provider)
                              .arg(status)
                              .arg(message.isEmpty() ? (status == 0 ? networkError : QString::fromUtf8(data.left(300)))
                                                     : message);
        }
        return reply;
    }

    QJsonParseError parseError{};
    const QJsonObject root = QJsonDocument::fromJson(data, &parseError).object();
    QString finishReason;
    if (claude)
    {
        finishReason = root.value("stop_reason").toString();
        for (const auto &part : root.value("content").toArray())
        {
            if (part.toObject().value("type").toString() == "text")
                reply.text += part.toObject().value("text").toString();
        }
    }
    else
    {
        for (const auto &choiceValue : root.value("choices").toArray())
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
                reply.error = tr("%1 refused: %2").arg(request.provider, message.value("refusal").toString());
            if (!reply.text.isEmpty())
                break;
        }
    }
    reply.ok = !reply.text.trimmed().isEmpty();
    if (!reply.ok && reply.error.isEmpty())
    {
        if (finishReason == "content_filter" || finishReason == "refusal")
            reply.error =
                tr("%1's safety filter blocked the answer. Edit the text and try again.").arg(request.provider);
        else if (finishReason == "length" || finishReason == "max_tokens")
            reply.error = tr("%1 ran out of answer length. Shorten the text and try again.").arg(request.provider);
        else
            reply.error = tr("%1 sent an empty answer (finish reason: %2%3). Start of the answer: %4")
                              .arg(request.provider, finishReason.isEmpty() ? QString("none") : finishReason,
                                   parseError.error != QJsonParseError::NoError ? ", not valid JSON" : "",
                                   QString::fromUtf8(data.left(300)));
    }
    return reply;
}

QStringList listAiModels(const QString &provider, const QString &key)
{
    QNetworkRequest http(QUrl(baseUrl(provider) + "models"));
    authorize(&http, provider, key);
    QNetworkAccessManager manager;
    QNetworkReply *network = manager.get(http);
    QStringList models;
    if (waitFor(network, {}, 30000) && network->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200)
    {
        static const QRegularExpression notForText(
            R"((whisper|tts|audio|realtime|transcribe|image|embedding|guard|safeguard|moderation|orpheus|search|computer|dall-e|sora|aqa|imagen|veo|live))");
        for (const auto &value : QJsonDocument::fromJson(network->readAll()).object().value("data").toArray())
        {
            QString id = value.toObject().value("id").toString();
            if (id.startsWith("models/"))
                id = id.mid(7);
            if (!id.isEmpty() && !notForText.match(id).hasMatch())
                models.push_back(id);
        }
    }
    network->deleteLater();
    models.sort();
    return models;
}

QString pickAiModel(const QString &provider, const QStringList &models, bool lighter)
{
    if (models.isEmpty())
        return QString();
    // The model with the highest version number among the names that match
    auto newest = [&models](const QRegularExpression &pattern) {
        QString best;
        double bestVersion = -1;
        for (const auto &model : models)
        {
            const auto m = pattern.match(model);
            if (!m.hasMatch())
                continue;
            const double v = m.captured(1).toDouble();
            if (v > bestVersion)
            {
                bestVersion = v;
                best = model;
            }
        }
        return best;
    };
    if (provider == "Gemini")
        return newest(QRegularExpression(lighter ? R"(^gemini-(\d+(?:\.\d+)?)-flash-lite$)"
                                                 : R"(^gemini-(\d+(?:\.\d+)?)-flash$)"));
    if (provider == "Groq")
    {
        if (lighter)
            return models.contains("openai/gpt-oss-20b")
                       ? QString("openai/gpt-oss-20b")
                       : newest(QRegularExpression(R"(^llama-(\d+(?:\.\d+)?).*instant)"));
        return models.contains("openai/gpt-oss-120b")
                   ? QString("openai/gpt-oss-120b")
                   : newest(QRegularExpression(R"(^llama-(\d+(?:\.\d+)?).*versatile)"));
    }
    if (provider == "OpenAI")
        return newest(
            QRegularExpression(lighter ? R"(^gpt-(\d+(?:\.\d+)?)-(luna|mini)$)" : R"(^gpt-(\d+(?:\.\d+)?)-sol$)"));
    if (provider == "Claude")
        return newest(
            QRegularExpression(lighter ? R"(^claude-haiku-(\d+(?:-\d+)?)$)" : R"(^claude-sonnet-(\d+(?:-\d+)?)$)"));
    return QString();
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

QString loadAiKey(const QString &provider)
{
    if (!qEnvironmentVariable("CPEDITOR_AI_TEST_URL").isEmpty())
        return "test-key"; // CP Editor's own tests with a mock server
    return keychainGet(KEYCHAIN_SERVICE, provider);
}

bool saveAiKey(const QString &provider, const QString &key)
{
    return keychainSet(KEYCHAIN_SERVICE, provider, key.trimmed());
}

bool removeAiKey(const QString &provider)
{
    return keychainRemove(KEYCHAIN_SERVICE, provider);
}
} // namespace Util
