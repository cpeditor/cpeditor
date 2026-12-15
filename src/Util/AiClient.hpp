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

#ifndef UTIL_AICLIENT_HPP
#define UTIL_AICLIENT_HPP

#include <QByteArray>
#include <QList>
#include <QNetworkReply>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <functional>
#include <memory>

class QObject;

namespace Util
{
// An AI service you have an API key for
struct AiProvider
{
    QString id;           // "Gemini", "Groq", "OpenAI", "Claude", or "custom:<name>" (the AI/Provider setting)
    QString name;         // shown to you
    QString keyUrl;       // where to get a key (empty for custom ones)
    QString defaultModel; // a good model for code
    QString visionModel;  // used when a photo is sent and the chosen model cannot read pictures (empty: same)
    QString baseUrl;      // custom ones: the OpenAI-compatible base URL, e.g. https://integrate.api.nvidia.com/v1
    bool custom = false;
    bool photos = true; // custom ones: whether the model reads pictures
};

// The built-in services, then the custom ones you added (any OpenAI-compatible URL)
QList<AiProvider> aiProviders();
AiProvider aiProvider(const QString &id); // unknown ids give Gemini

// Custom services, kept in the AI/Custom Providers setting (the key goes to the Keychain separately)
QString customAiProviderId(const QString &name);
void saveCustomAiProvider(const AiProvider &provider);
void removeCustomAiProvider(const QString &id);

// The models to try, in order, when the free limit of the current model is reached (you choose them)
QStringList backupAiModels(const QString &provider);
void setBackupAiModels(const QString &provider, const QStringList &models);

// Whether this model of this service reads pictures
bool aiReadsPictures(const QString &provider, const QString &model);

// The provider and model chosen in Preferences > Extensions > AI
QString currentAiProvider();
QString currentAiModel(const QString &provider);
void setCurrentAiModel(const QString &provider, const QString &model);

struct AiRequest
{
    QString provider;
    QString key;
    QString model;
    QString system;
    QString user;
    QByteArray imagePng;     // optional photo (statement screenshot, PDF page)
    QString reasoningEffort; // "low", "medium", "high"; only sent to models that support it
    std::function<bool()> cancelled;
};

struct AiReply
{
    bool ok = false;
    bool rateLimited = false;  // the free limit was reached (HTTP 429)
    bool unauthorized = false; // the key is wrong or was deleted
    bool modelMissing = false; // this model name does not exist (any more)
    bool photoDropped = false; // the model cannot read pictures, so only the text was sent
    bool cancelled = false;
    QString text;
    QString error;
};

// Without waiting: done() runs later, unless context is destroyed first (then the request is stopped).
// Abort the returned reply to stop it (done() then gets a cancelled reply).
QNetworkReply *askAIAsync(const AiRequest &request, QObject *context, const std::function<void(const AiReply &)> &done);
QNetworkReply *listAiModelsAsync(const QString &provider, const QString &key, QObject *context,
                                 const std::function<void(const QStringList &models, const QString &error)> &done);
QStringList cachedAiModels(const QString &provider); // the last list fetched in this run, or empty

AiReply askAI(const AiRequest &request);

// The models this key can use, as the service lists them. Empty on errors.
QStringList listAiModels(const QString &provider, const QString &key);

// A good replacement from the list when a model is retired or its free limit is reached (lighter = a faster one)
QString pickAiModel(const QString &provider, const QStringList &models, bool lighter);

// The code of the ```cpp block whose first lines contain marker (e.g. "REFERENCE"); the first block if marker is empty
QString codeBlock(const QString &reply, const QString &marker = QString());

// API keys, one per provider, kept in the macOS Keychain
QString loadAiKey(const QString &provider);
bool saveAiKey(const QString &provider, const QString &key);
bool removeAiKey(const QString &provider);
// When the free limit is reached or the model is gone: the next choice (your backup models, a lighter model,
// then another service you have a key for). False when there is none.
// True for a couple of minutes after the model hit its free limit
bool isAiModelLimited(const QString &provider, const QString &model);
bool nextAiChoice(QString *provider, QString *key, QString *model, QSet<QString> *tried, bool lighter,
                  bool otherServices, const std::function<void(const QString &)> &log);

// A request that switches model or service by itself when limited; stop() cancels it
struct AiCall
{
    QPointer<QNetworkReply> reply;
    bool stopped = false;
    void stop();
};
std::shared_ptr<AiCall> askAIWithFallback(const AiRequest &request, QObject *context,
                                          const std::function<void(const QString &)> &log,
                                          const std::function<void(const AiReply &, const QString &provider,
                                                                   const QString &model)> &done);
} // namespace Util

#endif // UTIL_AICLIENT_HPP
