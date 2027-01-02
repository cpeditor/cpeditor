/*
 * Copyright (C) 2019-2020 Ashar Khan <ashar786khan@gmail.com>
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

/* Some codes are from the examples of KDE/syntax-highlighting, which are licensed under the MIT License:

    Copyright (C) 2016 Volker Krause <vkrause@kde.org>

    Permission is hereby granted, free of charge, to any person obtaining
    a copy of this software and associated documentation files (the
    "Software"), to deal in the Software without restriction, including
    without limitation the rights to use, copy, modify, merge, publish,
    distribute, sublicense, and/or sell copies of the Software, and to
    permit persons to whom the Software is furnished to do so, subject to
    the following conditions:

    The above copyright notice and this permission notice shall be included
    in all copies or substantial portions of the Software.

    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
    EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
    MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
    IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY
    CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
    TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
    SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
*/

#include "Editor/CodeEditor.hpp"
#include "Core/EventLogger.hpp"
#include "Editor/CodeEditorSideBar.hpp"
#include "Editor/HighLighter.hpp"
#include "Editor/KSHRepository.hpp"
#include "Editor/LanguageRepository.hpp"
#include "Settings/SettingsManager.hpp"
#include "generated/SettingsHelper.hpp"
#include <KSyntaxHighlighting/Definition>
#include <KSyntaxHighlighting/Format>
#include <QApplication>
#include <QFontDatabase>
#include <QKeySequence>
#include <QListWidget>
#include <QMimeData>
#include <QPainter>
#include <QRegularExpression>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QTextStream>
#include <QTimer>
#include <QToolTip>
#include <algorithm>

namespace Editor
{
namespace
{
QList<CompletionEdit> sortedCompletionEdits(const CompletionCandidate &candidate, int documentLength)
{
    auto edits = candidate.additionalEdits;
    edits.append(candidate.edit);
    // All offsets refer to the original text, so apply later edits first to keep earlier offsets valid.
    std::sort(edits.begin(), edits.end(),
              [](const CompletionEdit &left, const CompletionEdit &right) { return left.start > right.start; });

    int nextStart = documentLength + 1;
    for (const auto &edit : std::as_const(edits))
    {
        if (edit.start < 0 || edit.end < edit.start || edit.end > documentLength || edit.end > nextStart ||
            edit.start == nextStart)
            return {};
        nextStart = edit.start;
    }
    return edits;
}

bool startsPythonBlock(const QTextCursor &cursor)
{
    if (cursor.hasSelection() || !cursor.atBlockEnd())
        return false;

    // Python suspends indentation-based folding inside multiline strings and open brackets.
    const auto *data = dynamic_cast<const TextBlockUserData *>(cursor.block().userData());
    if (data && !data->state.indentationBasedFoldingEnabled())
        return false;

    // Match and case need an argument. Ignore quoted '#' characters before a trailing comment.
    static const QRegularExpression header(R"(^\s*(?:if|elif|else|while|try|except|finally|class|)"
                                           R"((?:async\s+)?(?:def|for|with)|(?:match|case)(?!\s*:))\b)"
                                           R"((?:[^#'"]|'(?:\\.|[^'\\])*'|"(?:\\.|[^"\\])*")*:\s*(?:#.*)?$)",
                                           QRegularExpression::UseUnicodePropertiesOption);
    return header.match(cursor.block().text()).hasMatch();
}
} // namespace

CodeEditor::CodeEditor(QWidget *widget) : QPlainTextEdit(widget)
{
    highlighter = new Highlighter(document());
    sideBar = new CodeEditorSidebar(this);
    languageRepo = new LanguageRepository(SettingsHelper::getDefaultLanguage(), this);

    connect(document(), &QTextDocument::blockCountChanged, this, &CodeEditor::updateSidebarGeometry);
    connect(this, &QPlainTextEdit::updateRequest, this, &CodeEditor::updateSidebarArea);
    connect(this, &QPlainTextEdit::cursorPositionChanged, this, &CodeEditor::highlightCurrentLine);
    connect(this, &QPlainTextEdit::cursorPositionChanged, this, &CodeEditor::highlightParentheses);
    connect(this, &QPlainTextEdit::selectionChanged, this, &CodeEditor::highlightOccurrences);
    // Syntax highlighting can change the document revision without changing any text.
    connect(document(), &QTextDocument::contentsChange, this, [this](int, int removed, int added) {
        if (removed != 0 || added != 0)
            cancelCompletions();
    });
    connect(this, &QPlainTextEdit::cursorPositionChanged, this, &CodeEditor::cancelCompletions);
    connect(this, &QPlainTextEdit::selectionChanged, this, &CodeEditor::cancelCompletions);
    connect(horizontalScrollBar(), &QScrollBar::valueChanged, this, &CodeEditor::dismissCompletions);
    connect(verticalScrollBar(), &QScrollBar::valueChanged, this, &CodeEditor::dismissCompletions);

    setCenterOnScroll(true);
    setMouseTracking(true);

    QTimer::singleShot(0, [this] {
        updateSidebarGeometry();
        sideBar->update();
        viewport()->update();
    });
}

bool CodeEditor::canShowCompletions() const
{
    return isVisible() && hasFocus() && (!vimCursor() || m_vimInsertMode) && !isReadOnly() &&
           !textCursor().hasSelection();
}

void CodeEditor::showCompletions(const QList<CompletionCandidate> &candidates)
{
    dismissCompletions();
    const QRect caret = cursorRect();
    if (!canShowCompletions() || !viewport()->rect().intersects(caret))
        return;

    const int position = textCursor().position();
    const int documentLength = document()->characterCount() - 1;
    for (const auto &candidate : candidates)
    {
        if (!candidate.label.isEmpty() && candidate.edit.start <= position && position <= candidate.edit.end &&
            !sortedCompletionEdits(candidate, documentLength).isEmpty())
            m_completionCandidates.append(candidate);
    }
    if (m_completionCandidates.isEmpty())
        return;

    if (!m_completionList)
    {
        m_completionList = new QListWidget(viewport());
        m_completionList->setFocusPolicy(Qt::NoFocus);
        m_completionList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_completionList->verticalScrollBar()->setFocusPolicy(Qt::NoFocus);
        m_completionList->setUniformItemSizes(true);
        connect(m_completionList, &QListWidget::itemClicked, this,
                [this](QListWidgetItem *item) { acceptCompletion(m_completionList->row(item), false); });
    }

    m_completionList->clear();
    m_completionList->setFont(font());
    for (const auto &candidate : std::as_const(m_completionCandidates))
        m_completionList->addItem(candidate.label);

    const int rowHeight = m_completionList->sizeHintForRow(0);
    const int border = 2 * m_completionList->frameWidth();
    const int wantedHeight = rowHeight * std::min(8, m_completionList->count()) + border;
    const int spaceAbove = caret.top();
    const int spaceBelow = viewport()->height() - caret.bottom() - 1;
    const bool below = wantedHeight <= spaceBelow || spaceBelow >= spaceAbove;
    const int height = std::min(wantedHeight, below ? spaceBelow : spaceAbove);
    if (height < rowHeight + border)
    {
        dismissCompletions();
        return;
    }

    const int columnWidth =
        m_completionList->sizeHintForColumn(0) + border + m_completionList->verticalScrollBar()->sizeHint().width();
    const int width = std::min(viewport()->width(), std::clamp(columnWidth, 160, 480));
    const int x = std::clamp(caret.left(), 0, viewport()->width() - width);
    m_completionList->setGeometry(x, below ? caret.bottom() + 1 : caret.top() - height, width, height);
    m_completionList->setCurrentRow(0);
    m_completionList->show();
    m_completionList->raise();
}

void CodeEditor::dismissCompletions()
{
    if (m_completionList)
        m_completionList->hide();
    m_completionCandidates.clear();
}

void CodeEditor::cancelCompletions()
{
    dismissCompletions();
    emit completionCanceled();
}

bool CodeEditor::acceptCompletion(int row, bool asCall)
{
    if (!canShowCompletions() || row < 0 || row >= m_completionCandidates.size())
        return false;

    auto candidate = m_completionCandidates.at(row);
    if (asCall)
    {
        if (!candidate.callable)
            return false;

        // The explicit call key supplies the parentheses. Keep the operator name in C++'s operator().
        const QString callOperator = QStringLiteral("operator()");
        const qsizetype nameEnd =
            language == "C++" && candidate.edit.text.startsWith(callOperator) ? callOperator.size() : 0;
        const qsizetype open = candidate.edit.text.indexOf('(', nameEnd);
        if (open >= 0)
            candidate.edit.text.truncate(open);

        if (candidate.edit.end > candidate.edit.start && document()->characterAt(candidate.edit.end - 1) == '(')
            --candidate.edit.end;
    }

    const auto edits = sortedCompletionEdits(candidate, document()->characterCount() - 1);
    dismissCompletions();
    if (edits.isEmpty())
        return false;

    QTextCursor editCursor(document());
    QTextCursor caret;
    editCursor.beginEditBlock();
    for (const auto &edit : edits)
    {
        editCursor.setPosition(edit.start);
        editCursor.setPosition(edit.end, QTextCursor::KeepAnchor);
        if (edit.text.isEmpty())
            editCursor.removeSelectedText();
        else
            editCursor.insertText(edit.text);

        if (edit.start == candidate.edit.start)
            caret = editCursor;
    }

    if (asCall)
    {
        if (document()->characterAt(caret.position()) == '(')
            caret.movePosition(QTextCursor::NextCharacter);
        else
        {
            caret.insertText("()");
            caret.movePosition(QTextCursor::PreviousCharacter);
        }
    }
    editCursor.endEditBlock();
    setTextCursor(caret);
    return true;
}

void CodeEditor::applySettings(const QString &lang)
{
    LOG_INFO("Applying settings to a CodeEditor");

    language = lang;
    languageRepo->changeLanguage(lang);

    m_tabReplace = QString(SettingsHelper::getTabWidth(), ' ');
    setTabStopDistance(
        fontMetrics().horizontalAdvance(QString(static_cast<qsizetype>(SettingsHelper::getTabWidth() * 200), ' ')) /
        200.0);

    setFont(SettingsHelper::getEditorFont());

    if (SettingsHelper::isWrapText())
        setWordWrapMode(QTextOption::WordWrap);
    else
        setWordWrapMode(QTextOption::NoWrap);

    setHighlightCurrentLine(isHighlightingCurrentLine());
    m_highlightingErrorLine = SettingsHelper::isHighlightErrorLine();

    setCenterOnScroll(SettingsHelper::isExtraBottomMargin());

    if (language.isEmpty())
        return;

    highlighter->setDefinition(
        KSyntaxHighlightingRepository::getSyntaxHighlightingRepository()->definitionForName(language));

    QString editorThemeName = SettingsHelper::getEditorTheme();
    if (editorThemeName == "Default" || !KSyntaxHighlightingRepository::themeNames().contains(editorThemeName))
    {
        bool isLight = getEditorColor(KSyntaxHighlighting::Theme::BackgroundColor).lightness() < 128;
        auto defaultTheme = KSyntaxHighlightingRepository::getSyntaxHighlightingRepository()->defaultTheme(
            isLight ? KSyntaxHighlighting::Repository::LightTheme : KSyntaxHighlighting::Repository::DarkTheme);
        setTheme(defaultTheme);
        SettingsHelper::setEditorTheme(defaultTheme.name());
    }
    else
    {
        setTheme(KSyntaxHighlightingRepository::getSyntaxHighlightingRepository()->theme(editorThemeName));
    }

    updateCursorWidth();

    if (vimCursor())
        return;

    parentheses.clear();

    auto list = SettingsManager::get(language + "/Parentheses").toList();

    for (auto const &var : list)
    {
        auto li = var.toList();
        if (li.length() != 5)
        {
            LOG_ERR(INFO_OF(li.length()));
            continue;
        }

        auto left = li[0].toChar();
        auto right = li[1].toChar();

        auto getFlag = [](Qt::CheckState state, bool def) {
            switch (state)
            {
            case Qt::Checked:
                return true;
            case Qt::PartiallyChecked:
                return def;
            case Qt::Unchecked:
                return false;
            default:
                Q_UNREACHABLE();
            }
        };

        bool autoComplete = getFlag(Qt::CheckState(li[2].toInt()), SettingsHelper::isAutoCompleteParentheses());
        bool autoRemove = getFlag(Qt::CheckState(li[3].toInt()), SettingsHelper::isAutoRemoveParentheses());
        bool tabJumpOut = getFlag(Qt::CheckState(li[4].toInt()), SettingsHelper::isTabJumpOutParentheses());

        parentheses.push_back({left, right, autoComplete, autoRemove, tabJumpOut});
    }
}

void CodeEditor::setTheme(const KSyntaxHighlighting::Theme &newTheme)
{
    theme = newTheme;

    if (theme.isValid())
    {

        setStyleSheet(QString("QPlainTextEdit { background-color: %1; selection-background-color: %2; color: %3; }")
                          .arg(getEditorColor(KSyntaxHighlighting::Theme::BackgroundColor).name(),
                               getEditorColor(KSyntaxHighlighting::Theme::TextSelection).name(),
                               getTextColor(KSyntaxHighlighting::Theme::Normal).name()));
    }

    highlighter->setTheme(theme);
    highlighter->rehighlight();
    highlightCurrentLine();
    highlightOccurrences();
    highlightParentheses();
    highlightAllSquiggle();
}

int CodeEditor::sidebarWidth() const
{
    int digits = 1;
    auto count = document()->blockCount();
    while (count >= 10)
    {
        ++digits;
        count /= 10;
    }
    return 4 + fontMetrics().horizontalAdvance(QLatin1Char('9')) * (digits + 1) + fontMetrics().lineSpacing();
}

void CodeEditor::sidebarPaintEvent(QPaintEvent *event)
{
    QPainter painter(sideBar);
    painter.fillRect(event->rect(), getEditorColor(KSyntaxHighlighting::Theme::IconBorder));
    painter.setFont(font());

    auto block = firstVisibleBlock();
    auto blockNumber = block.blockNumber();
    int top = static_cast<int>(blockBoundingGeometry(block).translated(contentOffset()).top());
    int bottom = top + static_cast<int>(blockBoundingRect(block).height());
    const int currentBlockNumber = textCursor().blockNumber();

    const auto foldingMarkerSize = fontMetrics().lineSpacing();

    while (block.isValid() && top <= event->rect().bottom())
    {
        if (block.isVisible() && bottom >= event->rect().top())
        {
            const auto number = QString::number(blockNumber + 1);
            painter.setPen(getEditorColor((blockNumber == currentBlockNumber)
                                              ? KSyntaxHighlighting::Theme::CurrentLineNumber
                                              : KSyntaxHighlighting::Theme::LineNumbers));
            painter.drawText(0, top, sideBar->width() - 2 - foldingMarkerSize, fontMetrics().height(), Qt::AlignRight,
                             number);
        }

        // folding marker
        if (block.isVisible() && isFoldable(block))
        {
            QPolygonF polygon;
            if (isFolded(block))
            {
                polygon << QPointF(foldingMarkerSize * 0.4, foldingMarkerSize * 0.25);
                polygon << QPointF(foldingMarkerSize * 0.4, foldingMarkerSize * 0.75);
                polygon << QPointF(foldingMarkerSize * 0.8, foldingMarkerSize * 0.5);
            }
            else
            {
                polygon << QPointF(foldingMarkerSize * 0.25, foldingMarkerSize * 0.4);
                polygon << QPointF(foldingMarkerSize * 0.75, foldingMarkerSize * 0.4);
                polygon << QPointF(foldingMarkerSize * 0.5, foldingMarkerSize * 0.8);
            }
            painter.save();
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(Qt::NoPen);
            //            painter.setBrush(getEditorColor(KSyntaxHighlighting::Theme::CodeFolding));
            painter.setBrush(getEditorColor(KSyntaxHighlighting::Theme::LineNumbers));
            painter.translate(sideBar->width() - foldingMarkerSize, top);
            painter.drawPolygon(polygon);
            painter.restore();
        }

        block = block.next();
        top = bottom;
        bottom = top + static_cast<int>(blockBoundingRect(block).height());
        ++blockNumber;
    }
}

void CodeEditor::updateSidebarGeometry()
{
    setViewportMargins(sidebarWidth(), 0, 0, 0);
    const auto r = contentsRect();
    sideBar->setGeometry(QRect(r.left(), r.top(), sidebarWidth(), r.height()));
}

void CodeEditor::updateSidebarArea(const QRect &rect, int dy)
{
    if (dy)
        sideBar->scroll(0, dy);
    else
        sideBar->update(0, rect.y(), sideBar->width(), rect.height());
}

QTextBlock CodeEditor::blockAtPosition(int y) const
{
    auto block = firstVisibleBlock();
    if (!block.isValid())
        return QTextBlock();

    int top = static_cast<int>(blockBoundingGeometry(block).translated(contentOffset()).top());
    int bottom = top + static_cast<int>(blockBoundingRect(block).height());
    do
    {
        if (top <= y && y <= bottom)
            return block;
        block = block.next();
        top = bottom;
        bottom = top + static_cast<int>(blockBoundingRect(block).height());
    } while (block.isValid());
    return QTextBlock();
}

bool CodeEditor::isFoldable(const QTextBlock &block)
{
    return Editor::Highlighter::startsFoldingRegion(block);
}

bool CodeEditor::isFolded(const QTextBlock &block)
{
    if (!block.isValid())
        return false;
    const auto nextBlock = block.next();
    if (!nextBlock.isValid())
        return false;
    return !nextBlock.isVisible();
}

void CodeEditor::toggleFold(const QTextBlock &startBlock)
{
    // we also want to fold the last line of the region, therefore the ".next()"
    const auto endBlock = Editor::Highlighter::findFoldingRegionEnd(startBlock).next();

    if (isFolded(startBlock))
    {
        // unfold
        auto block = startBlock.next();
        while (block.isValid() && !block.isVisible())
        {
            block.setVisible(true);
            block.setLineCount(block.layout()->lineCount());
            block = block.next();
        }
    }
    else
    {
        // fold
        auto block = startBlock.next();
        while (block.isValid() && block != endBlock)
        {
            block.setVisible(false);
            block.setLineCount(0);
            block = block.next();
        }
    }

    // redraw document
    document()->markContentsDirty(startBlock.position(), endBlock.position() - startBlock.position() + 1);

    // update scrollbars
    updateScrollbars();
}

void CodeEditor::updateScrollbars()
{
    // QPlainTextDocumentLayout only emits documentSizeChanged when the block
    // count changes, but replacing blocks of the document can change the
    // number of visible lines (e.g. by destroying folded blocks) without
    // changing the block count. Emit the signal manually so that the view
    // recalculates the scrollbar ranges.
    auto *docLayout = document()->documentLayout();
    emit docLayout->documentSizeChanged(docLayout->documentSize());
}

void CodeEditor::resizeEvent(QResizeEvent *e)
{
    dismissCompletions();
    QPlainTextEdit::resizeEvent(e);
    updateSidebarGeometry();
}

void CodeEditor::changeEvent(QEvent *e)
{
    QPlainTextEdit::changeEvent(e);
    if (e->type() == QEvent::FontChange)
        updateSidebarGeometry();
    else if (e->type() == QEvent::ReadOnlyChange)
        cancelCompletions();
}

void CodeEditor::paintEvent(QPaintEvent *e)
{
    if (m_vimCursor)
    {
        // Draw text cursor.
        QRect rect = cursorRect();
        if (e->rect().intersects(rect))
        {
            QPainter painter(viewport());

            if (overwriteMode())
            {
                QFontMetrics fm(font());
                const int position = textCursor().position();
                const QChar c = document()->characterAt(position);
                rect.setWidth(fm.horizontalAdvance(c));
                painter.setPen(Qt::NoPen);

                painter.setBrush(getTextColor(KSyntaxHighlighting::Theme::Char));
                painter.setCompositionMode(QPainter::CompositionMode_Difference);
            }
            else
            {
                rect.setWidth(cursorWidth());
                painter.setPen(getTextColor(KSyntaxHighlighting::Theme::Char));
            }

            painter.drawRect(rect);
            m_cursorRect = rect;
        }
    }
    QPlainTextEdit::paintEvent(e);
}

void CodeEditor::focusOutEvent(QFocusEvent *e)
{
    cancelCompletions();
    if (m_vimCursor)
    {
        setOverwriteMode(true); // makes a block cursor when focus is lost
        // Restore normal cursor flash time for other widgets
        QApplication::setCursorFlashTime(m_originalCursorFlashTime);
    }
    QPlainTextEdit::focusOutEvent(e);
}

void CodeEditor::focusInEvent(QFocusEvent *e)
{
    if (m_vimCursor)
    {
        // Disable cursor flashing in vim mode
        QApplication::setCursorFlashTime(0);
    }
    QPlainTextEdit::focusInEvent(e);
}

void CodeEditor::setHighlightCurrentLine(bool enabled)
{
    m_highlightingCurrentLine = enabled;
}

void CodeEditor::setFakeVimExtraSelections(const QList<QTextEdit::ExtraSelection> &selections)
{
    fakeVimExtraSelections = selections;
    updateExtraSelections();
}

void CodeEditor::setVimCursor(bool value)
{
    const bool wasVim = m_vimCursor;
    m_vimCursor = value;
    m_vimInsertMode = false;
    if (wasVim || m_vimCursor)
        cancelCompletions();
    // Do not flash the cursor in vim mode
    if (m_originalCursorFlashTime < 0)
        m_originalCursorFlashTime = QApplication::cursorFlashTime();
    QApplication::setCursorFlashTime(m_vimCursor ? 0 : m_originalCursorFlashTime);

    setOverwriteMode(false);
    updateCursorWidth();
}

void CodeEditor::setVimInsertMode(bool value)
{
    if (m_vimInsertMode == value)
        return;

    m_vimInsertMode = value;
    if (!value)
        cancelCompletions();
}

void CodeEditor::updateCursorWidth()
{
    if (m_vimCursor || overwriteMode())
    {
        // setting the width to 0 also works, but would flicker when swithed to the narrow cursor
        setCursorWidth(fontMetrics().maxWidth());
    }
    else
    {
        const auto oldRect = cursorRect();
        setCursorWidth(SettingsHelper::getCursorWidth());
        viewport()->update(oldRect); // prevent flickering
    }
}

bool CodeEditor::isHighlightingCurrentLine() const
{
    return m_highlightingCurrentLine;
}

bool CodeEditor::vimCursor() const
{
    return m_vimCursor;
}

void CodeEditor::highlightOccurrences()
{
    occurrencesExtraSelections.clear();

    auto cursor = textCursor();
    if (cursor.hasSelection())
    {
        auto text = cursor.selectedText();
        if (QRegularExpression(
                R"((?:[_a-zA-Z][_a-zA-Z0-9]*)|(?<=\b|\s|^)(?i)(?:(?:(?:(?:(?:\d+(?:'\d+)*)?\.(?:\d+(?:'\d+)*)(?:e[+-]?(?:\d+(?:'\d+)*))?)|(?:(?:\d+(?:'\d+)*)\.(?:e[+-]?(?:\d+(?:'\d+)*))?)|(?:(?:\d+(?:'\d+)*)(?:e[+-]?(?:\d+(?:'\d+)*)))|(?:0x(?:[0-9a-f]+(?:'[0-9a-f]+)*)?\.(?:[0-9a-f]+(?:'[0-9a-f]+)*)(?:p[+-]?(?:\d+(?:'\d+)*)))|(?:0x(?:[0-9a-f]+(?:'[0-9a-f]+)*)\.?(?:p[+-]?(?:\d+(?:'\d+)*))))[lf]?)|(?:(?:(?:[1-9]\d*(?:'\d+)*)|(?:0[0-7]*(?:'[0-7]+)*)|(?:0x[0-9a-f]+(?:'[0-9a-f]+)*)|(?:0b[01]+(?:'[01]+)*))(?:u?l{0,2}|l{0,2}u?)))(?=\b|\s|$))")
                .match(text)
                .captured() == text)
        {
            auto *doc = document();
            cursor = doc->find(text, 0, QTextDocument::FindWholeWords | QTextDocument::FindCaseSensitively);
            while (!cursor.isNull())
            {
                if (cursor != textCursor())
                {
                    QTextEdit::ExtraSelection e;
                    e.cursor = cursor;
                    e.format.setBackground(getEditorColor(KSyntaxHighlighting::Theme::TextSelection));
                    occurrencesExtraSelections.push_back(e);
                }
                cursor = doc->find(text, cursor, QTextDocument::FindWholeWords | QTextDocument::FindCaseSensitively);
            }
        }
    }

    updateExtraSelections();
}

void CodeEditor::indent()
{
    addInEachLineOfSelection(QRegularExpression("^"), SettingsHelper::isReplaceTabs() ? m_tabReplace : "\t");
}

void CodeEditor::unindent()
{
    removeInEachLineOfSelection(QRegularExpression(QString("^(\t| {1,%1})").arg(SettingsHelper::getTabWidth())), true);
}

void CodeEditor::swapLineUp()
{
    auto cursor = textCursor();
    auto lines = toPlainText().remove('\r').split('\n');
    int selectionStart = cursor.selectionStart();
    int selectionEnd = cursor.selectionEnd();
    bool cursorAtEnd = cursor.position() == selectionEnd;
    cursor.setPosition(selectionStart);
    int lineStart = cursor.blockNumber();
    cursor.setPosition(selectionEnd);
    int lineEnd = cursor.blockNumber();

    if (lineStart == 0)
        return;
    selectionStart -= static_cast<int>(lines[lineStart - 1].length() + 1);
    selectionEnd -= static_cast<int>(lines[lineStart - 1].length() + 1);
    lines.move(lineStart - 1, lineEnd);

    cursor.select(QTextCursor::Document);
    cursor.insertText(lines.join('\n'));

    // the replacement can unfold folded blocks without changing the block
    // count, so the scrollbars may not be updated automatically
    updateScrollbars();

    if (cursorAtEnd)
    {
        cursor.setPosition(selectionStart);
        cursor.setPosition(selectionEnd, QTextCursor::KeepAnchor);
    }
    else
    {
        cursor.setPosition(selectionEnd);
        cursor.setPosition(selectionStart, QTextCursor::KeepAnchor);
    }

    setTextCursor(cursor);
}

void CodeEditor::swapLineDown()
{
    auto cursor = textCursor();
    auto lines = toPlainText().remove('\r').split('\n');
    int selectionStart = cursor.selectionStart();
    int selectionEnd = cursor.selectionEnd();
    bool cursorAtEnd = cursor.position() == selectionEnd;
    cursor.setPosition(selectionStart);
    int lineStart = cursor.blockNumber();
    cursor.setPosition(selectionEnd);
    int lineEnd = cursor.blockNumber();

    if (lineEnd == document()->blockCount() - 1)
        return;
    selectionStart += static_cast<int>(lines[lineEnd + 1].length() + 1);
    selectionEnd += static_cast<int>(lines[lineEnd + 1].length() + 1);
    lines.move(lineEnd + 1, lineStart);

    cursor.select(QTextCursor::Document);
    cursor.insertText(lines.join('\n'));

    // the replacement can unfold folded blocks without changing the block
    // count, so the scrollbars may not be updated automatically
    updateScrollbars();

    if (cursorAtEnd)
    {
        cursor.setPosition(selectionStart);
        cursor.setPosition(selectionEnd, QTextCursor::KeepAnchor);
    }
    else
    {
        cursor.setPosition(selectionEnd);
        cursor.setPosition(selectionStart, QTextCursor::KeepAnchor);
    }

    setTextCursor(cursor);
}

void CodeEditor::deleteLine()
{
    auto cursor = textCursor();
    int selectionStart = cursor.selectionStart();
    int selectionEnd = cursor.selectionEnd();
    cursor.setPosition(selectionStart);
    int lineStart = cursor.blockNumber();
    cursor.setPosition(selectionEnd);
    int lineEnd = cursor.blockNumber();
    int columnNumber = textCursor().columnNumber();
    cursor.movePosition(QTextCursor::Start);
    if (lineEnd == document()->blockCount() - 1)
    {
        if (lineStart == 0)
        {
            cursor.select(QTextCursor::Document);
        }
        else
        {
            cursor.movePosition(QTextCursor::NextBlock, QTextCursor::MoveAnchor, lineStart - 1);
            cursor.movePosition(QTextCursor::EndOfBlock);
            cursor.movePosition(QTextCursor::End, QTextCursor::KeepAnchor);
        }
    }
    else
    {
        cursor.movePosition(QTextCursor::NextBlock, QTextCursor::MoveAnchor, lineStart);
        cursor.movePosition(QTextCursor::NextBlock, QTextCursor::KeepAnchor, lineEnd - lineStart + 1);
    }
    cursor.removeSelectedText();
    cursor.movePosition(QTextCursor::StartOfBlock);
    cursor.movePosition(QTextCursor::NextCharacter, QTextCursor::MoveAnchor,
                        static_cast<int>(qMin(static_cast<qsizetype>(columnNumber), cursor.block().text().length())));
    setTextCursor(cursor);
}

void CodeEditor::duplicate()
{
    auto cursor = textCursor();
    if (cursor.hasSelection()) // duplicate the selection
    {
        auto text = cursor.selectedText();
        bool cursorAtEnd = cursor.selectionEnd() == cursor.position();
        cursor.insertText(text + text);
        if (cursorAtEnd)
        {
            cursor.movePosition(QTextCursor::PreviousCharacter, QTextCursor::MoveAnchor,
                                static_cast<int>(text.length()));
            cursor.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor, static_cast<int>(text.length()));
        }
        else
        {
            cursor.movePosition(QTextCursor::PreviousCharacter, QTextCursor::KeepAnchor,
                                static_cast<int>(text.length()));
        }
    }
    else // duplicate the current line
    {
        int column = cursor.columnNumber();
        cursor.movePosition(QTextCursor::StartOfBlock);
        cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
        auto text = cursor.selectedText();
        cursor.insertText(text + "\n" + text);
        cursor.movePosition(QTextCursor::StartOfBlock);
        cursor.movePosition(QTextCursor::NextCharacter, QTextCursor::MoveAnchor, column);
    }
    setTextCursor(cursor);
}

void CodeEditor::toggleComment()
{
    const QString comment = languageRepo->singleLineCommentToken();

    if (!removeInEachLineOfSelection(QRegularExpression("^\\s*(" + comment + " ?)"), false))
    {
        addInEachLineOfSelection(QRegularExpression("\\S"), comment + " ");
    }
}

void CodeEditor::toggleBlockComment()
{
    const QString commentStart = languageRepo->blockCommentTokens().first;
    const QString commentEnd = languageRepo->blockCommentTokens().second;

    if (commentStart.isEmpty() || commentEnd.isEmpty())
        return;

    auto cursor = textCursor();
    int startPos = cursor.selectionStart();
    int endPos = cursor.selectionEnd();
    bool cursorAtEnd = cursor.position() == endPos;
    auto text = cursor.selectedText();
    int pos1 = 0;
    int pos2 = 0;
    if (text.indexOf(commentStart) == 0 && text.length() >= commentStart.length() + commentEnd.length() &&
        text.lastIndexOf(commentEnd) + commentEnd.length() == text.length())
    {
        insertPlainText(text.mid(commentStart.length(), text.length() - commentStart.length() - commentEnd.length()));
        pos1 = startPos;
        pos2 = endPos - static_cast<int>(commentStart.length()) - static_cast<int>(commentEnd.length());
    }
    else
    {
        insertPlainText(commentStart + text + commentEnd);
        pos1 = startPos;
        pos2 = endPos + static_cast<int>(commentStart.length()) + static_cast<int>(commentEnd.length());
    }
    if (cursorAtEnd)
    {
        cursor.setPosition(pos1);
        cursor.setPosition(pos2, QTextCursor::KeepAnchor);
    }
    else
    {
        cursor.setPosition(pos2);
        cursor.setPosition(pos1, QTextCursor::KeepAnchor);
    }
    setTextCursor(cursor);
}

void CodeEditor::highlightParentheses()
{
    parenthesesExtraSelections.clear();

    auto currentSymbol = charUnderCursor();
    auto prevSymbol = charUnderCursor(-1);

    for (auto &p : parentheses)
    {
        int direction = 0;

        QChar counterSymbol;
        QChar activeSymbol;
        auto position = textCursor().position();

        if (p.left == currentSymbol)
        {
            direction = 1;
            counterSymbol = p.right;
            activeSymbol = currentSymbol;
        }
        else if (p.right == prevSymbol)
        {
            direction = -1;
            counterSymbol = p.left;
            activeSymbol = prevSymbol;
            position--;
        }
        else
        {
            continue;
        }

        auto counterStyle = highlighter->getFormat(position).textStyle();

        using TextStyle = KSyntaxHighlighting::Theme::TextStyle;

        auto needSame = [](const TextStyle &style) {
            return style == TextStyle::Comment || style == TextStyle::String || style == TextStyle::Char;
        };

        auto counter = 1;

        while (counter != 0 && position > 0 && position < (document()->characterCount() - 1))
        {
            // Moving position
            position += direction;

            auto activeStyle = highlighter->getFormat(position).textStyle();
            if (needSame(activeStyle) || needSame(counterStyle))
                if (activeStyle != counterStyle)
                    continue;

            auto character = document()->characterAt(position);
            // Checking symbol under position
            if (character == activeSymbol)
            {
                ++counter;
            }
            else if (character == counterSymbol)
            {
                --counter;
            }
        }

        // Found
        if (counter == 0)
        {
            QTextEdit::ExtraSelection selection;

            auto directionEnum = direction < 0 ? QTextCursor::MoveOperation::Left : QTextCursor::MoveOperation::Right;

            selection.format.setBackground(getEditorColor(KSyntaxHighlighting::Theme::BracketMatching));
            selection.cursor = textCursor();
            selection.cursor.clearSelection();
            selection.cursor.movePosition(directionEnum, QTextCursor::MoveMode::MoveAnchor,
                                          qAbs(textCursor().position() - position));

            selection.cursor.movePosition(QTextCursor::MoveOperation::Right, QTextCursor::MoveMode::KeepAnchor, 1);

            parenthesesExtraSelections.append(selection);

            selection.cursor = textCursor();
            selection.cursor.clearSelection();
            selection.cursor.movePosition(directionEnum, QTextCursor::MoveMode::KeepAnchor, 1);

            parenthesesExtraSelections.append(selection);
        }

        break;
    }

    updateExtraSelections();
}

void CodeEditor::highlightCurrentLine()
{
    currentLineExtraSelections.clear();

    if (m_highlightingCurrentLine && !isReadOnly())
    {
        QTextEdit::ExtraSelection selection;

        auto color = getEditorColor(KSyntaxHighlighting::Theme::CurrentLine);
        color.setAlpha(int(color.alpha() * 0.6));
        selection.format.setBackground(color);
        selection.format.setProperty(QTextFormat::FullWidthSelection, true);
        selection.cursor = textCursor();
        selection.cursor.clearSelection();

        currentLineExtraSelections.append(selection);
    }

    updateExtraSelections();
}

int CodeEditor::getFirstVisibleBlock()
{
    // Detect the first block for which bounding rect - once translated
    // in absolute coordinated - is contained by the editor's text area

    // Costly way of doing but since "blockBoundingGeometry(...)" doesn't
    // exists for "QPlainTextEdit"...

    QTextCursor curs = QTextCursor(document());
    curs.movePosition(QTextCursor::Start);
    for (int i = 0; i < document()->blockCount(); ++i)
    {
        QTextBlock block = curs.block();

        QRect r1 = viewport()->geometry();
        QRect r2 = document()
                       ->documentLayout()
                       ->blockBoundingRect(block)
                       .translated(viewport()->geometry().x(),
                                   viewport()->geometry().y() - verticalScrollBar()->sliderPosition())
                       .toRect();

        if (r1.intersects(r2))
        {
            return i;
        }

        curs.movePosition(QTextCursor::NextBlock);
    }

    return 0;
}

void CodeEditor::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Escape && e->modifiers() == Qt::NoModifier && !vimCursor())
    {
        const bool hadCompletions = m_completionList && m_completionList->isVisible();
        cancelCompletions();
        if (hadCompletions)
        {
            e->accept();
            return;
        }
    }

    if (!vimCursor() && handleCompletionKey(e))
    {
        e->accept();
        return;
    }

    const int revision = document()->revision();
    handleEditorKeyPress(e);
    if (!vimCursor())
        requestCompletionAfterKey(e, revision);
}

void CodeEditor::requestCompletionAfterKey(const QKeyEvent *e, int previousRevision)
{
    const QString input = e->text();
    if (!input.isEmpty() && (input.front().isPrint() || input.front().isHighSurrogate()) &&
        !(e->modifiers() & (Qt::ControlModifier | Qt::MetaModifier)) && document()->revision() != previousRevision &&
        canShowCompletions())
        emit completionRequested(input);
}

bool CodeEditor::handleCompletionKey(const QKeyEvent *e)
{
    if (!m_completionList || !m_completionList->isVisible() || !canShowCompletions())
        return false;

    const auto modifiers = e->modifiers() & ~Qt::KeypadModifier;
    const int key = e->key();

    // Vim insert mode allows a configurable shortcut (Ctrl+N/Ctrl+P by default) to match FakeVim navigation.
    const auto matchesVimKey = [&](const QString &configKey) {
        if (!vimCursor())
            return false;
        const auto sequence = QKeySequence::fromString(configKey, QKeySequence::PortableText);
        if (sequence.count() != 1)
            return false;
        const QKeyCombination combination = sequence[0];
        auto wantedModifiers = combination.keyboardModifiers();
#ifdef Q_OS_MACOS
        // FakeVim uses the physical Control key, which Qt reports as Meta on macOS.
        const bool hasControl = wantedModifiers.testFlag(Qt::ControlModifier);
        const bool hasMeta = wantedModifiers.testFlag(Qt::MetaModifier);
        wantedModifiers.setFlag(Qt::MetaModifier, hasControl);
        wantedModifiers.setFlag(Qt::ControlModifier, hasMeta);
#endif
        return key == combination.key() && modifiers == wantedModifiers;
    };

    const bool previous = (modifiers == Qt::NoModifier && key == Qt::Key_Up) ||
                          matchesVimKey(SettingsHelper::getLSPAutocompletePreviousKeyVim());
    const bool next = (modifiers == Qt::NoModifier && key == Qt::Key_Down) ||
                      matchesVimKey(SettingsHelper::getLSPAutocompleteNextKeyVim());
    const int row = m_completionList->currentRow();
    const bool shortcutOverride = e->type() == QEvent::ShortcutOverride;
    if (previous || next)
    {
        if (!shortcutOverride)
            m_completionList->setCurrentRow(std::clamp(row + (previous ? -1 : 1), 0, m_completionList->count() - 1));
        return true;
    }

    if (modifiers == Qt::NoModifier && (key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_Tab))
        return shortcutOverride || acceptCompletion(row, false);

    const bool asCall = (modifiers == Qt::NoModifier || modifiers == Qt::ShiftModifier) && e->text() == "(";
    return asCall && row >= 0 && m_completionCandidates.at(row).callable &&
           (shortcutOverride || acceptCompletion(row, true));
}

void CodeEditor::handleEditorKeyPress(QKeyEvent *e)
{
    if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && e->modifiers() != Qt::NoModifier)
    {
        QKeyEvent pureEnter(QEvent::KeyPress, Qt::Key_Enter, Qt::NoModifier);
        if (e->modifiers() == Qt::ControlModifier)
        {
            moveCursor(QTextCursor::EndOfBlock);
            handleEditorKeyPress(&pureEnter);
            return;
        }

        if (e->modifiers() == (Qt::ControlModifier | Qt::ShiftModifier))
        {
            if (textCursor().blockNumber() == 0)
            {
                moveCursor(QTextCursor::StartOfBlock);
                insertPlainText("\n");
                moveCursor(QTextCursor::PreviousBlock);
                moveCursor(QTextCursor::EndOfBlock);
            }
            else
            {
                moveCursor(QTextCursor::PreviousBlock);
                moveCursor(QTextCursor::EndOfBlock);
                handleEditorKeyPress(&pureEnter);
            }
            return;
        }
        if (e->modifiers() == Qt::ShiftModifier)
        {
            handleEditorKeyPress(&pureEnter);
            return;
        }
    }

    if (e->key() == Qt::Key_Tab && e->modifiers() == Qt::NoModifier)
    {
        if (textCursor().hasSelection())
        {
            indent();
            return;
        }

        auto c = charUnderCursor();
        for (auto p : parentheses)
        {
            if (p.tabJumpOut && c == p.right)
            {
                moveCursor(QTextCursor::NextCharacter);
                return;
            }
        }

        if (SettingsHelper::isReplaceTabs())
        {
            insertPlainText(m_tabReplace);
            return;
        }
    }

    if (e->key() == Qt::Key_Backtab && e->modifiers() == Qt::ShiftModifier)
    {
        unindent();
        return;
    }

    if (e->key() == Qt::Key_Delete && e->modifiers() == Qt::ShiftModifier)
    {
        deleteLine();
        return;
    }

    // Auto indentation

    QString indentationSpaces =
        QRegularExpression("^\\s*").match(document()->findBlockByNumber(textCursor().blockNumber()).text()).captured();

    // Have Qt Edior like behaviour, if {|} and enter is pressed indent the two
    // parenthesis
    if (SettingsHelper::isAutoIndent() && (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) &&
        e->modifiers() == Qt::NoModifier && charUnderCursor(-1) == '{' && charUnderCursor() == '}')
    {
        insertPlainText("\n" + indentationSpaces + (SettingsHelper::isReplaceTabs() ? m_tabReplace : "\t") + "\n" +
                        indentationSpaces);

        for (int i = 0; i <= indentationSpaces.length(); ++i)
            moveCursor(QTextCursor::MoveOperation::Left);

        return;
    }

    // Auto-indent after an opening brace or a Python block header.
    if (SettingsHelper::isAutoIndent() && (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) &&
        e->modifiers() == Qt::NoModifier &&
        (charUnderCursor(-1) == '{' || (language == "Python" && startsPythonBlock(textCursor()))))
    {
        insertPlainText("\n" + indentationSpaces + (SettingsHelper::isReplaceTabs() ? m_tabReplace : "\t"));
        setTextCursor(textCursor()); // scroll to the cursor
        return;
    }

    // Toggle Overwrite and insert mode in non-vim modes.
    // Insert with modifiers is a standard editing shortcut (Ctrl+Insert to copy, Shift+Insert to paste), so only a
    // bare Insert toggles the mode and the modified ones are left to QPlainTextEdit.
    if (e->key() == Qt::Key_Insert && e->modifiers() == Qt::NoModifier && !m_vimCursor)
    {
        setOverwriteMode(!overwriteMode());
        updateCursorWidth();
        return;
    }

    if (e->key() == Qt::Key_Backspace && e->modifiers() == Qt::NoModifier && !textCursor().hasSelection())
    {
        auto pre = charUnderCursor(-1);
        auto nxt = charUnderCursor();
        for (auto p : parentheses)
        {
            if (p.autoRemove && p.left == pre && p.right == nxt)
            {
                auto cursor = textCursor();
                cursor.movePosition(QTextCursor::Left, QTextCursor::MoveAnchor);
                cursor.movePosition(QTextCursor::Right, QTextCursor::KeepAnchor, 2);
                cursor.removeSelectedText();
                setTextCursor(textCursor()); // scroll to the cursor
                return;
            }
        }

        if (textCursor().columnNumber() <= indentationSpaces.length() && textCursor().columnNumber() >= 1 &&
            !m_tabReplace.isEmpty())
        {
            auto cursor = textCursor();
            int realColumn = 0;
            int newIndentLength = 0;
            for (int i = 0; i < cursor.columnNumber(); ++i)
            {
                if (indentationSpaces[i] != '\t')
                    ++realColumn;
                else
                {
                    realColumn = static_cast<int>((realColumn + m_tabReplace.length()) / m_tabReplace.length() *
                                                  m_tabReplace.length());
                }
                if (realColumn % m_tabReplace.length() == 0 && i < cursor.columnNumber() - 1)
                {
                    newIndentLength = i + 1;
                }
            }
            cursor.movePosition(QTextCursor::PreviousCharacter, QTextCursor::KeepAnchor,
                                cursor.columnNumber() - newIndentLength);
            cursor.removeSelectedText();
            setTextCursor(textCursor()); // scroll to the cursor
            return;
        }
    }

    for (auto p : parentheses)
    {
        if (p.autoComplete)
        {
            auto cursor = textCursor();
            if (cursor.hasSelection())
            {
                if (p.left == e->text())
                {
                    // Add parentheses for selection
                    int startPos = cursor.selectionStart();
                    int endPos = cursor.selectionEnd();
                    bool cursorAtEnd = cursor.position() == endPos;
                    auto text = p.left + cursor.selectedText() + p.right;
                    insertPlainText(text);
                    if (cursorAtEnd)
                    {
                        cursor.setPosition(startPos + 1);
                        cursor.setPosition(endPos + 1, QTextCursor::KeepAnchor);
                    }
                    else
                    {
                        cursor.setPosition(endPos + 1);
                        cursor.setPosition(startPos + 1, QTextCursor::KeepAnchor);
                    }
                    setTextCursor(cursor);
                    return;
                }
            }
            else
            {
                if (p.right == e->text())
                {
                    auto symbol = charUnderCursor();

                    if (symbol == p.right)
                    {
                        moveCursor(QTextCursor::NextCharacter);
                        return;
                    }
                }

                if (p.left == e->text())
                {
                    insertPlainText(QString(p.left) + p.right);
                    moveCursor(QTextCursor::PreviousCharacter);
                    return;
                }
            }
        }
    }

    if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && e->modifiers() == Qt::NoModifier)
    {
        insertPlainText("\n" + indentationSpaces.left(textCursor().columnNumber()));
        setTextCursor(textCursor()); // scroll to the cursor
        return;
    }

    if (e->key() == Qt::Key_Escape && textCursor().hasSelection())
    {
        auto cursor = textCursor();
        cursor.clearSelection();
        setTextCursor(cursor);
    }

    const auto shift = e->modifiers().testFlag(Qt::ShiftModifier);
    e->setModifiers(e->modifiers() & ~Qt::ShiftModifier); // to match Shift+Home to MoveToStartOfLine

    if (e->matches(QKeySequence::MoveToStartOfLine))
    {
        auto cursor = textCursor();
        const auto line = cursor.block().text();
        const auto leadingSpaceCount = QRegularExpression("^\\s*").match(line).capturedLength();
        const auto cursorPos = cursor.positionInBlock();
        const auto moveMode = shift ? QTextCursor::KeepAnchor : QTextCursor::MoveAnchor;
        if (cursorPos > leadingSpaceCount)
            cursor.movePosition(QTextCursor::PreviousCharacter, moveMode,
                                static_cast<int>(cursorPos - leadingSpaceCount));
        else
            cursor.movePosition(QTextCursor::StartOfBlock, moveMode);
        setTextCursor(cursor);
        return;
    }

    if (e->matches(QKeySequence::MoveToEndOfLine))
    {
        auto cursor = textCursor();
        cursor.movePosition(QTextCursor::EndOfBlock, shift ? QTextCursor::KeepAnchor : QTextCursor::MoveAnchor);
        setTextCursor(cursor);
        return;
    }

    e->setModifiers(e->modifiers() | (shift ? Qt::ShiftModifier : Qt::NoModifier));

    QPlainTextEdit::keyPressEvent(e);
}

bool CodeEditor::event(QEvent *event)
{
    if (event->type() == QEvent::ToolTip)
    {
        auto *helpEvent = dynamic_cast<QHelpEvent *>(event);
        auto point = helpEvent->pos();
        point.setX(point.x() - sidebarWidth());
        QTextCursor cursor = cursorForPosition(point);

        auto lineNumber = cursor.blockNumber() + 1;

        QTextCursor copyCursor(cursor);
        copyCursor.movePosition(QTextCursor::StartOfBlock);

        auto blockPositionStart = cursor.positionInBlock() - copyCursor.positionInBlock();
        QPair<int, int> positionOfTooltip{lineNumber, blockPositionStart};

        QString text;
        for (auto const &e : squiggles)
        {
            if (e.start <= positionOfTooltip && e.stop >= positionOfTooltip)
            {
                if (text.isEmpty())
                    text = e.tooltip;
                else
                    text += "; " + e.tooltip;
            }
        }

        if (text.isEmpty())
            QToolTip::hideText();
        else
            QToolTip::showText(helpEvent->globalPos(), text);

        return true;
    }
    return QPlainTextEdit::event(event);
}

void CodeEditor::highlightAllSquiggle()
{
    squigglesExtraSelections.clear();
    squigglesLineExtraSelections.clear();
    for (const auto &info : squiggles)
    {
        highlightSquiggle(info);
    }
    updateExtraSelections();
}

void CodeEditor::highlightSquiggle(const SquiggleInformation &info)
{

    auto cursor = textCursor();

    cursor.movePosition(QTextCursor::Start);
    cursor.movePosition(QTextCursor::NextBlock, QTextCursor::MoveAnchor, info.start.first - 1);
    cursor.movePosition(QTextCursor::StartOfBlock);
    cursor.movePosition(QTextCursor::NextCharacter, QTextCursor::MoveAnchor, info.start.second);

    if (info.stop.first > info.start.first)
        cursor.movePosition(QTextCursor::NextBlock, QTextCursor::KeepAnchor, info.stop.first - info.start.first);

    cursor.movePosition(QTextCursor::StartOfBlock, QTextCursor::KeepAnchor);
    cursor.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor, info.stop.second);

    QTextCharFormat newcharfmt = currentCharFormat();
    newcharfmt.setFontUnderline(true);

    QColor color = getEditorColor(KSyntaxHighlighting::Theme::BackgroundColor);

    switch (info.level)
    {
    case SeverityLevel::Error:
        newcharfmt.setUnderlineColor(getTextColor(KSyntaxHighlighting::Theme::Error));
        newcharfmt.setUnderlineStyle(QTextCharFormat::SpellCheckUnderline);
        color = getEditorColor(KSyntaxHighlighting::Theme::MarkError);
        // newcharfmt.setUnderlineStyle(m_syntaxStyle->getFormat("Error").underlineStyle());
        break;
    case SeverityLevel::Warning:
        newcharfmt.setUnderlineColor(getTextColor(KSyntaxHighlighting::Theme::Warning));
        newcharfmt.setUnderlineStyle(QTextCharFormat::SpellCheckUnderline);
        color = getEditorColor(KSyntaxHighlighting::Theme::MarkWarning);
        // newcharfmt.setUnderlineStyle(m_syntaxStyle->getFormat("Warning").underlineStyle());
        break;
    case SeverityLevel::Information:
    case SeverityLevel::Hint:
        newcharfmt.setUnderlineColor(getTextColor(KSyntaxHighlighting::Theme::Information));
        newcharfmt.setUnderlineStyle(QTextCharFormat::SpellCheckUnderline);
        color = getEditorColor(KSyntaxHighlighting::Theme::MarkWarning);
    }

    squigglesExtraSelections.push_back({cursor, newcharfmt});

    if (m_highlightingErrorLine)
    {
        QTextEdit::ExtraSelection newlinefmt;
        color.setAlpha(int(color.alpha() * 0.2));
        newlinefmt.format.setBackground(color);
        newlinefmt.format.setProperty(QTextFormat::FullWidthSelection, true);
        newlinefmt.cursor = cursor;
        newlinefmt.cursor.clearSelection();
        squigglesLineExtraSelections.push_back(newlinefmt);
    }
}

void CodeEditor::addSquiggle(SeverityLevel level, QPair<int, int> start, QPair<int, int> stop,
                             const QString &tooltipMessage)
{
    if (stop < start)
        return;
    squiggles.push_back({level, start, stop, tooltipMessage});
}

void CodeEditor::clearSquiggle()
{
    if (squiggles.empty())
        return;

    squiggles.clear();
    squigglesExtraSelections.clear();
    squigglesLineExtraSelections.clear();

    updateExtraSelections();
}

QChar CodeEditor::charUnderCursor(int offset) const
{
    auto block = textCursor().blockNumber();
    auto index = textCursor().positionInBlock();
    auto text = document()->findBlockByNumber(block).text();

    index += offset;

    if (index < 0 || index >= text.size())
    {
        return {};
    }

    return text[index];
}

bool CodeEditor::surroundedByCharInSingleLine(QChar c, qsizetype position, bool espace) const
{
    bool foundStart = false;
    bool foundStop = false;
    qsizetype start = position - 1;
    qsizetype stop = position + 1;
    QString code = document()->toPlainText();
    const qsizetype size = code.size();
    while (stop < size && start >= 0)
    {

        if (code[stop] == '\n' || code[start] == '\n')
            break;

        if (code[start] == c)
        {
            if (start > 0 && code[start - 1] == '\\' && espace)
                start--;
            else
                foundStart = true;
        }
        else
            start--;

        if (code[stop] == c)
        {
            if (stop < size && code[stop - 1] == '\\' && espace)
                stop++;
            else
                foundStop = true;
        }
        else
            stop++;
    }
    return foundStart && foundStop;
}

void CodeEditor::insertFromMimeData(const QMimeData *source)
{
    insertPlainText(source->text());
}

bool CodeEditor::removeInEachLineOfSelection(const QRegularExpression &regex, bool force)
{
    auto cursor = textCursor();
    auto lines = toPlainText().remove('\r').split('\n');
    int selectionStart = cursor.selectionStart();
    int selectionEnd = cursor.selectionEnd();
    bool cursorAtEnd = cursor.position() == selectionEnd;
    cursor.setPosition(selectionStart);
    int lineStart = cursor.blockNumber();
    cursor.setPosition(selectionEnd);
    int lineEnd = cursor.blockNumber();
    QString newText;
    QTextStream stream(&newText);
    int deleteTotal = 0;
    int deleteFirst = 0;
    for (int i = lineStart; i <= lineEnd; ++i)
    {
        auto line = lines[i];
        auto match = regex.match(line).captured(1);
        int len = static_cast<int>(match.length());
        if (len == 0 && !force)
            return false;
        if (i == lineStart)
            deleteFirst = len;
        deleteTotal += len;
        stream << line.remove(line.indexOf(match), len);
        if (i != lineEnd)
            stream << Qt::endl;
    }
    cursor.movePosition(QTextCursor::Start);
    cursor.movePosition(QTextCursor::NextBlock, QTextCursor::MoveAnchor, lineStart);
    cursor.movePosition(QTextCursor::NextBlock, QTextCursor::KeepAnchor, lineEnd - lineStart);
    cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
    cursor.insertText(newText);
    cursor.setPosition(qMax(0, selectionStart - deleteFirst));
    if (cursor.blockNumber() < lineStart)
    {
        cursor.movePosition(QTextCursor::NextBlock, QTextCursor::MoveAnchor, lineStart - cursor.blockNumber());
        cursor.movePosition(QTextCursor::StartOfBlock);
    }
    int pos = cursor.position();
    cursor.setPosition(selectionEnd - deleteTotal);
    if (cursor.blockNumber() < lineEnd)
    {
        cursor.movePosition(QTextCursor::NextBlock, QTextCursor::MoveAnchor, lineEnd - cursor.blockNumber());
        cursor.movePosition(QTextCursor::StartOfBlock);
    }
    int pos2 = cursor.position();
    if (cursorAtEnd)
    {
        cursor.setPosition(pos);
        cursor.setPosition(pos2, QTextCursor::KeepAnchor);
    }
    else
    {
        cursor.setPosition(pos2);
        cursor.setPosition(pos, QTextCursor::KeepAnchor);
    }
    setTextCursor(cursor);
    return true;
}

void CodeEditor::addInEachLineOfSelection(const QRegularExpression &regex, const QString &str)
{
    auto cursor = textCursor();
    auto lines = toPlainText().remove('\r').split('\n');
    int selectionStart = cursor.selectionStart();
    int selectionEnd = cursor.selectionEnd();
    bool cursorAtEnd = cursor.position() == selectionEnd;
    cursor.setPosition(selectionStart);
    int lineStart = cursor.blockNumber();
    cursor.setPosition(selectionEnd);
    int lineEnd = cursor.blockNumber();

    // Align the insertions at the shared prefix, keeping tabs and spaces intact.
    QStringView prefix;
    for (int i = lineStart; i <= lineEnd; ++i)
    {
        const auto &line = lines.at(i);
        const auto pos = line.indexOf(regex);
        if (pos < 0) // Blank lines do not determine the indentation.
            continue;
        const auto current = QStringView(line).left(pos);
        if (prefix.isNull())
            prefix = current;
        else
        {
            const auto mismatch = std::mismatch(prefix.begin(), prefix.end(), current.begin(), current.end());
            prefix = prefix.left(mismatch.first - prefix.begin());
        }
        if (prefix.isEmpty())
            break;
    }

    QString newText;
    QTextStream stream(&newText);
    for (int i = lineStart; i <= lineEnd; ++i)
    {
        auto line = lines.at(i);
        const auto column = !prefix.isEmpty() && line.contains(regex) ? prefix.size() : 0;
        stream << line.insert(column, str);
        if (i != lineEnd)
            stream << Qt::endl;
    }
    cursor.movePosition(QTextCursor::Start);
    cursor.movePosition(QTextCursor::NextBlock, QTextCursor::MoveAnchor, lineStart);
    cursor.movePosition(QTextCursor::NextBlock, QTextCursor::KeepAnchor, lineEnd - lineStart);
    cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
    cursor.insertText(newText);
    int pos = selectionStart + static_cast<int>(str.length());
    int pos2 = selectionEnd + static_cast<int>(str.length() * (lineEnd - lineStart + 1));
    if (cursorAtEnd)
    {
        cursor.setPosition(pos);
        cursor.setPosition(pos2, QTextCursor::KeepAnchor);
    }
    else
    {
        cursor.setPosition(pos2);
        cursor.setPosition(pos, QTextCursor::KeepAnchor);
    }
    setTextCursor(cursor);
}

void CodeEditor::updateExtraSelections()
{
    QPlainTextEdit::setExtraSelections(squigglesLineExtraSelections + currentLineExtraSelections +
                                       parenthesesExtraSelections + occurrencesExtraSelections +
                                       squigglesExtraSelections + fakeVimExtraSelections);
}

QColor CodeEditor::getEditorColor(KSyntaxHighlighting::Theme::EditorColorRole role)
{
    return QColor::fromRgba(theme.editorColor(role));
}

QColor CodeEditor::getTextColor(KSyntaxHighlighting::Theme::TextStyle style)
{
    return QColor::fromRgba(theme.textColor(style));
}
void CodeEditor::wheelEvent(QWheelEvent *e)
{
    if (e->modifiers() & Qt::ControlModifier)
    {

        if (SettingsManager::get("Ctrl Scroll Zoom").toBool())
        {
            if (e->angleDelta().y() > 0)
            {
                zoomIn(1);
            }
            else if (e->angleDelta().y() < 0)
            {
                zoomOut(1);
            }
        }

        e->accept();
        return;
    }

    QPlainTextEdit::wheelEvent(e);
}
} // namespace Editor
