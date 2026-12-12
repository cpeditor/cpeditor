/*
 * Keeps solutions waiting to be submitted by the Competitive Companion browser extension.
 *
 * This file is part of CP Editor.
 */

#ifndef SUBMISSIONSTORE_HPP
#define SUBMISSIONSTORE_HPP

#include <QByteArray>
#include <QString>

namespace Extensions
{
class SubmissionStore
{
  public:
    // Stores a solution for a few minutes and returns the one-time token for it
    static QString add(const QString &url, const QString &language, const QString &source, bool autoSubmit = false);
    // JSON for the token, or an empty array if it is unknown, expired or already submitted
    static QByteArray job(const QString &token);
    // Marks the token as submitted. Returns false if it was unknown, expired or already used.
    static bool finish(const QString &token);
};
} // namespace Extensions

#endif // SUBMISSIONSTORE_HPP
