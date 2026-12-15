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
#include <QDateTime>
#include <QHash>
#include <QSet>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QTimer>
#include <memory>

namespace Util
{
namespace
{
const char *const KEYCHAIN_SERVICE = "CP Editor AI Key";

void saveSoon();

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
    if (provider.startsWith("custom:"))
    {
        QString url = aiProvider(provider).baseUrl.trimmed();
        if (url.endsWith("/chat/completions"))
            url.chop(16);
        return url.endsWith('/') ? url : url + '/';
    }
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

QJsonArray customProviders()
{
    return QJsonDocument::fromJson(SettingsManager::get("AI/Custom Providers").toString().toUtf8()).array();
}

void setCustomProviders(const QJsonArray &list)
{
    SettingsManager::set("AI/Custom Providers", QString::fromUtf8(QJsonDocument(list).toJson(QJsonDocument::Compact)));
    saveSoon();
}

QString displayName(const QString &provider)
{
    return aiProvider(provider).name;
}

// One network manager for all requests (less memory than one per request)
QNetworkAccessManager *network()
{
    static QNetworkAccessManager *manager = new QNetworkAccessManager(QCoreApplication::instance());
    return manager;
}

// Keys read from the Keychain once per run, so macOS asks at most once
QHash<QString, QString> &keyCache()
{
    static QHash<QString, QString> cache;
    return cache;
}

// Models that hit their free limit, and until when (ms since epoch): skipped for a while
QHash<QString, qint64> &limitedUntil()
{
    static QHash<QString, qint64> until;
    return until;
}

// Model lists, fetched once per run (↻ fetches again)
QHash<QString, QStringList> &modelCache()
{
    static QHash<QString, QStringList> cache;
    return cache;
}

// Writes the settings to disk shortly after a change, so closing CP Editor by force loses nothing
void saveSoon()
{
    static QTimer *timer = nullptr;
    if (timer == nullptr)
    {
        timer = new QTimer(QCoreApplication::instance());
        timer->setSingleShot(true);
        timer->setInterval(800);
        QObject::connect(timer, &QTimer::timeout, [] { SettingsManager::saveSettings(QString()); });
    }
    timer->start();
}

struct Prepared
{
    QNetworkRequest http;
    QByteArray body;
    QString provider, model, name;
    bool claude = false;
};

Prepared prepare(const AiRequest &request, AiReply *reply)
{
    Prepared p;
    p.claude = request.provider == "Claude";
    p.provider = request.provider;
    p.name = displayName(request.provider);
    p.model = request.model;
    QByteArray image = request.imagePng;
    QString user = request.user;
    if (!image.isEmpty() && !aiReadsPictures(request.provider, p.model))
    {
        if (!aiProvider(request.provider).visionModel.isEmpty())
        {
            p.model = aiProvider(request.provider).visionModel; // this model cannot read the photo
        }
        else
        {
            image.clear(); // a service marked "no photos": send the text only
            reply->photoDropped = true;
            user += "\n\n(A photo was attached, but this model cannot read pictures; use the text above.)";
        }
    }

    QJsonObject body{{"model", p.model}};
    if (p.claude)
    {
        QJsonArray content;
        if (!image.isEmpty())
            content.append(
                QJsonObject{{"type", "image"},
                            {"source", QJsonObject{{"type", "base64"},
                                                   {"media_type", "image/png"},
                                                   {"data", QString::fromLatin1(image.toBase64())}}}});
        content.append(QJsonObject{{"type", "text"}, {"text", user}});
        body["system"] = request.system;
        body["max_tokens"] = 16000;
        body["messages"] = QJsonArray{QJsonObject{{"role", "user"}, {"content", content}}};
    }
    else
    {
        QJsonArray messages;
        messages.append(QJsonObject{{"role", "system"}, {"content", request.system}});
        if (image.isEmpty())
        {
            messages.append(QJsonObject{{"role", "user"}, {"content", user}});
        }
        else
        {
            QJsonArray content;
            content.append(QJsonObject{{"type", "text"}, {"text", user}});
            content.append(QJsonObject{
                {"type", "image_url"},
                {"image_url",
                 QJsonObject{{"url", "data:image/png;base64," + QString::fromLatin1(image.toBase64())}}}});
            messages.append(QJsonObject{{"role", "user"}, {"content", content}});
        }
        body["messages"] = messages;
        if (!request.reasoningEffort.isEmpty() && acceptsReasoningEffort(request.provider, p.model))
            body["reasoning_effort"] = request.reasoningEffort;
    }
    p.body = QJsonDocument(body).toJson(QJsonDocument::Compact);
    p.http = QNetworkRequest(QUrl(baseUrl(request.provider) + (p.claude ? "messages" : "chat/completions")));
    authorize(&p.http, request.provider, request.key);
    p.http.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    p.http.setTransferTimeout(300000);
    return p;
}

void finish(const Prepared &p, QNetworkReply *network, AiReply *reply)
{
    const QString &name = p.name;
    const QString &model = p.model;
    const bool claude = p.claude;
    const int status = network->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QByteArray data = network->isOpen() ? network->readAll() : QByteArray();
    const QString networkError = network->errorString();
    if (network->error() == QNetworkReply::OperationCanceledError && status == 0)
    {
        reply->cancelled = true;
        reply->error = tr("Stopped.");
        return;
    }
    if (network->error() == QNetworkReply::TimeoutError)
    {
        reply->error = tr("%1 did not answer within 5 minutes.").arg(name);
        return;
    }
    if (status != 200)
    {
        const QString message = errorMessage(data);
        if (status == 429 || message.contains("rate limit", Qt::CaseInsensitive) ||
            message.contains("quota", Qt::CaseInsensitive))
        {
            reply->rateLimited = true;
            limitedUntil().insert(p.provider + "|" + model, QDateTime::currentMSecsSinceEpoch() + 120000);
            reply->error = tr("The free limit of %1 (%2) is reached for now: %3").arg(name, model, message);
        }
        else if (status == 401 || status == 403 || message.contains("API key", Qt::CaseInsensitive))
        {
            reply->unauthorized = true;
            reply->error = tr("%1 refused the API key. Set a new key. (%2)").arg(name, message);
        }
        else if (status == 404 || (message.contains("model", Qt::CaseInsensitive) &&
                                   (message.contains("not found", Qt::CaseInsensitive) ||
                                    message.contains("does not exist", Qt::CaseInsensitive) ||
                                    message.contains("decommissioned", Qt::CaseInsensitive))))
        {
            reply->modelMissing = true;
            reply->error = tr("The model %1 is not available: %2").arg(model, message);
        }
        else
        {
            reply->error = tr("%1 request failed (%2): %3")
                              .arg(name)
                              .arg(status)
                              .arg(message.isEmpty() ? (status == 0 ? networkError : QString::fromUtf8(data.left(300)))
                                                     : message);
        }
        return;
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
                reply->text += part.toObject().value("text").toString();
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
                reply->text += content.toString();
            }
            else if (content.isArray()) // content parts: [{"type": "text", "text": "..."}]
            {
                for (const auto &part : content.toArray())
                    reply->text += part.toObject().value("text").toString();
            }
            if (reply->text.isEmpty() && message.value("refusal").isString())
                reply->error = tr("%1 refused: %2").arg(name, message.value("refusal").toString());
            if (!reply->text.isEmpty())
                break;
        }
    }
    reply->ok = !reply->text.trimmed().isEmpty();
    if (!reply->ok && reply->error.isEmpty())
    {
        if (finishReason == "content_filter" || finishReason == "refusal")
            reply->error =
                tr("%1's safety filter blocked the answer. Edit the text and try again.").arg(name);
        else if (finishReason == "length" || finishReason == "max_tokens")
            reply->error = tr("%1 ran out of answer length. Shorten the text and try again.").arg(name);
        else
            reply->error = tr("%1 sent an empty answer (finish reason: %2%3). Start of the answer: %4")
                              .arg(name, finishReason.isEmpty() ? QString("none") : finishReason,
                                   parseError.error != QJsonParseError::NoError ? ", not valid JSON" : "",
                                   QString::fromUtf8(data.left(300)));
    }
}
} // namespace

bool aiReadsPictures(const QString &provider, const QString &model)
{
    if (provider.startsWith("custom:"))
        return aiProvider(provider).photos;
    if (provider == "Groq")
        return model.contains("qwen") || model.contains("llama-4") || model.contains("vision") ||
               model.contains("scout") || model.contains("maverick");
    return true; // Gemini, current OpenAI and Claude models read pictures
}

QList<AiProvider> aiProviders()
{
    static const QList<AiProvider> builtIn = {
        {"Gemini", "Google AI Studio (Gemini)", "https://aistudio.google.com/apikey", "gemini-3.8-flash", QString()},
        {"Groq", "Groq", "https://console.groq.com/keys", "openai/gpt-oss-120b", "qwen/qwen3.8-27b"},
        {"OpenAI", "OpenAI", "https://platform.openai.com/api-keys", "gpt-6.2-sol", QString()},
        {"Claude", "Claude (Anthropic)", "https://console.anthropic.com/settings/keys", "claude-sonnet-5-5", QString()},
    };
    QList<AiProvider> providers = builtIn;
    for (const auto &value : customProviders())
    {
        const QJsonObject o = value.toObject();
        AiProvider p;
        p.name = o.value("name").toString().trimmed();
        if (p.name.isEmpty())
            continue;
        p.id = customAiProviderId(p.name);
        p.baseUrl = o.value("url").toString().trimmed();
        p.defaultModel = o.value("model").toString().trimmed();
        p.photos = o.value("photos").toBool(false);
        p.custom = true;
        providers.push_back(p);
    }
    return providers;
}

AiProvider aiProvider(const QString &id)
{
    const auto providers = aiProviders();
    for (const auto &p : providers)
    {
        if (p.id == id)
            return p;
    }
    return providers.first();
}

QString customAiProviderId(const QString &name)
{
    return "custom:" + name.trimmed();
}

void saveCustomAiProvider(const AiProvider &provider)
{
    QJsonArray list = customProviders();
    const QJsonObject entry{{"name", provider.name.trimmed()},
                            {"url", provider.baseUrl.trimmed()},
                            {"model", provider.defaultModel.trimmed()},
                            {"photos", provider.photos}};
    for (int i = 0; i < list.size(); ++i)
    {
        if (customAiProviderId(list.at(i).toObject().value("name").toString()) == customAiProviderId(provider.name))
        {
            list.replace(i, entry);
            setCustomProviders(list);
            return;
        }
    }
    list.append(entry);
    setCustomProviders(list);
}

void removeCustomAiProvider(const QString &id)
{
    QJsonArray list = customProviders();
    for (int i = list.size() - 1; i >= 0; --i)
    {
        if (customAiProviderId(list.at(i).toObject().value("name").toString()) == id)
            list.removeAt(i);
    }
    setCustomProviders(list);
    setBackupAiModels(id, {});
    modelCache().remove(id);
}

QStringList backupAiModels(const QString &provider)
{
    const QJsonObject all =
        QJsonDocument::fromJson(SettingsManager::get("AI/Backup Models").toString().toUtf8()).object();
    QStringList models;
    for (const auto &v : all.value(provider).toArray())
    {
        if (!v.toString().trimmed().isEmpty())
            models.push_back(v.toString().trimmed());
    }
    return models;
}

void setBackupAiModels(const QString &provider, const QStringList &models)
{
    QJsonObject all = QJsonDocument::fromJson(SettingsManager::get("AI/Backup Models").toString().toUtf8()).object();
    if (models.isEmpty())
        all.remove(provider);
    else
        all.insert(provider, QJsonArray::fromStringList(models));
    SettingsManager::set("AI/Backup Models", QString::fromUtf8(QJsonDocument(all).toJson(QJsonDocument::Compact)));
    saveSoon();
}

QString currentAiProvider()
{
    return aiProvider(SettingsManager::get("AI/Provider").toString()).id;
}

QString currentAiModel(const QString &provider)
{
    if (provider.startsWith("custom:"))
        return aiProvider(provider).defaultModel;
    const QString model = SettingsManager::get(QString("AI/%1 Model").arg(provider)).toString().trimmed();
    return model.isEmpty() ? aiProvider(provider).defaultModel : model;
}

void setCurrentAiModel(const QString &provider, const QString &model)
{
    if (provider.startsWith("custom:"))
    {
        AiProvider p = aiProvider(provider);
        if (p.id != provider)
            return;
        p.defaultModel = model;
        saveCustomAiProvider(p);
        return;
    }
    SettingsManager::set(QString("AI/%1 Model").arg(provider), model);
    saveSoon();
}

AiReply askAI(const AiRequest &request)
{
    AiReply reply;
    const Prepared p = prepare(request, &reply);
    QNetworkReply *net = network()->post(p.http, p.body);
    if (!waitFor(net, request.cancelled, 300000))
    {
        reply.cancelled = request.cancelled && request.cancelled();
        reply.error = reply.cancelled ? tr("Stopped.") : tr("%1 did not answer within 5 minutes.").arg(p.name);
        net->abort();
        net->deleteLater();
        return reply;
    }
    finish(p, net, &reply);
    net->deleteLater();
    return reply;
}

QNetworkReply *askAIAsync(const AiRequest &request, QObject *context, const std::function<void(const AiReply &)> &done)
{
    auto reply = std::make_shared<AiReply>();
    const Prepared p = prepare(request, reply.get());
    QNetworkReply *net = network()->post(p.http, p.body);
    QObject::connect(net, &QNetworkReply::finished, context, [p, net, reply, done] {
        finish(p, net, reply.get());
        net->deleteLater();
        done(*reply);
    });
    // The answer is dropped (and the request stopped) when the window that asked is closed
    QObject::connect(context, &QObject::destroyed, net, [net] {
        net->disconnect();
        net->abort();
        net->deleteLater();
    });
    return net;
}


namespace
{
QStringList parseModels(QNetworkReply *network)
{
    QStringList models;
    if (network->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200)
        return models;
    static const QRegularExpression notForText(
        R"((whisper|tts|audio|realtime|transcribe|image|embedding|embed|rerank|guard|safeguard|moderation|orpheus|search|computer|dall-e|sora|aqa|imagen|veo|live|flux|stable-diffusion|parse|ocr|clip|reward))");
    for (const auto &value : QJsonDocument::fromJson(network->readAll()).object().value("data").toArray())
    {
        QString id = value.toObject().value("id").toString();
        if (id.startsWith("models/"))
            id = id.mid(7);
        if (!id.isEmpty() && !notForText.match(id).hasMatch())
            models.push_back(id);
    }
    models.sort();
    models.removeDuplicates();
    return models;
}

QNetworkRequest modelsRequest(const QString &provider, const QString &key)
{
    QNetworkRequest http(QUrl(baseUrl(provider) + "models"));
    authorize(&http, provider, key);
    http.setTransferTimeout(15000);
    return http;
}
} // namespace

QStringList listAiModels(const QString &provider, const QString &key)
{
    if (modelCache().contains(provider))
        return modelCache().value(provider);
    QNetworkReply *net = network()->get(modelsRequest(provider, key));
    QStringList models;
    if (waitFor(net, {}, 15000))
        models = parseModels(net);
    else
        net->abort();
    net->deleteLater();
    if (!models.isEmpty())
        modelCache().insert(provider, models);
    return models;
}

QStringList cachedAiModels(const QString &provider)
{
    return modelCache().value(provider);
}

QNetworkReply *listAiModelsAsync(const QString &provider, const QString &key, QObject *context,
                                 const std::function<void(const QStringList &, const QString &)> &done)
{
    QNetworkReply *net = network()->get(modelsRequest(provider, key));
    QObject::connect(net, &QNetworkReply::finished, context, [provider, net, done] {
        const QStringList models = parseModels(net);
        QString error;
        if (models.isEmpty())
        {
            const int status = net->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (net->error() == QNetworkReply::OperationCanceledError && status == 0)
                error = tr("Stopped.");
            else if (net->error() == QNetworkReply::TimeoutError)
                error = tr("No answer within 15 seconds.");
            else
                error = status == 0 ? net->errorString() : tr("HTTP %1").arg(status);
        }
        else
        {
            modelCache().insert(provider, models);
        }
        net->deleteLater();
        done(models, error);
    });
    QObject::connect(context, &QObject::destroyed, net, [net] {
        net->disconnect();
        net->abort();
        net->deleteLater();
    });
    return net;
}

QString pickAiModel(const QString &provider, const QStringList &models, bool lighter)
{
    if (models.isEmpty())
        return QString();
    if (provider.startsWith("custom:"))
        return QString(); // custom services: only the backup models you chose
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
    if (!keyCache().contains(provider))
        keyCache().insert(provider, keychainGet(KEYCHAIN_SERVICE, provider));
    return keyCache().value(provider);
}

bool saveAiKey(const QString &provider, const QString &key)
{
    keyCache().insert(provider, key.trimmed());
    modelCache().remove(provider);
    return keychainSet(KEYCHAIN_SERVICE, provider, key.trimmed());
}

bool removeAiKey(const QString &provider)
{
    keyCache().insert(provider, QString());
    modelCache().remove(provider);
    return keychainRemove(KEYCHAIN_SERVICE, provider);
}
} // namespace Util

namespace Util
{
bool isAiModelLimited(const QString &provider, const QString &model)
{
    return limitedUntil().value(provider + "|" + model, 0) > QDateTime::currentMSecsSinceEpoch();
}

bool nextAiChoice(QString *provider, QString *key, QString *model, QSet<QString> *tried, bool lighter,
                  bool otherServices, const std::function<void(const QString &)> &log)
{
    tried->insert(*provider + "|" + *model);
    // 1. The backup models you chose for this service
    for (const auto &backup : backupAiModels(*provider))
    {
        if (!tried->contains(*provider + "|" + backup))
        {
            log(tr("Switching to %1.").arg(backup));
            *model = backup;
            return true;
        }
    }
    // 2. A lighter (or the newest) model of a built-in service
    if (!aiProvider(*provider).custom)
    {
        const QString other = pickAiModel(*provider, listAiModels(*provider, *key), lighter);
        if (!other.isEmpty() && !tried->contains(*provider + "|" + other))
        {
            log(tr("Switching to %1.").arg(other));
            *model = other;
            return true;
        }
    }
    // 3. Another service you have a key for
    if (!otherServices || !SettingsManager::get("AI/Use Another Provider When Limited").toBool())
        return false;
    for (const auto &other : aiProviders())
    {
        const QString otherModel = currentAiModel(other.id);
        if (other.id == *provider || otherModel.isEmpty() || tried->contains(other.id + "|" + otherModel))
            continue;
        const QString otherKey = loadAiKey(other.id);
        if (otherKey.isEmpty())
            continue;
        log(tr("Switching to %1 (%2).").arg(other.name, otherModel));
        *provider = other.id;
        *key = otherKey;
        *model = otherModel;
        return true;
    }
    return false;
}

namespace
{
struct FallbackState
{
    AiRequest request;
    QSet<QString> tried;
    QObject *context = nullptr;
    std::function<void(const QString &)> log;
    std::function<void(const AiReply &, const QString &, const QString &)> done;
    std::shared_ptr<AiCall> call;
    int switches = 0;
};

void sendWithFallback(const std::shared_ptr<FallbackState> &state)
{
    // A model that hit its limit a moment ago: go straight to the next choice
    if (isAiModelLimited(state->request.provider, state->request.model) &&
        nextAiChoice(&state->request.provider, &state->request.key, &state->request.model, &state->tried, true, true,
                     state->log))
    {
        sendWithFallback(state);
        return;
    }
    state->call->reply = askAIAsync(state->request, state->context, [state](const AiReply &reply) {
        state->call->reply = nullptr;
        if (reply.photoDropped)
            state->log(tr("%1 cannot read photos: only the text was sent.").arg(state->request.model));
        if ((reply.rateLimited || reply.modelMissing) && !state->call->stopped && state->switches < 6)
        {
            state->log(reply.error.left(300));
            if (nextAiChoice(&state->request.provider, &state->request.key, &state->request.model, &state->tried,
                             true, reply.rateLimited, state->log))
            {
                ++state->switches;
                state->log(tr("Asking %1 (%2)...").arg(aiProvider(state->request.provider).name,
                                                        state->request.model));
                sendWithFallback(state);
                return;
            }
        }
        if (reply.unauthorized)
            removeAiKey(state->request.provider);
        state->done(reply, state->request.provider, state->request.model);
    });
}
} // namespace

void AiCall::stop()
{
    stopped = true;
    if (!reply.isNull())
        reply->abort();
}

std::shared_ptr<AiCall> askAIWithFallback(const AiRequest &request, QObject *context,
                                          const std::function<void(const QString &)> &log,
                                          const std::function<void(const AiReply &, const QString &provider,
                                                                   const QString &model)> &done)
{
    auto state = std::make_shared<FallbackState>();
    state->request = request;
    state->context = context;
    state->log = log;
    state->done = done;
    state->call = std::make_shared<AiCall>();
    sendWithFallback(state);
    return state->call;
}
} // namespace Util
