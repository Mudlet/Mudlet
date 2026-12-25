#ifndef MUDLET_TCOMMANDPALETTE_H
#define MUDLET_TCOMMANDPALETTE_H

/***************************************************************************
 *   Copyright (C) 2026 by Mudlet Developers - mudlet@mudlet.org           *
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 *   This program is distributed in the hope that it will be useful,       *
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of        *
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the         *
 *   GNU General Public License for more details.                          *
 *                                                                         *
 *   You should have received a copy of the GNU General Public License     *
 *   along with this program; if not, write to the                         *
 *   Free Software Foundation, Inc.,                                       *
 *   59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.             *
 ***************************************************************************/

#include <QDialog>
#include <QList>
#include <QString>

#include <functional>

class QLabel;
class QLineEdit;
class QListWidget;
class mudlet;

struct CommandPaletteEntry
{
    QString id;
    QString category;
    QString title;
    QString subtitle;
    QString shortcutHint;
    bool enabled = true;
    std::function<void()> run;
};

class TCommandPalette : public QDialog
{
    Q_OBJECT

public:
    explicit TCommandPalette(mudlet* pMudlet, QWidget* parent = nullptr);

    void openPalette();
    void refreshEntries();
    void restyle();

    // Pure subsequence / prefix fuzzy scorer; returns -1 on no match, higher is better.
    static int fuzzyMatchScore(const QString& query, const QString& candidate);

    QLineEdit* searchInput() const { return mpSearchInput; }
    QListWidget* resultsList() const { return mpResultsList; }
    int visibleResultCount() const;
    bool executeSelectedEntry();

protected:
    bool eventFilter(QObject* pWatched, QEvent* pEvent) override;
    void changeEvent(QEvent* pEvent) override;

private:
    void populateFilteredList(const QString& query);
    void collectEntries();

    mudlet* mpMudlet = nullptr;
    QLineEdit* mpSearchInput = nullptr;
    QListWidget* mpResultsList = nullptr;
    QLabel* mpFooterHint = nullptr;
    QList<CommandPaletteEntry> mAllEntries;
    QList<int> mFilteredIndices;
};

#endif // MUDLET_TCOMMANDPALETTE_H
