/*
 * Copyright (C) 2019-2021 Ashar Khan <ashar786khan@gmail.com>
 *
 * This file is part of CP Editor.
 *
 * CP Editor is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * I will not be responsible if CP Editor behaves in unexpected way and
 * causes your ratings to go down and or lose any important contest.
 *
 * Believe Software is "Software" and it isn't immune to bugs.
 *
 */

#ifndef LANGUAGE_SERVER_H
#define LANGUAGE_SERVER_H

#include "Editor/CodeEditor.hpp"
#include <QJsonObject>
#include <QPointer>
#include <QProcess>
#include <QTimer>
#include <optional>

class MessageLogger;
class LSPClient;

namespace Extensions
{
class LanguageServer : public QObject
{
    Q_OBJECT

  public:
    explicit LanguageServer(QString const &lang);
    ~LanguageServer() override;

    void openDocument(QString const &path, Editor::CodeEditor *editor, MessageLogger *log);
    void closeDocument();
    void requestLinting();

    bool isDocumentOpen() const;

    void updateSettings();
    void updatePath(QString const &);

  private slots:
    void onLSPServerNotificationArrived(QString const &method, QJsonObject const &param);
    void onLSPServerResponseArrived(const QJsonValue &id, const QJsonValue &result);
    void onLSPServerRequestArrived(const QString &method, const QJsonValue &params, const QJsonValue &id);
    void onLSPServerErrorArrived(const QJsonValue &id, const QJsonObject &error);
    void onLSPServerProcessError(QProcess::ProcessError const &error);
    void onLSPServerProcessFinished(int exitCode, QProcess::ExitStatus status);
    void onLSPServerNewStderr(const QString &content);

  private:
    void createClient();
    void stopClient();
    void discardFailedClient();
    void resetClientState();
    bool lintingEnabled() const;
    bool autocompleteEnabled() const;

    static Editor::CodeEditor::SeverityLevel lspSeverity(int in);
    void initializeLSP();
    void openServerDocument();
    bool synchronizeDocument();
    void queueCompletion(const QString &triggerCharacter);
    void requestCompletion();
    void cancelCompletion();
    bool completionIsCurrent() const;

    struct CompletionRequest
    {
        int revision;
        int position;
        QString triggerCharacter;
        QString id;
    };

    QPointer<Editor::CodeEditor> m_editor;
    QPointer<MessageLogger> logger;
    LSPClient *lsp = nullptr;
    const QString language;
    QString openFile;
    QString documentUri;
    QString synchronizedText;
    QString initializeRequestId;
    QJsonObject serverCapabilities;
    bool initialized = false;
    bool serverDocumentOpen = false;
    int documentVersion = 0;
    QTimer completionTimer;
    QMetaObject::Connection completionConnection;
    QMetaObject::Connection cancellationConnection;
    std::optional<CompletionRequest> completionRequest;
};
} // namespace Extensions

#endif // !LANGUAGE_SERVER_H
