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

#ifndef UTIL_GITHUBAI_HPP
#define UTIL_GITHUBAI_HPP

#include <QByteArray>
#include <QString>
#include <functional>

namespace Util
{
// GitHub Models (free, rate limited): https://models.github.ai/inference/chat/completions
struct AiRequest
{
    QString token;
    QString model; // e.g. "openai/gpt-4.1"
    QString system;
    QString user;
    QByteArray imagePng; // optional picture of the statement (PDF page or screenshot)
    int maxTokens = 3500;
    std::function<bool()> cancelled;
};

struct AiReply
{
    bool ok = false;
    bool rateLimited = false;  // the free daily / per-minute limit was reached (HTTP 429)
    bool unauthorized = false; // the token is wrong, expired or lacks "Models: Read-only" (HTTP 401 / 403)
    bool cancelled = false;
    QString text;
    QString error;
};

AiReply askGitHubAI(const AiRequest &request);

// The code of the ```cpp block whose first lines contain marker (e.g. "REFERENCE"); the first block if marker is empty
QString codeBlock(const QString &reply, const QString &marker = QString());

// The token kept in the macOS Keychain (service "CP Editor GitHub Models")
QString loadGitHubToken();
bool saveGitHubToken(const QString &token);
bool removeGitHubToken();
} // namespace Util

#endif // UTIL_GITHUBAI_HPP
