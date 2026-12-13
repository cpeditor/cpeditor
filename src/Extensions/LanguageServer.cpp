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
#include "LanguageServer.hpp"
#include "Core/EventLogger.hpp"
#include "Core/MessageLogger.hpp"
#include "Settings/SettingsManager.hpp"
#include "Util/ProcessUtil.hpp"
#include "third_party/lsp-cpp/include/LSPClient.hpp"
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTextBlock>
#include <QUrl>

namespace Extensions
{
namespace
{
constexpr int fullSync = 1;
constexpr int incrementalSync = 2;

bool isIdentifierCharacter(QChar ch)
{
    return ch.isLetterOrNumber() || ch.isMark() || ch == '_';
}

int documentPosition(const QTextDocument &document, const QJsonValue &position)
{
    const auto object = position.toObject();
    const auto block = document.findBlockByNumber(object.value("line").toInt(-1));
    const int offset = object.value("character").toInt(-1);
    if (!block.isValid() || offset < 0)
        return -1;
    return block.position() + qMin(offset, block.length() - 1);
}

std::optional<Editor::CompletionEdit> completionEdit(const QTextDocument &document, const QJsonObject &edit)
{
    const auto text = edit.value("newText");
    const auto range = edit.value("range").toObject();
    const int start = documentPosition(document, range.value("start"));
    const int end = documentPosition(document, range.value("end"));
    if (!text.isString() || start < 0 || end < start)
        return std::nullopt;
    return Editor::CompletionEdit{start, end, text.toString()};
}

QList<Editor::CompletionCandidate> completionCandidates(const QJsonValue &result, const QTextCursor &cursor)
{
    const auto items = result.isArray() ? result.toArray() : result.toObject().value("items").toArray();
    const auto block = cursor.block();
    const auto line = block.text();
    const int offset = cursor.positionInBlock();
    int start = offset;
    int end = offset;
    while (start > 0 && isIdentifierCharacter(line.at(start - 1)))
        --start;
    while (end < line.size() && isIdentifierCharacter(line.at(end)))
        ++end;

    QList<Editor::CompletionCandidate> candidates;
    for (const auto &value : items)
    {
        const auto item = value.toObject();
        const auto label = item.value("label").toString();
        if (label.isEmpty() || item.value("insertTextFormat").toInt(1) != 1)
            continue;

        Editor::CompletionEdit primary{block.position() + start, block.position() + end,
                                       item.value("insertText").toString(label)};
        if (item.contains("textEdit"))
        {
            auto edit = item.value("textEdit").toObject();
            if (edit.contains("replace"))
                edit.insert("range", edit.value("replace"));
            const auto parsed = completionEdit(*cursor.document(), edit);
            if (!parsed || parsed->start > cursor.position() || parsed->end < cursor.position() ||
                parsed->start < block.position() || parsed->end >= block.position() + block.length())
                continue;
            primary = *parsed;
        }

        const int kind = item.value("kind").toInt();
        Editor::CompletionCandidate candidate{label.trimmed(), primary, {}, kind == 2 || kind == 3 || kind == 4};
        const auto additionalEdits = item.value("additionalTextEdits").toArray();
        for (const auto &additional : additionalEdits)
        {
            const auto parsed = completionEdit(*cursor.document(), additional.toObject());
            if (parsed)
                candidate.additionalEdits.append(*parsed);
        }
        if (candidate.additionalEdits.size() == additionalEdits.size())
            candidates.append(candidate);
    }
    return candidates;
}
} // namespace

LanguageServer::LanguageServer(QString const &lang) : language(lang)
{
    LOG_INFO(INFO_OF(lang));
    completionTimer.setSingleShot(true);
    connect(&completionTimer, &QTimer::timeout, this, &LanguageServer::requestCompletion);
}

LanguageServer::~LanguageServer()
{
    closeDocument();
    stopClient();
}

void LanguageServer::openDocument(QString const &path, Editor::CodeEditor *editor, MessageLogger *log)
{
    closeDocument();
    m_editor = editor;
    openFile = path;
    logger = log;
    documentUri = QUrl::fromLocalFile(QFileInfo(path).absoluteFilePath()).toString(QUrl::FullyEncoded);

    if (autocompleteEnabled())
    {
        completionConnection =
            connect(editor, &Editor::CodeEditor::completionRequested, this, &LanguageServer::queueCompletion);
        cancellationConnection =
            connect(editor, &Editor::CodeEditor::completionCanceled, this, &LanguageServer::cancelCompletion);
    }

    if (lintingEnabled() || autocompleteEnabled())
    {
        if (lsp == nullptr)
            createClient();
        if (initialized)
            openServerDocument();
        else if (initializeRequestId.isEmpty())
            initializeLSP();
    }
}

void LanguageServer::closeDocument()
{
    disconnect(completionConnection);
    disconnect(cancellationConnection);
    cancelCompletion();
    if (serverDocumentOpen)
        lsp->didClose(documentUri.toStdString());
    serverDocumentOpen = false;
    openFile.clear();
    documentUri.clear();
    synchronizedText.clear();
    logger = nullptr;
    m_editor = nullptr;
}

void LanguageServer::requestLinting()
{
    if (lintingEnabled())
        synchronizeDocument();
}

bool LanguageServer::isDocumentOpen() const
{
    return !openFile.isEmpty();
}

void LanguageServer::updateSettings()
{
    const auto path = openFile;
    const auto editor = m_editor;
    const auto log = logger;
    closeDocument();
    stopClient();
    if (editor != nullptr)
    {
        editor->clearSquiggle();
        openDocument(path, editor, log);
    }
}

void LanguageServer::updatePath(QString const &newPath)
{
    if (m_editor != nullptr && openFile != newPath)
        openDocument(newPath, m_editor, logger);
}

bool LanguageServer::lintingEnabled() const
{
    return SettingsManager::get("LSP/Use Linting " + language).toBool();
}

bool LanguageServer::autocompleteEnabled() const
{
    return SettingsManager::get("LSP/Use Autocomplete " + language).toBool();
}

void LanguageServer::createClient()
{
    auto program = SettingsManager::get("LSP/Path " + language).toString();
    auto args = QProcess::splitCommand(SettingsManager::get("LSP/Args " + language).toString().trimmed());
    const auto command = Util::hostCommand(program, args);
    lsp = new LSPClient(command.first, command.second);
    connect(lsp, &LSPClient::errorReceived, this, &LanguageServer::onLSPServerErrorArrived);
    connect(lsp, &LSPClient::requestReceived, this, &LanguageServer::onLSPServerRequestArrived);
    connect(lsp, &LSPClient::onServerError, this, &LanguageServer::onLSPServerProcessError);
    connect(lsp, &LSPClient::responseReceived, this, &LanguageServer::onLSPServerResponseArrived);
    connect(lsp, &LSPClient::onNotify, this, &LanguageServer::onLSPServerNotificationArrived);
    connect(lsp, &LSPClient::onServerFinished, this, &LanguageServer::onLSPServerProcessFinished);
    connect(lsp, &LSPClient::newStderr, this, &LanguageServer::onLSPServerNewStderr);
}

void LanguageServer::stopClient()
{
    if (lsp != nullptr)
    {
        disconnect(lsp, nullptr, this, nullptr);
        if (initialized)
        {
            lsp->shutdown();
            lsp->exit();
        }
        delete lsp;
        lsp = nullptr;
    }
    resetClientState();
}

void LanguageServer::discardFailedClient()
{
    if (lsp != nullptr)
    {
        disconnect(lsp, nullptr, this, nullptr);
        lsp->deleteLater();
        lsp = nullptr;
    }
    resetClientState();
}

void LanguageServer::resetClientState()
{
    cancelCompletion();
    initialized = false;
    serverDocumentOpen = false;
    initializeRequestId.clear();
    serverCapabilities = {};
}

Editor::CodeEditor::SeverityLevel LanguageServer::lspSeverity(int in)
{
    switch (in)
    {
    case 1:
        return Editor::CodeEditor ::SeverityLevel::Error;
    case 2:
        return Editor::CodeEditor::SeverityLevel::Warning;
    case 3:
        return Editor::CodeEditor::SeverityLevel::Information;
    case 4:
        return Editor::CodeEditor::SeverityLevel::Hint;
    default:
        return Editor::CodeEditor::SeverityLevel::Error;
    }
    // Nothing matched
    return Editor::CodeEditor::SeverityLevel::Error;
}

void LanguageServer::initializeLSP()
{
    const auto rootPath = QFileInfo(openFile).absolutePath();
    const auto rootUri = QUrl::fromLocalFile(rootPath).toString(QUrl::FullyEncoded).toStdString();
    const QJsonObject completionItem{{"snippetSupport", false}, {"insertReplaceSupport", true}};
    const QJsonObject completion{{"completionItem", completionItem}, {"contextSupport", true}};
    const QJsonObject capabilities{{"general", QJsonObject{{"positionEncodings", QJsonArray{"utf-16"}}}},
                                   {"workspace", QJsonObject{{"configuration", true}}},
                                   {"textDocument", QJsonObject{{"completion", completion}}}};
    initializeRequestId = QString::fromStdString(lsp->initialize(DocumentUri(rootUri), capabilities));
}

void LanguageServer::openServerDocument()
{
    if (m_editor == nullptr || !isDocumentOpen())
        return;

    synchronizedText = m_editor->toPlainText();
    const auto languageId = language == "C++" ? std::string("cpp") : language.toLower().toStdString();
    lsp->didOpen(documentUri.toStdString(), synchronizedText.toStdString(), languageId, ++documentVersion);
    serverDocumentOpen = true;
}

bool LanguageServer::synchronizeDocument()
{
    if (m_editor == nullptr || !serverDocumentOpen)
        return false;

    const auto text = m_editor->toPlainText();
    if (text == synchronizedText)
        return true;

    const auto sync = serverCapabilities.value("textDocumentSync");
    const int syncKind = sync.isObject() ? sync.toObject().value("change").toInt() : sync.toInt();
    if (syncKind != fullSync && syncKind != incrementalSync)
        return false;

    TextDocumentContentChangeEvent change;
    change.text = text.toStdString();
    if (syncKind == incrementalSync)
    {
        // Replace the previous snapshot as one incremental change, using UTF-16 positions.
        const int lastLine = static_cast<int>(synchronizedText.count('\n'));
        const int lastColumn = static_cast<int>(synchronizedText.size() - synchronizedText.lastIndexOf('\n') - 1);
        change.range = Range{Position{0, 0}, Position{lastLine, lastColumn}};
    }
    std::vector<TextDocumentContentChangeEvent> changes{std::move(change)};
    lsp->didChange(documentUri.toStdString(), changes, lintingEnabled(), ++documentVersion);
    synchronizedText = text;
    return true;
}

void LanguageServer::queueCompletion(const QString &triggerCharacter)
{
    if (m_editor == nullptr || !m_editor->canShowCompletions())
        return;

    completionRequest =
        CompletionRequest{m_editor->document()->revision(), m_editor->textCursor().position(), triggerCharacter, {}};
    const int delay = SettingsManager::get("LSP/Autocomplete Delay " + language).toInt();
    completionTimer.start(qMax(0, delay));
}

bool LanguageServer::completionIsCurrent() const
{
    return completionRequest && m_editor != nullptr && m_editor->canShowCompletions() &&
           m_editor->document()->revision() == completionRequest->revision &&
           m_editor->textCursor().position() == completionRequest->position;
}

void LanguageServer::requestCompletion()
{
    const auto request = completionRequest;
    if (!request || !completionIsCurrent())
    {
        cancelCompletion();
        return;
    }
    if (!initialized)
        return;

    const auto provider = serverCapabilities.value("completionProvider");
    const auto triggerCharacters = provider.toObject().value("triggerCharacters").toArray();
    const auto &trigger = request->triggerCharacter;
    const bool serverTrigger = triggerCharacters.contains(trigger);
    const bool identifier = !trigger.isEmpty() && isIdentifierCharacter(trigger.back());
    if (!provider.isObject() || (!serverTrigger && !identifier) || !synchronizeDocument())
    {
        cancelCompletion();
        return;
    }
    if (!completionRequest)
        return;

    CompletionContext context;
    const auto triggerText = trigger.toStdString();
    if (serverTrigger)
    {
        context.triggerKind = CompletionTriggerKind::TriggerCharacter;
        context.triggerCharacter = triggerText;
    }
    const auto cursor = m_editor->textCursor();
    const Position position{cursor.blockNumber(), cursor.positionInBlock()};
    const auto id = lsp->completion(documentUri.toStdString(), position, context);
    if (completionRequest)
        completionRequest->id = QString::fromStdString(id);
}

void LanguageServer::cancelCompletion()
{
    completionTimer.stop();
    completionRequest.reset();
    if (m_editor != nullptr)
        m_editor->dismissCompletions();
}

void LanguageServer::onLSPServerNotificationArrived(QString const &method, QJsonObject const &param)
{
    if (method == "textDocument/publishDiagnostics" && serverDocumentOpen && m_editor != nullptr && lintingEnabled() &&
        QUrl(param.value("uri").toString()) == QUrl(documentUri) &&
        param.value("version").toInt(documentVersion) == documentVersion)
    {
        m_editor->clearSquiggle();
        const auto doc = param.value("diagnostics").toArray();
        for (auto e : doc)
        {
            QString tooltip = e.toObject()["message"].toString();
            Editor::CodeEditor::SeverityLevel level = lspSeverity(e.toObject()["severity"].toInt());

            auto beg = e.toObject()["range"].toObject()["start"].toObject();
            auto end = e.toObject()["range"].toObject()["end"].toObject();

            QPair<int, int> start;
            QPair<int, int> stop;

            start.first = beg["line"].toInt() + 1;
            start.second = beg["character"].toInt();

            stop.first = end["line"].toInt() + 1;
            stop.second = end["character"].toInt();

            m_editor->addSquiggle(
                level, start, stop,
                tooltip.remove(" (fix available)")); // We do not provide quick fix so remove this text.
        }
        m_editor->highlightAllSquiggle();
    }
}

void LanguageServer::onLSPServerResponseArrived(const QJsonValue &id, const QJsonValue &result)
{
    if (!initializeRequestId.isEmpty() && id.toString() == initializeRequestId)
    {
        initializeRequestId.clear();
        serverCapabilities = result.toObject().value("capabilities").toObject();
        initialized = true;
        lsp->initialized();
        openServerDocument();
        if (completionRequest && !completionTimer.isActive())
            requestCompletion();
        return;
    }

    if (!completionRequest || completionRequest->id.isEmpty() || completionRequest->id != id.toString())
        return;

    if (completionIsCurrent())
        m_editor->showCompletions(completionCandidates(result, m_editor->textCursor()));
    completionRequest.reset();
}

void LanguageServer::onLSPServerRequestArrived(const QString &method, const QJsonValue &params, const QJsonValue &id)
{
    if (method == "workspace/configuration")
    {
        QJsonArray configuration;
        const auto items = params.toObject().value("items").toArray();
        for (qsizetype i = 0; i < items.size(); ++i)
            configuration.append(QJsonValue::Null);
        lsp->sendResponse(id, configuration);
    }
    else
        lsp->sendErrorResponse(id, -32601, QStringLiteral("Method not supported"));
}

void LanguageServer::onLSPServerErrorArrived(const QJsonValue &id, const QJsonObject &error)
{
    constexpr int requestCancelled = static_cast<int>(ErrorCode::RequestCancelled);
    constexpr int contentModified = -32801;
    constexpr int serverCancelled = -32802;

    if (completionRequest && !completionRequest->id.isEmpty() && completionRequest->id == id.toString())
        cancelCompletion();

    const int code = error.value("code").toInt();
    // Cancelled and stale requests are expected during editing.
    if (code != requestCancelled && code != contentModified && code != serverCancelled)
        LOG_WARN("Language server request failed: " << QJsonDocument(error).toJson(QJsonDocument::Compact));

    if (!initializeRequestId.isEmpty() && initializeRequestId == id.toString())
    {
        discardFailedClient();
        if (logger != nullptr)
            logger->error(tr("Language Server [%1]").arg(language),
                          tr("Language server sent an error. Please check log for details."));
    }
}

void LanguageServer::onLSPServerProcessError(QProcess::ProcessError const &error)
{
    LOG_WARN_IF(error == QProcess::Crashed, "LSP Process errored out " << INFO_OF(error));
    LOG_ERR_IF(error != QProcess::Crashed, "LSP Process errored out " << INFO_OF(error));
    if (error == QProcess::FailedToStart)
        discardFailedClient();
    if (logger == nullptr)
        return;
    switch (error)
    {
    case QProcess::FailedToStart:
        logger->error(tr("Language Server [%1]").arg(language),
                      tr("Failed to start LSP Process. Have you set the path to the Language Server program at %1?")
                          .arg(SettingsManager::getPathText("LSP/Path " + language)),
                      false);
        break;
    case QProcess::Crashed:
        break;
    case QProcess::Timedout:
        logger->error(tr("Language Server [%1]").arg(language), tr("LSP Process timed out"));
        break;
    case QProcess::ReadError:
        logger->error(tr("Language Server [%1]").arg(language), tr("LSP Process Read Error"));
        break;
    case QProcess::WriteError:
        logger->error(tr("Language Server [%1]").arg(language), tr("LSP Process Write Error"));
        break;
    case QProcess::UnknownError:
        logger->error(tr("Language Server [%1]").arg(language), tr("An unknown error has occurred in LSP Process"));
        break;
    }
}

void LanguageServer::onLSPServerProcessFinished(int exitCode, QProcess::ExitStatus status)
{
    LOG_INFO_IF(exitCode == 0, "LSP Finished with exit code " << exitCode << INFO_OF(language) << INFO_OF(status));
    LOG_WARN_IF(exitCode != 0, "LSP Finished with exit code " << exitCode << INFO_OF(language) << INFO_OF(status));
    discardFailedClient();
}

void LanguageServer::onLSPServerNewStderr(const QString &content) // NOLINT: It can be made static
{
    LOG_INFO(content);
}
} // namespace Extensions
