/*
 * Copyright (C) 2019-2021 Ashar Khan <ashar786khan@gmail.com>
 * Modified for browser-based manual submission.
 *
 * This file is part of CP Editor.
 */

#include "Extensions/CFTool.hpp"
#include "Core/EventLogger.hpp"
#include "Core/MessageLogger.hpp"
#include "Extensions/SubmissionStore.hpp"
#include "generated/SettingsHelper.hpp"
#include <QClipboard>
#include <QDesktopServices>
#include <QFile>
#include <QGuiApplication>
#include <QRegularExpression>
#include <QTextStream>
#include <QUrl>
#include <algorithm>

namespace Extensions
{

CFTool::CFTool(const QString &path, MessageLogger *logger) : CFToolPath(path)
{
    LOG_INFO(INFO_OF(path))
    log = logger;
}

CFTool::~CFTool() = default;

// Only the lines between "cpeditor-submit-begin" and "cpeditor-submit-end" (if present)
static QString markedRegion(const QString &source)
{
    const QStringList lines = source.split('\n');
    int begin = -1;
    for (int i = 0; i < lines.size(); ++i)
    {
        if (lines[i].contains("cpeditor-submit-begin", Qt::CaseInsensitive))
        {
            begin = i;
            break;
        }
    }
    if (begin < 0)
        return source;
    int end = lines.size();
    for (int i = begin + 1; i < lines.size(); ++i)
    {
        if (lines[i].contains("cpeditor-submit-end", Qt::CaseInsensitive))
        {
            end = i;
            break;
        }
    }
    return lines.mid(begin + 1, end - begin - 1).join('\n').trimmed() + '\n';
}

// Function-style judges (LeetCode etc.) only want "class Solution { ... };"
static QString solutionClass(const QString &source)
{
    static const QRegularExpression re(R"((^|\n)[ \t]*class\s+Solution\b[^{;]*\{)");
    const auto m = re.match(source);
    if (!m.hasMatch())
        return QString();
    const int start = m.capturedStart() + m.capturedLength(1);
    int depth = 0;
    for (int i = m.capturedEnd() - 1; i < source.size(); ++i)
    {
        const QChar c = source[i];
        if (c == '/' && i + 1 < source.size() && source[i + 1] == '/')
        {
            const int nl = source.indexOf('\n', i);
            if (nl < 0)
                return QString();
            i = nl;
            continue;
        }
        if (c == '/' && i + 1 < source.size() && source[i + 1] == '*')
        {
            const int close = source.indexOf("*/", i + 2);
            if (close < 0)
                return QString();
            i = close + 1;
            continue;
        }
        if (c == '"' || c == '\'')
        {
            int j = i + 1;
            while (j < source.size() && source[j] != c && source[j] != '\n')
                j += (source[j] == '\\') ? 2 : 1;
            i = j;
            continue;
        }
        if (c == '{')
            ++depth;
        else if (c == '}' && --depth == 0)
            return source.mid(start, i + 1 - start).trimmed() + ";\n";
    }
    return QString();
}

static bool isFunctionStyleJudge(const QString &url)
{
    static const QStringList hosts = {"leetcode.com", "leetcode.cn",        "geeksforgeeks.org",
                                      "lintcode.com", "naukri.com/code360", "techiedelight.com"};
    return std::any_of(hosts.begin(), hosts.end(), [&url](const QString &h) { return url.contains(h); });
}

void CFTool::submit(const QString &filePath, const QString &url, const QString &language)
{
    LOG_INFO(INFO_OF(filePath) << INFO_OF(url) << INFO_OF(language));

    if (!parseCfUrl(url, problemContestId, problemCode))
    {
        problemContestId.clear();
        problemCode = QUrl(url).host();
    }

    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        log->error(tr("Submit"), tr("Failed to read source file: %1").arg(filePath));
        return;
    }

    QTextStream in(&file);
    const QString sourceCode = in.readAll();
    file.close();

    if (sourceCode.trimmed().isEmpty())
    {
        log->error(tr("Submit"), tr("Source code is empty!"));
        return;
    }

    // Always keep the code on the clipboard, in case the extension is missing or the site changes
    QString toCopy = markedRegion(sourceCode);
    if (toCopy == sourceCode && isFunctionStyleJudge(url))
    {
        const QString cls = solutionClass(sourceCode);
        if (!cls.isEmpty())
            toCopy = cls;
    }
    QGuiApplication::clipboard()->setText(toCopy);

    QString targetUrl = url.contains("codeforces.com") ? buildSubmitUrl(url) : url;
    if (targetUrl.isEmpty())
        targetUrl = url;

    // Hand the code to the Competitive Companion extension: it reads the token from the address,
    // fetches the code from CP Editor's companion port, fills in the form and clicks Submit
    const int port = SettingsHelper::getCompetitiveCompanionConnectionPort();
    bool handedOff = false;
    if (port > 0)
    {
        const QString token =
            SubmissionStore::add(url, language, sourceCode, SettingsHelper::isCompetitiveCompanionAutoClickSubmit());
        targetUrl += QString("%1cpeditor-submit=%2:%3").arg(targetUrl.contains('#') ? "&" : "#").arg(port).arg(token);
        handedOff = true;
    }

    log->info(tr("Submit"), tr("Source copied to clipboard (%1 chars)").arg(sourceCode.length()));

    if (!QDesktopServices::openUrl(QUrl(targetUrl)))
    {
        log->error(tr("Submit"), tr("Failed to open the submission page in the browser."));
        showToastMessage(tr("Failed to open browser"));
        return;
    }

    if (handedOff)
    {
        log->info(tr("Submit"),
                  tr("Opened %1. The Competitive Companion extension will paste your code and click Submit. "
                     "If it doesn't, paste with Ctrl+V/Cmd+V and click Submit.")
                      .arg(QUrl(url).host()));
        showToastMessage(tr("Submitting in the browser"));
    }
    else
    {
        log->info(tr("Submit"), tr("Submission page opened. Paste with Ctrl+V/Cmd+V and click Submit. "
                                   "(Turn on the Competitive Companion port to let the extension submit for you.)"));
        showToastMessage(tr("Code copied — paste and click Submit"));
    }
}

QString CFTool::buildSubmitUrl(const QString &url)
{
    QRegularExpression matchContest(
        "^https?://(?:www\\.)?codeforces\\.com/(contest|gym)/([1-9][0-9]*)/problem/([A-Za-z][0-9]?)(?:[/?#].*)?$");
    auto match = matchContest.match(url);
    if (match.hasMatch())
    {
        const QString type = match.captured(1);
        const QString contestId = match.captured(2);
        const QString problem = match.captured(3);
        return QString("https://codeforces.com/%1/%2/submit/%3").arg(type, contestId, problem);
    }

    QRegularExpression matchProblemset(
        "^https?://(?:www\\.)?codeforces\\.com/problemset/problem/([1-9][0-9]*)/([A-Za-z][0-9]?)(?:[/?#].*)?$");
    match = matchProblemset.match(url);
    if (match.hasMatch())
    {
        const QString contestId = match.captured(1);
        const QString problem = match.captured(2);
        return QString("https://codeforces.com/contest/%1/submit/%2").arg(contestId, problem);
    }

    QRegularExpression matchGroup("^https?://(?:www\\.)?codeforces\\.com/group/([^/]+)/contest/([1-9][0-9]*)/problem/"
                                  "([A-Za-z][0-9]?)(?:[/?#].*)?$");
    match = matchGroup.match(url);
    if (match.hasMatch())
    {
        const QString group = match.captured(1);
        const QString contestId = match.captured(2);
        const QString problem = match.captured(3);
        return QString("https://codeforces.com/group/%1/contest/%2/submit/%3").arg(group, contestId, problem);
    }

    return QString();
}

bool CFTool::check(const QString &path)
{
    Q_UNUSED(path);
    // Browser/manual mode does not require cf-tool to be installed.
    return true;
}

void CFTool::updatePath(const QString &p)
{
    LOG_INFO(INFO_OF(p));
    CFToolPath = p;
}

bool CFTool::parseCfUrl(const QString &url, QString &contestId, QString &problemCode)
{
    QRegularExpression matchContest(
        "^https?://(?:www\\.)?codeforces\\.com/(?:contest|gym)/([1-9][0-9]*)/problem/([A-Za-z][0-9]?)(?:[/?#].*)?$");
    auto match = matchContest.match(url);
    if (match.hasMatch())
    {
        contestId = match.captured(1);
        problemCode = match.captured(2).toUpper();
        return true;
    }

    QRegularExpression matchProblemset(
        "^https?://(?:www\\.)?codeforces\\.com/problemset/problem/([1-9][0-9]*)/([A-Za-z][0-9]?)(?:[/?#].*)?$");
    match = matchProblemset.match(url);
    if (match.hasMatch())
    {
        contestId = match.captured(1);
        problemCode = match.captured(2).toUpper();
        return true;
    }

    QRegularExpression matchGroup("^https?://(?:www\\.)?codeforces\\.com/group/([^/]+)/contest/([1-9][0-9]*)/problem/"
                                  "([A-Za-z][0-9]?)(?:[/?#].*)?$");
    match = matchGroup.match(url);
    if (match.hasMatch())
    {
        contestId = match.captured(2);
        problemCode = match.captured(3).toUpper();
        return true;
    }

    return false;
}

void CFTool::onReadReady()
{
}

void CFTool::onFinished(int exitCode, QProcess::ExitStatus e) // NOLINT(readability-convert-member-functions-to-static)
{
    Q_UNUSED(exitCode);
    Q_UNUSED(e);
}

void CFTool::showToastMessage(const QString &message)
{
    if (SettingsHelper::isCFShowToastMessages())
        emit requestToastMessage(tr("Contest %1 Problem %2").arg(problemContestId).arg(problemCode), message);
}

} // namespace Extensions
