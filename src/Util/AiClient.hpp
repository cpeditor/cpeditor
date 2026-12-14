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
#include <QString>
#include <QStringList>
#include <functional>

namespace Util
{
// Google Gemini API (free tier with a key from Google AI Studio), through its OpenAI-compatible endpoint
struct AiRequest
{
    QString key;
    QString model; // e.g. "gemini-3.8-flash"
    QString system;
    QString user;
    QByteArray imagePng;     // optional picture of the statement (PDF page or screenshot)
    QString reasoningEffort; // "low", "medium", "high" or empty
    std::function<bool()> cancelled;
};

struct AiReply
{
    bool ok = false;
    bool rateLimited = false;  // the free limit was reached (HTTP 429)
    bool unauthorized = false; // the key is wrong or was deleted (HTTP 400 / 401 / 403 about the key)
    bool modelMissing = false; // this model name does not exist (any more)
    bool cancelled = false;
    QString text;
    QString error;
};

AiReply askAI(const AiRequest &request);

// The Gemini models this key can use (names like "gemini-3.8-flash"), newest first. Empty on errors.
QStringList listAiModels(const QString &key);

// The best model from the list: the newest Flash (lite = the newest Flash-Lite), or empty
QString pickAiModel(const QStringList &models, bool lite);

// The code of the ```cpp block whose first lines contain marker (e.g. "REFERENCE"); the first block if marker is empty
QString codeBlock(const QString &reply, const QString &marker = QString());

// The API key kept in the macOS Keychain
QString loadAiKey();
bool saveAiKey(const QString &key);
bool removeAiKey();
} // namespace Util

#endif // UTIL_AICLIENT_HPP
