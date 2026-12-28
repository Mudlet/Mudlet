/***************************************************************************
 *   Copyright (C) 2020 by Gustavo Sousa - gustavocms@gmail.com            *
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

#ifndef MUDLET_TSTRINGUTILS_H
#define MUDLET_TSTRINGUTILS_H

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <functional>
#include <string>
#include "utils.h"

#define CHAR_NEW_LINE '\n'
#define CHAR_CARRIAGE_RETURN '\r'
#define CHAR_END_OF_FILE '\xff'
#define CHAR_END_OF_TEXT '\003'
#define CHAR_END_OF_TRANSMISSION '\004'
#define CHAR_ESC '\033'

#define CHAR_IS_COMMIT_CHAR(ch) ((ch) == CHAR_NEW_LINE || (ch) == CHAR_CARRIAGE_RETURN || (ch) == CHAR_END_OF_FILE || (ch) == CHAR_END_OF_TRANSMISSION)

// Whether a byte ends the line a string sequence (OSC, DCS, SOS, PM or APC)
// started on, and with it the sequence: everything CHAR_IS_COMMIT_CHAR() calls
// the end of a line except the carriage return. cTelnet strips the game's own
// carriage returns and injects one of its own once the game goes quiet, to
// flush a line that is still arriving (cTelnet::slot_timerPosting()), so
// treating that one as an ending would cut a payload short merely for being
// bigger than one network packet timeout's worth of data
inline bool endsStringSequence(const char byte)
{
    return byte != CHAR_CARRIAGE_RETURN && CHAR_IS_COMMIT_CHAR(byte);
}

class TStringUtils
{
public:
    static bool isQuote(QChar ch);
    static bool isOneOf(QChar inputCharacter, const QString& characterSet);

    // Decode raw MXP bytes into text using the active session encoding.
    // Shared by the raw tag/content path and the attribute parser so both
    // interpret non-ASCII bytes identically.
    static QString decodeBytes(const std::string& bytes, const QByteArray& encoding);

    static QByteArray encodeBytes(const QString& text, const QByteArray& encoding);
};

#endif //MUDLET_TSTRINGUTILS_H
