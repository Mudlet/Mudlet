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

#include <chrono>
#include <memory>
#include <vector>

// One screen reader's own interface, which it voices whether or not Mudlet has focus
class TScreenReaderBackend
{
public:
    virtual ~TScreenReaderBackend() = default;
    // Connects if need be; false when this screen reader is not running
    virtual bool running() = 0;
    // Never interrupts what the screen reader is saying
    virtual bool speak(const QString& text) = 0;
    virtual void braille(const QString& text) = 0;
};

class TScreenReader : public QAccessible::ActivationObserver
{
public:
    // Ordered by preference; with none given, the screen readers this platform has
    explicit TScreenReader(std::vector<std::unique_ptr<TScreenReaderBackend>> backends = {});
    ~TScreenReader() override;

    // False when no screen reader took the text, so the caller can announce it another way
    bool speak(const QString& text);
    void accessibilityActiveChanged(bool active) override;

private:
    void selectBackend();
    bool deliver(const QString& text);
    void waitLonger();

    static constexpr std::chrono::milliseconds scmFirstWait{1000};
    static constexpr std::chrono::milliseconds scmLongestWait{30000};

    std::vector<std::unique_ptr<TScreenReaderBackend>> mBackends;
    TScreenReaderBackend* mpBackend = nullptr;
    bool mActive = false;
    // The last line timed out, so the screen reader is kept but not sent to until the wait is over
    bool mBusy = false;
    QElapsedTimer mSinceTry;
    std::chrono::milliseconds mWait = scmFirstWait;
};

#endif // MUDLET_TSCREENREADER_H
