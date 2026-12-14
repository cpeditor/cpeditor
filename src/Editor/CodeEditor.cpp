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
#include "Util/Snippets.hpp"
#include "generated/SettingsHelper.hpp"
#include <KSyntaxHighlighting/Definition>
#include <KSyntaxHighlighting/Format>
#include <QApplication>
#include <QDateTime>
#include <QFontDatabase>
#include <QListWidget>
#include <QMimeData>
#include <QPainter>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSet>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QTextStream>
#include <QTimer>
#include <QToolTip>

namespace Editor
{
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

    setCenterOnScroll(true);
    setMouseTracking(true);

    QTimer::singleShot(0, [this] {
        updateSidebarGeometry();
        sideBar->update();
        viewport()->update();
    });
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
    auto *docLayout = document()->documentLayout();
    emit docLayout->documentSizeChanged(docLayout->documentSize());
}

void CodeEditor::resizeEvent(QResizeEvent *e)
{
    QPlainTextEdit::resizeEvent(e);
    updateSidebarGeometry();
}

void CodeEditor::changeEvent(QEvent *e)
{
    QPlainTextEdit::changeEvent(e);
    if (e->type() == QEvent::FontChange)
        updateSidebarGeometry();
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
    hideCompletion();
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
    m_vimCursor = value;
    // Do not flash the cursor in vim mode
    if (m_originalCursorFlashTime < 0)
        m_originalCursorFlashTime = QApplication::cursorFlashTime();
    QApplication::setCursorFlashTime(m_vimCursor ? 0 : m_originalCursorFlashTime);

    setOverwriteMode(false);
    updateCursorWidth();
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
        addInEachLineOfSelection(QRegularExpression("\\S|^\\s*$"), comment + " ");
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
            if ((needSame(activeStyle) || needSame(counterStyle)) && activeStyle != counterStyle)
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

void CodeEditor::keyPressEventImpl(QKeyEvent *e)
{
    /* if(m_vimCursor) */
    /* { */
    /*     QPlainTextEdit::keyPressEvent(e); */
    /*     proceedCompleterEnd(); */
    /*     return; */
    /* } */
    if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && e->modifiers() != Qt::NoModifier)
    {
        QKeyEvent pureEnter(QEvent::KeyPress, Qt::Key_Enter, Qt::NoModifier);
        if (e->modifiers() == Qt::ControlModifier)
        {
            moveCursor(QTextCursor::EndOfBlock);
            keyPressEvent(&pureEnter);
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
                keyPressEvent(&pureEnter);
            }
            return;
        }
        if (e->modifiers() == Qt::ShiftModifier)
        {
            keyPressEvent(&pureEnter);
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

    // Auto-indent for single "{" without "}"
    if (SettingsHelper::isAutoIndent() && (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) &&
        e->modifiers() == Qt::NoModifier && charUnderCursor(-1) == '{')
    {
        insertPlainText("\n" + indentationSpaces + (SettingsHelper::isReplaceTabs() ? m_tabReplace : "\t"));
        setTextCursor(textCursor()); // scroll to the cursor
        return;
    }

    // Toggle Overwrite and insert mode in non-vim modes.
    if (e->key() == Qt::Key_Insert && !m_vimCursor)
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
        newlinefmt.cursor = std::move(cursor);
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
    QString newText;
    QTextStream stream(&newText);
    for (int i = lineStart; i <= lineEnd; ++i)
    {
        auto line = lines[i];
        stream << line.insert(line.indexOf(regex), str);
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
    hideCompletion();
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

// ---------------------------------------------------------------------------
// Snippets and the completion popup

QString CodeEditor::wordBeforeCursor(int *start) const
{
    auto cursor = textCursor();
    const QString text = cursor.block().text();
    const int col = cursor.positionInBlock();
    int i = col;
    while (i > 0 && (text[i - 1].isLetterOrNumber() || text[i - 1] == '_'))
        --i;
    if (start != nullptr)
        *start = cursor.block().position() + i;
    return text.mid(i, col - i);
}

QString CodeEditor::snippetNamed(const QString &name) const
{
    auto config = SettingsHelper::getLanguageConfig(language);
    if (!config.getSnippets().contains(name))
        return QString();
    return config.getSnippet(name);
}

void CodeEditor::insertSnippet(const QString &content)
{
    auto cursor = textCursor();
    const QString line = cursor.block().text();
    int n = 0;
    while (n < line.size() && (line[n] == ' ' || line[n] == '\t'))
        ++n;
    QString body = content;
    if (SettingsHelper::isReplaceTabs())
        body.replace('\t', m_tabReplace);
    const auto expanded = Util::expandSnippet(body, line.left(n));

    cursor.beginEditBlock();
    if (cursor.hasSelection())
        cursor.removeSelectedText();
    const int pos = cursor.position();
    cursor.insertText(expanded.text);
    cursor.endEditBlock();
    cursor.setPosition(pos + expanded.cursor);
    setTextCursor(cursor);
}

void CodeEditor::setPlainTextWithCursor(const QString &text)
{
    const QString marker = "$(cursor)";
    const auto index = text.indexOf(marker);
    if (index < 0)
    {
        setPlainText(text);
        return;
    }
    QString clean = text;
    clean.remove(index, marker.size());
    setPlainText(clean);
    auto cursor = textCursor();
    cursor.setPosition(static_cast<int>(index));
    setTextCursor(cursor);
    centerCursor();
}

void CodeEditor::hideCompletion()
{
    if (completionPopup != nullptr)
        completionPopup->hide();
}

void CodeEditor::updateCompletion(bool force)
{
    if (!SettingsHelper::isCompletionEnable() || textCursor().hasSelection())
    {
        hideCompletion();
        return;
    }

    const QString prefix = wordBeforeCursor();
    const int minimum = qMax(1, SettingsHelper::getCompletionMinimumPrefixLength());
    if (prefix.isEmpty() || (!force && prefix.size() < minimum) || prefix[0].isDigit())
    {
        hideCompletion();
        return;
    }

    struct Candidate
    {
        QString name;
        bool snippet;
    };
    QList<Candidate> found;
    QSet<QString> seen;
    auto consider = [&](const QString &name, bool snippet) {
        if (seen.contains(name) || !name.startsWith(prefix, Qt::CaseInsensitive))
            return;
        if (!snippet && name == prefix)
            return; // already typed in full
        seen.insert(name);
        found.push_back({name, snippet});
    };

    // The snippet list and the words of the file are cached and refreshed at most every 1.5 seconds,
    // so typing stays fast in long files
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const bool refresh = now - completionCacheTime > 1500 || completionCacheLanguage != language;
    if (refresh)
    {
        completionCacheTime = now;
        completionCacheLanguage = language;
        completionSnippetsCache = SettingsHelper::getLanguageConfig(language).getSnippets();
        completionSnippetsCache.sort(Qt::CaseInsensitive);
    }

    // 1. Your snippets
    for (const auto &name : std::as_const(completionSnippetsCache))
        consider(name, true);

    // 2. Keywords and library names
    if (language == "C++")
        for (const auto &word : Util::cppCompletionWords())
            consider(word, false);

    // 3. Words already in this file
    if (SettingsHelper::isCompletionWordsFromFile())
    {
        if (refresh || completionWordsCache.isEmpty())
        {
            static const QRegularExpression wordRe(R"([A-Za-z_][A-Za-z0-9_]{2,})");
            QSet<QString> unique;
            auto it = wordRe.globalMatch(toPlainText());
            while (it.hasNext())
                unique.insert(it.next().captured());
            completionWordsCache = QStringList(unique.begin(), unique.end());
            completionWordsCache.sort(Qt::CaseInsensitive);
        }
        for (const auto &word : std::as_const(completionWordsCache))
            consider(word, false);
    }

    if (found.isEmpty())
    {
        hideCompletion();
        return;
    }

    if (completionPopup == nullptr)
    {
        completionPopup = new QListWidget(this);
        completionPopup->setFocusPolicy(Qt::NoFocus);
        completionPopup->setSelectionMode(QAbstractItemView::SingleSelection);
        completionPopup->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        completionPopup->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        completionPopup->setUniformItemSizes(true);
        completionPopup->setStyleSheet(
            "QListWidget { background: #232a31; color: #d8dee9; border: 1px solid #4f5b66; border-radius: 6px; "
            "padding: 2px; outline: 0; }"
            "QListWidget::item { padding: 3px 8px; border-radius: 4px; }"
            "QListWidget::item:selected { background: #5fb4b4; color: #1b2128; }"
            "QScrollBar:vertical { background: transparent; width: 8px; }"
            "QScrollBar::handle:vertical { background: #65737e; border-radius: 4px; min-height: 20px; }"
            "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }");
        connect(completionPopup, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
            applyCompletion(item);
            setFocus();
        });
    }

    completionPopup->setUpdatesEnabled(false);
    completionPopup->clear();
    const int limit = 300;
    int tooltips = 0;
    for (int i = 0; i < found.size() && i < limit; ++i)
    {
        const auto &c = found[i];
        auto *item = new QListWidgetItem(c.snippet ? QString("%1    — snippet").arg(c.name) : c.name);
        item->setData(Qt::UserRole, c.name);
        item->setData(Qt::UserRole + 1, c.snippet);
        if (c.snippet)
        {
            QFont f = font();
            f.setBold(true);
            item->setFont(f);
            if (tooltips++ < 20) // only the first ones: reading every snippet on each key press is slow
                item->setToolTip(snippetNamed(c.name).left(600));
        }
        completionPopup->addItem(item);
    }
    completionPopup->setCurrentRow(0);
    completionPopup->scrollToTop();

    // Size and place it under the cursor (above it when there is no room)
    QFont popupFont = font();
    completionPopup->setFont(popupFont);
    const QFontMetrics fm(popupFont);
    int width = 160;
    for (int i = 0; i < completionPopup->count() && i < 30; ++i) // the visible part is enough
        width = qMax(width, fm.horizontalAdvance(completionPopup->item(i)->text()) + 40);
    width = qMin(width, qMax(200, viewport()->width() - 20));
    const int rowHeight = qMax(completionPopup->sizeHintForRow(0), fm.height() + 6);
    const int height = qMin(completionPopup->count(), 10) * rowHeight + 8;

    const QRect cr = cursorRect();
    QPoint pos = viewport()->mapTo(this, cr.bottomLeft() + QPoint(0, 4));
    if (pos.y() + height > this->height())
        pos = viewport()->mapTo(this, cr.topLeft() - QPoint(0, height + 4));
    pos.setX(qMax(0, qMin(pos.x(), this->width() - width - 4)));
    pos.setY(qMax(0, pos.y()));
    completionPopup->setGeometry(QRect(pos, QSize(width, height)));
    completionPopup->setUpdatesEnabled(true);
    completionPopup->show();
    completionPopup->raise();
}

bool CodeEditor::applyCompletion(QListWidgetItem *item)
{
    if (completionPopup == nullptr || !completionPopup->isVisible())
        return false;
    if (item == nullptr)
        item = completionPopup->currentItem();
    if (item == nullptr)
        return false;

    const QString name = item->data(Qt::UserRole).toString();
    const bool snippet = item->data(Qt::UserRole + 1).toBool();
    hideCompletion();

    int start = 0;
    wordBeforeCursor(&start);
    auto cursor = textCursor();
    cursor.beginEditBlock();
    cursor.setPosition(start, QTextCursor::KeepAnchor);
    cursor.removeSelectedText();
    cursor.endEditBlock();
    setTextCursor(cursor);

    if (snippet)
        insertSnippet(snippetNamed(name));
    else
        insertPlainText(name);
    return true;
}

void CodeEditor::mousePressEvent(QMouseEvent *e)
{
    hideCompletion();
    QPlainTextEdit::mousePressEvent(e);
}

void CodeEditor::keyPressEvent(QKeyEvent *e)
{
    const bool popupVisible = completionPopup != nullptr && completionPopup->isVisible();
    // macOS sends arrow keys with the keypad modifier, so ignore it
    const auto modifiers = e->modifiers() & ~Qt::KeypadModifier;
    if (popupVisible && modifiers == Qt::NoModifier)
    {
        switch (e->key())
        {
        case Qt::Key_Tab:
        case Qt::Key_Return:
        case Qt::Key_Enter:
            if (applyCompletion())
                return;
            break;
        case Qt::Key_Escape:
            hideCompletion();
            return;
        case Qt::Key_Down:
            completionPopup->setCurrentRow((completionPopup->currentRow() + 1) % completionPopup->count());
            completionPopup->scrollToItem(completionPopup->currentItem());
            return;
        case Qt::Key_Up:
            completionPopup->setCurrentRow((completionPopup->currentRow() - 1 + completionPopup->count()) %
                                           completionPopup->count());
            completionPopup->scrollToItem(completionPopup->currentItem());
            return;
        case Qt::Key_PageDown:
            completionPopup->setCurrentRow(qMin(completionPopup->count() - 1, completionPopup->currentRow() + 9));
            completionPopup->scrollToItem(completionPopup->currentItem());
            return;
        case Qt::Key_PageUp:
            completionPopup->setCurrentRow(qMax(0, completionPopup->currentRow() - 9));
            completionPopup->scrollToItem(completionPopup->currentItem());
            return;
        default:
            break;
        }
    }

    // Like Sublime Text: a snippet name followed by Tab expands the snippet
    if (!popupVisible && e->key() == Qt::Key_Tab && modifiers == Qt::NoModifier && !textCursor().hasSelection() &&
        SettingsHelper::isCompletionEnable())
    {
        int start = 0;
        const QString word = wordBeforeCursor(&start);
        const QString content = word.isEmpty() ? QString() : snippetNamed(word);
        if (!content.isNull())
        {
            auto cursor = textCursor();
            cursor.setPosition(start, QTextCursor::KeepAnchor);
            cursor.removeSelectedText();
            setTextCursor(cursor);
            insertSnippet(content);
            return;
        }
    }

    // Ctrl+Space shows the list even for a short prefix
    if (e->key() == Qt::Key_Space && (e->modifiers() & Qt::ControlModifier))
    {
        updateCompletion(true);
        return;
    }

    keyPressEventImpl(e);

    const QString typed = e->text();
    const bool wordChar = typed.size() == 1 && (typed[0].isLetterOrNumber() || typed[0] == '_');
    const bool plainTyping = wordChar && (e->modifiers() & ~Qt::ShiftModifier & ~Qt::KeypadModifier) == Qt::NoModifier;
    if (plainTyping || (e->key() == Qt::Key_Backspace && popupVisible))
        updateCompletion();
    else if (e->key() != Qt::Key_Shift && e->key() != Qt::Key_Control && e->key() != Qt::Key_Alt &&
             e->key() != Qt::Key_Meta)
        hideCompletion();
}

} // namespace Editor
