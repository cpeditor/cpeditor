/*
 * This file is part of CP Editor.
 */

#include "Extensions/SubmissionStore.hpp"
#include <QDateTime>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>

namespace Extensions
{
namespace
{
struct Entry
{
    QString url, language, source;
    bool autoSubmit = false;
    qint64 expiresAt;
    bool done;
};

QHash<QString, Entry> &entries()
{
    static QHash<QString, Entry> map;
    return map;
}

const qint64 LIFETIME_MS = 10LL * 60 * 1000;

void dropExpired()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (auto it = entries().begin(); it != entries().end();)
    {
        if (it->expiresAt < now)
            it = entries().erase(it);
        else
            ++it;
    }
}
} // namespace

QString SubmissionStore::add(const QString &url, const QString &language, const QString &source, bool autoSubmit)
{
    dropExpired();
    QString token;
    for (int i = 0; i < 4; ++i)
        token += QString("%1").arg(QRandomGenerator::system()->generate(), 8, 16, QChar('0'));
    entries().insert(token,
                     {url, language, source, autoSubmit, QDateTime::currentMSecsSinceEpoch() + LIFETIME_MS, false});
    return token;
}

QByteArray SubmissionStore::job(const QString &token)
{
    dropExpired();
    auto it = entries().find(token);
    if (it == entries().end() || it->done)
        return QByteArray();
    QJsonObject obj;
    obj["token"] = token;
    obj["url"] = it->url;
    obj["language"] = it->language;
    obj["source"] = it->source;
    obj["autoSubmit"] = it->autoSubmit;
    return QJsonDocument(obj).toJson(QJsonDocument::Compact);
}

bool SubmissionStore::finish(const QString &token)
{
    dropExpired();
    auto it = entries().find(token);
    if (it == entries().end() || it->done)
        return false;
    it->done = true;
    return true;
}
} // namespace Extensions
