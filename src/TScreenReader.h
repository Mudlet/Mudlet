#ifndef MUDLET_TSCREENREADER_H
#define MUDLET_TSCREENREADER_H

/***************************************************************************
 *   Copyright (C) 2026 by Vadim Peretokin - vadim.peretokin@mudlet.org    *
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

#include <QAccessible>
#include <QElapsedTimer>
#include <QObject>

#include <chrono>

struct PrismBackend;
struct PrismContext;
struct PrismRegistry;

// Speaks through the running screen reader's own interface, which it voices whether or not Mudlet has focus
class TScreenReader : public QObject, public QAccessible::ActivationObserver
{
    Q_OBJECT

public:
    // A null registry means the screen readers Prism was built with; tests pass their own, which must outlive this
    explicit TScreenReader(QObject* parent, PrismRegistry* registry = nullptr);
    ~TScreenReader() override;

    // False when no screen reader took the text, so the caller can announce it another way
    bool speak(const QString& text);
    void accessibilityActiveChanged(bool active) override;

private:
    void start();
    void stop();
    Q_INVOKABLE void selectBackend();
    void freeBackend();
    bool send(const QByteArray& utf8);
    void waitLonger();

    static constexpr std::chrono::milliseconds scmFirstWait{1000};
    static constexpr std::chrono::milliseconds scmLongestWait{30000};

    PrismRegistry* mpRegistry = nullptr;
    PrismContext* mpContext = nullptr;
    PrismBackend* mpBackend = nullptr;
    bool mBraille = false;
    // The last line timed out, so the screen reader is kept but not sent to until the wait is over
    bool mBusy = false;
    QElapsedTimer mSinceTry;
    std::chrono::milliseconds mWait = scmFirstWait;
};

#endif // MUDLET_TSCREENREADER_H
