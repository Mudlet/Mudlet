#ifndef MUDLET_TBUFFER_H
#define MUDLET_TBUFFER_H

/***************************************************************************
 *   Copyright (C) 2008-2013 by Heiko Koehn - KoehnHeiko@googlemail.com    *
 *   Copyright (C) 2014 by Ahmed Charles - acharles@outlook.com            *
 *   Copyright (C) 2015, 2017-2018, 2020, 2022-2023, 2026 by Stephen Lyons *
 *                                                        - slysven1@pm.me *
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


#include "TEncodingTable.h"
#include "THyperlinkStyling.h"
#include "TLinkStore.h"
#include "utils.h"

#include <QChar>
#include <QColor>
#include <QDebug>
#include <QMap>
#include <QPoint>
#include <QPointer>
#include <QQueue>
#include <QSet>
#include <QString>
#include <QStringDecoder>
#include <QStringList>
#include <QStringView>
#include <QVarLengthArray>
#include <QVector>

#include <array>
#include <deque>
#include <iterator>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

class Host;
class QJsonArray;
class QJsonObject;
class QRegularExpression;
class QTextCodec;
class QTimer;
struct TConsoleModel;
class THyperlinkVisibilityManager;
class TMarkdown;
struct TMarkdownBlock;
struct TMarkdownLine;
struct TMarkdownLink;
class TIngestPipeline;
struct TIngestJob;
struct TSpeculatedLine;

class WrapInfo
{
    friend class TBuffer;

public:
    const bool isNewline;
    const bool needsIndent;
    const int firstChar;
    const int lastChar;
    WrapInfo(bool isNewline, bool needsIndent, int firstChar, int lastChar)
    : isNewline(isNewline)
    , needsIndent(needsIndent)
    , firstChar(firstChar)
    , lastChar(lastChar)
    {
    }
};

class TChar
{
    friend class TBuffer;
    // Reads the Echo flag, which only the buffer itself looks at:
    friend class HostConsolePrintTest;

public:
    // clang-format off
    enum AttributeFlag {
        None = 0x0,
        // Replaces TCHAR_BOLD 2
        Bold = 0x1,                   // 0000 0000 0000 0000 0000 0000 0000 0001
        // Replaces TCHAR_ITALICS 1
        Italic = 0x2,                 // 0000 0000 0000 0000 0000 0000 0000 0010
        // Replaces TCHAR_UNDERLINE 4
        Underline = 0x4,              // 0000 0000 0000 0000 0000 0000 0000 0100
        // ANSI CSI SGR Overline (53 on, 55 off)
        Overline = 0x8,               // 0000 0000 0000 0000 0000 0000 0000 1000
        // Replaces TCHAR_STRIKEOUT 32
        StrikeOut = 0x10,             // 0000 0000 0000 0000 0000 0000 0001 0000
        // Extended underline styles for enhanced OSC 8 hyperlink support
        UnderlineWavy = 0x400000,     // 0000 0000 0100 0000 0000 0000 0000 0000
        UnderlineDotted = 0x800000,   // 0000 0000 1000 0000 0000 0000 0000 0000
        UnderlineDashed = 0x1000000,  // 0000 0001 0000 0000 0000 0000 0000 0000
        // NOT TCHAR_INVERSE (now Selected, below), but the two are EX-ORed when painting the character
        Reverse = 0x20,               // 0000 0000 0000 0000 0000 0000 0010 0000
        // Flashing less than 150 times a minute:
        Blink = 0x40,                 // 0000 0000 0000 0000 0000 0000 0100 0000
        // Flashing at least 150 times a minute:
        FastBlink = 0x80,             // 0000 0000 0000 0000 0000 0000 1000 0000
        // Alternate fonts 1 to 9 from SGR 11 m to SGR 19 m; we flag each one
        // separately so that trigger processing can select them individually
        // which could not be done should they be rolled up into just 4 bits.
        // As one can only be active at a time only the highest one should be
        // used if/when we can actually paint different fonts in a TConsole at
        // the same time; currently there is no MUD standard to specify what the
        // alternatives are:
        AltFont1 = 0x00100,           // 0000 0000 0000 0000 0000 0001 0000 0000
        AltFont2 = 0x00200,           // 0000 0000 0000 0000 0000 0010 0000 0000
        AltFont3 = 0x00400,           // 0000 0000 0000 0000 0000 0100 0000 0000
        AltFont4 = 0x00800,           // 0000 0000 0000 0000 0000 1000 0000 0000
        AltFont5 = 0x01000,           // 0000 0000 0000 0000 0001 0000 0000 0000
        AltFont6 = 0x02000,           // 0000 0000 0000 0000 0010 0000 0000 0000
        AltFont7 = 0x04000,           // 0000 0000 0000 0000 0100 0000 0000 0000
        AltFont8 = 0x08000,           // 0000 0000 0000 0000 1000 0000 0000 0000
        AltFont9 = 0x10000,           // 0000 0000 0000 0001 0000 0000 0000 0000
        // From SGR 8 m; however there is no MUD standard protocol to control
        // when we should show concealed text.
        Concealed = 0x20000,          // 0000 0000 0000 0010 0000 0000 0000 0000
        // A Markdown code span
        Code = 0x40000,               // 0000 0000 0000 0100 0000 0000 0000 0000
        // Mask for "is flashing" at any rate - will return a logical true
        // should either of the above be set - should both be set then FastBlink
        // should take preference over Blink:
        BlinkMask = 0xC0,             // 0000 0000 0000 0000 0000 0000 1100 0000
        // Mask for "any alternate font" - only the most significant one should
        // be used if more than one is set:
        AltFontMask = 0x1ff00,        // 0000 0000 0000 0001 1111 1111 0000 0000
        TestMask = 0x1c7ffff,         // 0000 0001 1100 0111 1111 1111 1111 1111 (includes extended underline styles and Code)
        // The remainder are internal use ones that do not related to SGR codes
        // that have been parsed from the incoming text.
        // Has been found in a search operation (currently Main Console only)
        // and has been given a highlight to indicate that:
        Found = 0x100000,             // 0000 0000 0001 0000 0000 0000 0000 0000
        // Replaces TCHAR_ECHO 16
        Echo = 0x200000,              // 0000 0000 0010 0000 0000 0000 0000 0000
        // In the showing console's selection. Not a display attribute (outside TestMask); dropped by the copy constructor:
        Selected = 0x2000000,         // 0000 0010 0000 0000 0000 0000 0000 0000
        // Bold as SGR 1, MXP or a link's style asked for it, whatever the colour. Bold is how it is painted:
        // not on a colour, which is brightened instead, and also after a 256-colour index from 8 to 15.
        // Outside TestMask, so only an app embedding Mudlet reads it:
        BoldAsked = 0x4000000,        // 0000 0100 0000 0000 0000 0000 0000 0000
        // Screen-reader-only attribute: silenced characters are omitted during verbalization.
        // Outside TestMask, so it does not affect painting or display attribute matching.
        Silenced = 0x8000000
    };
    // clang-format on
    Q_DECLARE_FLAGS(AttributeFlags, AttributeFlag)

    // White on black with no attributes. Explicit, so `return {}` cannot stand
    // in for it by accident:
    explicit TChar();
    // Another non-default constructor:
    TChar(const QColor& foreground, const QColor& background, const TChar::AttributeFlags flags = TChar::None, const int linkIndex = 0);
    // Inline because filling a run's format and copying out a finished line call it per character:
    TChar(const TChar& copy)
    : mFgColor(copy.mFgColor)
    , mBgColor(copy.mBgColor)
    , mFlags(copy.mFlags & ~Selected)
    , mLinkIndex(copy.mLinkIndex)
    , mRightHalf(copy.mRightHalf)
    {
    }
    // Under the rule of three, because we have a user defined copy-constructor,
    // we should also have a destructor and an assignment operator but they can,
    // in this case, be default ones:
    TChar& operator=(const TChar&) = default;
    // Moving is not copying: a std::vector of TChars relocates its elements
    // when it outgrows its allocation, and the characters of a line the user
    // has selected have to stay selected when that happens. Declaring the
    // copy-constructor above suppressed the implicit move, so without these
    // the vector would relocate through the copy-constructor and quietly
    // deselect every line that text was appended to.
    TChar(TChar&&) = default;
    TChar& operator=(TChar&&) = default;
    ~TChar() = default;

    bool operator==(const TChar&) const;
    // Every setter restyles the whole character, so a split right half (see
    // setRightHalf()) takes the same change:
    void setColors(const QColor& newForeGroundColor, const QColor& newBackGroundColor)
    {
        mFgColor = newForeGroundColor.rgba();
        mBgColor = newBackGroundColor.rgba();
        if (Q_UNLIKELY(mRightHalf)) {
            restyleRightHalf(&mFgColor, &mBgColor, None, None);
        }
    }
    // Only considers the flags within TestMask - so not Echo or Found:
    void setAllDisplayAttributes(const AttributeFlags newDisplayAttributes)
    {
        mFlags = (mFlags & ~TestMask) | (newDisplayAttributes & TestMask);
        if (Q_UNLIKELY(mRightHalf)) {
            restyleRightHalf(nullptr, nullptr, TestMask, newDisplayAttributes);
        }
    }
    // Sets or clears just the given flags, which may include non-display ones such as Found:
    void setAttributes(const AttributeFlags attributes, const bool state)
    {
        mFlags = state ? (mFlags | attributes) : (mFlags & ~attributes);
        if (Q_UNLIKELY(mRightHalf) && (attributes & TestMask)) {
            restyleRightHalf(nullptr, nullptr, attributes & TestMask, state ? attributes : None);
        }
    }
    void setForeground(const QColor& newColor)
    {
        mFgColor = newColor.rgba();
        if (Q_UNLIKELY(mRightHalf)) {
            restyleRightHalf(&mFgColor, nullptr, None, None);
        }
    }
    void setBackground(const QColor& newColor)
    {
        mBgColor = newColor.rgba();
        if (Q_UNLIKELY(mRightHalf)) {
            restyleRightHalf(nullptr, &mBgColor, None, None);
        }
    }
    void setTextFormat(const QColor& newFgColor, const QColor& newBgColor, const AttributeFlags newDisplayAttributes)
    {
        setColors(newFgColor, newBgColor);
        setAllDisplayAttributes(newDisplayAttributes);
    }
    // A legacy double-byte character whose two bytes arrived with different
    // renditions paints its right half in the colours and display attributes of
    // `right`; everything else (link, selection, search highlight) is shared:
    void setRightHalf(const TChar& right) { setRightHalf(right.mFgColor, right.mBgColor, right.mFlags); }
    bool hasSplitFormat() const { return mRightHalf; }
    TChar rightHalf() const;

    // The same color QColor::fromRgba() gives, built inline: that one is an
    // out-of-line call, and painting asks for both colors of every cell.
    QColor foreground() const { return QColor(qRed(mFgColor), qGreen(mFgColor), qBlue(mFgColor), qAlpha(mFgColor)); }
    QColor background() const { return QColor(qRed(mBgColor), qGreen(mBgColor), qBlue(mBgColor), qAlpha(mBgColor)); }
    // For comparing colors without building a QColor:
    QRgb foregroundRgba() const { return mFgColor; }
    QRgb backgroundRgba() const { return mBgColor; }
    AttributeFlags allDisplayAttributes() const { return mFlags & TestMask; }
    void select() { mFlags |= Selected; }
    void deselect() { mFlags &= ~Selected; }
    bool isSelected() const { return mFlags & Selected; }
    int linkIndex() const { return mLinkIndex; }
    bool isBold() const { return mFlags & Bold; }
    bool isItalic() const { return mFlags & Italic; }
    bool isUnderlined() const { return mFlags & Underline; }
    bool isOverlined() const { return mFlags & Overline; }
    bool isStruckOut() const { return mFlags & StrikeOut; }
    bool isReversed() const { return mFlags & Reverse; }
    bool isConcealed() const { return mFlags & Concealed; }
    bool isCode() const { return mFlags & Code; }
    bool isBoldAsked() const { return mFlags & BoldAsked; }
    bool isFound() const { return mFlags & Found; }
    bool isSilenced() const { return mFlags & Silenced; }
    // Extended underline style accessors for enhanced OSC 8 hyperlink support
    bool isUnderlineWavy() const { return mFlags & UnderlineWavy; }
    bool isUnderlineDotted() const { return mFlags & UnderlineDotted; }
    bool isUnderlineDashed() const { return mFlags & UnderlineDashed; }

    // Special case - if fast blink is set then do NOT say that blink is set to
    // preserve priority of the former over the latter:
    bool isBlinking() const { return (mFlags & FastBlink) ? false : (mFlags & Blink); }
    bool isFastBlinking() const { return mFlags & FastBlink; }
    quint8 alternateFont() const;
    static TChar::AttributeFlag alternateFontFlag(const quint8 altFontNumber)
    {
        switch (altFontNumber) {
        case 1:
            return AltFont1;
        case 2:
            return AltFont2;
        case 3:
            return AltFont3;
        case 4:
            return AltFont4;
        case 5:
            return AltFont5;
        case 6:
            return AltFont6;
        case 7:
            return AltFont7;
        case 8:
            return AltFont8;
        case 9:
            return AltFont9;
        default:
            Q_ASSERT_X(altFontNumber < 10, "alternateFontFlag", "value out of range 0 to 9");
            return None;
        }
    }
    static QString attributeType(const AttributeFlag flag)
    {
        switch (flag) {
        case None:
            return qsl("None");
        case Bold:
            return qsl("Bold");
        case Italic:
            return qsl("Italic");
        case Underline:
            return qsl("Underline");
        case Overline:
            return qsl("Overline");
        case StrikeOut:
            return qsl("StrikeOut");
        case Reverse:
            return qsl("Reverse");
        case Blink:
            return qsl("Blink");
        case FastBlink:
            return qsl("FastBlink");
        case AltFont1:
            return qsl("AltFont1");
        case AltFont2:
            return qsl("AltFont2");
        case AltFont3:
            return qsl("AltFont3");
        case AltFont4:
            return qsl("AltFont4");
        case AltFont5:
            return qsl("AltFont5");
        case AltFont6:
            return qsl("AltFont6");
        case AltFont7:
            return qsl("AltFont7");
        case AltFont8:
            return qsl("AltFont8");
        case AltFont9:
            return qsl("AltFont9");
        case Concealed:
            return qsl("Concealed");
        case Code:
            return qsl("Code");
        case UnderlineWavy:
            return qsl("UnderlineWavy");
        case UnderlineDotted:
            return qsl("UnderlineDotted");
        case UnderlineDashed:
            return qsl("UnderlineDashed");
        default:
            return qsl("Unknown");
        }
    }

private:
    // One per scrollback character, so QRgb rather than 16-byte QColors; the text pipeline's colors are
    // all 8-bit RGB, which QRgb holds exactly.
    QRgb mFgColor = 0;
    QRgb mBgColor = 0;
    AttributeFlags mFlags = None;
    // TLinkStore ids never exceed TLinkStore::scmMaxLinks:
    quint16 mLinkIndex = 0;
    // 0, or the index of this character's right-half rendition in a process-wide
    // table that interns each distinct one - so a split costs no extra memory per
    // character and needs no remapping when a character moves between buffers:
    quint16 mRightHalf = 0;
    // Note: Decoration colors (underline/overline/strikeout) are stored in TLinkStore
    // for memory efficiency - they are looked up via linkIndex() at render time.

    void setRightHalf(QRgb foreground, QRgb background, AttributeFlags flags);
    void restyleRightHalf(const QRgb* foreground, const QRgb* background, AttributeFlags mask, AttributeFlags flags);
};
Q_DECLARE_OPERATORS_FOR_FLAGS(TChar::AttributeFlags)
// std::vector only relocates by moving if the move cannot throw; otherwise it
// falls back to the copy-constructor, which deselects.
static_assert(std::is_nothrow_move_constructible_v<TChar>);
static_assert(sizeof(TChar) == 16, "TChar has grown - every character of every buffered line is one of these");

// The formatting of one buffered line, read like a const std::vector<TChar>. Most game lines arrive
// in one rendition, so those are kept as a single TChar and a count, which saves a heap block per
// line; expand() turns a line into one TChar per character before a caller writes to its characters.
class TLineFormat
{
public:
    class const_iterator
    {
    public:
        using iterator_category = std::random_access_iterator_tag;
        using value_type = TChar;
        using difference_type = std::ptrdiff_t;
        using pointer = const TChar*;
        using reference = const TChar&;

        const_iterator() = default;
        // A stride of 0 reads the one shared TChar at every index
        const_iterator(const TChar* base, difference_type index, difference_type stride)
        : mpBase(base)
        , mIndex(index)
        , mStride(stride)
        {
        }
        reference operator*() const { return mpBase[mIndex * mStride]; }
        pointer operator->() const { return mpBase + mIndex * mStride; }
        reference operator[](difference_type offset) const { return mpBase[(mIndex + offset) * mStride]; }
        const_iterator& operator++()
        {
            ++mIndex;
            return *this;
        }
        const_iterator operator++(int)
        {
            const_iterator previous = *this;
            ++mIndex;
            return previous;
        }
        const_iterator& operator--()
        {
            --mIndex;
            return *this;
        }
        const_iterator operator--(int)
        {
            const_iterator previous = *this;
            --mIndex;
            return previous;
        }
        const_iterator& operator+=(difference_type offset)
        {
            mIndex += offset;
            return *this;
        }
        const_iterator& operator-=(difference_type offset)
        {
            mIndex -= offset;
            return *this;
        }
        friend const_iterator operator+(const_iterator it, difference_type offset) { return it += offset; }
        friend const_iterator operator+(difference_type offset, const_iterator it) { return it += offset; }
        friend const_iterator operator-(const_iterator it, difference_type offset) { return it -= offset; }
        friend difference_type operator-(const const_iterator& lhs, const const_iterator& rhs) { return lhs.mIndex - rhs.mIndex; }
        friend bool operator==(const const_iterator& lhs, const const_iterator& rhs) { return lhs.mIndex == rhs.mIndex; }
        friend auto operator<=>(const const_iterator& lhs, const const_iterator& rhs) { return lhs.mIndex <=> rhs.mIndex; }

    private:
        const TChar* mpBase = nullptr;
        difference_type mIndex = 0;
        difference_type mStride = 0;
    };
    using value_type = TChar;
    using size_type = std::size_t;
    using difference_type = std::ptrdiff_t;
    using const_reference = const TChar&;

    TLineFormat() = default;
    // Not explicit, so a finished std::vector<TChar> is stored as a line without ceremony
    TLineFormat(std::vector<TChar>&& chars); // NOLINT(runtime/explicit)
    explicit TLineFormat(const std::vector<TChar>& chars);
    TLineFormat(const TLineFormat&) = default;
    TLineFormat& operator=(const TLineFormat&) = default;
    // Leaves the source empty, as a moved-from std::vector is in practice
    TLineFormat(TLineFormat&& other) noexcept
    : mChars(std::move(other.mChars))
    , mUniform(std::move(other.mUniform))
    , mUniformCount(std::exchange(other.mUniformCount, 0))
    {
    }
    TLineFormat& operator=(TLineFormat&& other) noexcept
    {
        mChars = std::move(other.mChars);
        mUniform = std::move(other.mUniform);
        mUniformCount = std::exchange(other.mUniformCount, 0);
        return *this;
    }
    ~TLineFormat() = default;

    size_type size() const { return mUniformCount + mChars.size(); }
    bool empty() const { return size() == 0; }
    const TChar& operator[](size_type index) const { return mUniformCount ? mUniform : mChars[index]; }
    // Out of range throws as std::vector::at() does
    const TChar& at(size_type index) const { return (index < mUniformCount) ? mUniform : mChars.at(index); }
    const TChar& front() const { return mUniformCount ? mUniform : mChars.front(); }
    const TChar& back() const { return mUniformCount ? mUniform : mChars.back(); }
    const_iterator begin() const { return mUniformCount ? const_iterator(&mUniform, 0, 0) : const_iterator(mChars.data(), 0, 1); }
    const_iterator end() const { return mUniformCount ? const_iterator(&mUniform, mUniformCount, 0) : const_iterator(mChars.data(), mChars.size(), 1); }
    const_iterator cbegin() const { return begin(); }
    const_iterator cend() const { return end(); }
    // Stored as one shared TChar; a line held per character may still look uniform
    bool uniform() const { return mUniformCount; }
    // The one TChar every character shares, so writing it restyles them all; null unless uniform()
    TChar* sharedFormat() { return mUniformCount ? &mUniform : nullptr; }
    // The per-character storage's heap block, null when none is held
    const TChar* heapData() const { return mChars.data(); }
    size_type capacity() const { return mChars.capacity(); }

    // Invalidates every reference and iterator into the line, and the vector returned stays valid only until
    // the next non-const call
    std::vector<TChar>& expand();
    std::vector<TChar> toVector() const;
    // Selects [from, to); a line stored as one TChar stays that way when all of it is selected
    void select(size_type from, size_type to);
    // Stores a selected line as one TChar when deselecting it leaves every character alike
    void deselect();
    // As std::vector::insert() would, so format is stored deselected
    void insert(size_type index, size_type count, const TChar& format);
    void append(size_type count, const TChar& format) { insert(size(), count, format); }
    // Removes [from, to)
    void erase(size_type from, size_type to)
    {
        if (mUniformCount) {
            mUniformCount -= to - from;
        } else {
            mChars.erase(mChars.begin() + static_cast<difference_type>(from), mChars.begin() + static_cast<difference_type>(to));
        }
    }
    void clear()
    {
        mChars.clear();
        mUniformCount = 0;
    }
    void swap(TLineFormat& other) noexcept
    {
        mChars.swap(other.mChars);
        std::swap(mUniform, other.mUniform);
        std::swap(mUniformCount, other.mUniformCount);
    }

private:
    // Empty while mUniformCount is not
    std::vector<TChar> mChars;
    TChar mUniform;
    size_type mUniformCount = 0;
};
static_assert(std::is_nothrow_move_constructible_v<TLineFormat>);


class TBuffer
{
    friend class TBufferCustomEscapeTest;
    // Binds mpModel once the whole model, managers included, is built.
    friend struct TConsoleModel;

    // Reads the deferred-logging state directly, to pin that
    // logRemainingOutput() clears it even when there is no view to log through:
    friend class ConsoleModelExtractionTest;

    // Binds a buffer of its own to the main console's model, the only one
    // whose stalled MXP tag the watchdog writes out, so it can destroy that
    // buffer while the write-out is queued:
    friend class MxpWatchdogBufferLifetimeTest;

    // Drives a second buffer's parser on the ingest worker, see TIngestPipeline:
    friend class TIngestPipeline;

    static inline const TEncodingTable& csmEncodingTable = TEncodingTable::csmDefaultInstance;

    static inline const int TCHAR_IN_BYTES = sizeof(TChar);
    static inline int smPlatformMaxBufferSize = 0;

public:
    // limit on how many characters a single echo can accept for performance reasons
    static inline const int MAX_CHARACTERS_PER_ECHO = 1000000;

    // Resolved from the encoding name when it changes, not in the per-byte loop:
    enum class Decoder : quint8 { Ascii, Latin1, Gbk, Gb18030, EucKr, Big5, ShiftJis, EucJp, Utf8 };

    // What the parser carries from one byte to the next. A line parsed ahead on the ingest worker is
    // used only where this buffer's state is the one the worker parsed it from.
    struct ParseState
    {
        QColor foreground;
        QColor foregroundLight;
        QColor background;
        TChar pendingLeadFormat;
        qint8 foregroundAnsiIndex = csmHostColorIndex;
        qint8 backgroundAnsiIndex = csmHostColorIndex;
        std::string incompleteSequenceBytes;
        Decoder decoder = Decoder::Ascii;
        char pendingLead = 0;
        quint8 altFont = 0;
        bool gotEsc = false;
        bool gotEscCharset = false;
        bool gotCsi = false;
        bool gotOsc = false;
        bool gotString = false;
        bool isDefaultColor = true;
        bool bold = false;
        bool boldAsked = false;
        bool italics = false;
        bool overline = false;
        bool reverse = false;
        bool strikeOut = false;
        bool underline = false;
        bool underlineWavy = false;
        bool underlineDotted = false;
        bool underlineDashed = false;
        bool blink = false;
        bool fastBlink = false;
        bool concealed = false;
        bool hyperlinkActive = false;
    };
    // What the parser reads from Host, as of when a unit was handed to the ingest worker
    struct ParseConfig
    {
        QColor hostForeground;
        QColor hostBackground;
        quint64 colourGeneration = 0;
        bool haveColorSpaceId = false;
        bool mxpBold = false;
        bool mxpItalic = false;
        bool mxpUnderline = false;
        bool mxpStrikeOut = false;
        bool mxpColourOrLink = false;
    };

    // As per QDateTime::toString(). Translatable, so overwritten once at startup and fixed thereafter:
    static inline QString smTimeStampFormat = qsl("hh:mm:ss.zzz ");

    // Shown for continuation lines. Must match smTimeStampFormat's width: layoutLine() advances columns by
    // smTimeStampFormat.size() whatever it paints, so another width shifts the text origin and the
    // mouse-to-column mapping:
    static inline QString smBlankTimeStamp = qsl("------------ ");
    // timeBuffer entries: arrival time in milliseconds since the epoch, or csmNoTimeStamp (timeStampText()
    // shows nothing) or csmWrappedLineTimeStamp (a line wrapping split off the one above; shows smBlankTimeStamp)
    static constexpr qint64 csmNoTimeStamp = -1;
    static constexpr qint64 csmWrappedLineTimeStamp = -2;
    static QString formatTimeStamp(qint64 msecs);
    QString timeStampText(const int line) const { return formatTimeStamp(timeBuffer.at(line)); }

    explicit TBuffer(Host* pH);
    ~TBuffer();
    TBuffer(const TBuffer& other);
    TBuffer& operator=(const TBuffer& other);
    QPoint insert(QPoint&, const QString& text, int, int, int, int, int, int, bool bold, bool italics, bool underline, bool strikeout);
    bool insertInLine(QPoint& cursor, const QString& what, const TChar& format);
    void expandLine(int y, int count, TChar&);
    int wrapLine(int startLine, int maxWidth, int indentSize, int hangingIndentSize);
    // At the width and indents text is appended with
    int wrapLine(int startLine) { return wrapLine(startLine, mWrapAt, mWrapIndent, mWrapHangingIndent); }
    void log(int, int);
    QString assembleLog(int fromLine, int toLine);
    inline int skipSpacesAtBeginOfLine(const int row, const int column);
    // Gives the id the link was stored under
    int addLink(bool, const QString& text, QStringList& command, QStringList& hint, const TChar& format, const QVector<int>& luaReference = QVector<int>());
    // line is the first the link can land on, by default the last line
    int addLinkToStore(const QStringList& links, const QStringList& hints, const QVector<int>& luaReference = QVector<int>(), const QString& expireName = QString(), int line = -1);
    QString bufferToHtml(const bool showTimeStamp = false, const int row = -1, const int endColumn = -1, const int startColumn = 0, int spacePadding = 0);
    int size() { return static_cast<int>(buffer.size()); }
    // Counts trimmed lines as well, so it keeps rising while a full buffer drops its oldest.
    qint64 linesAddedTotal() const { return mLinesRemovedTotal + static_cast<qint64>(buffer.size()); }
    // Whether word wrapping split this line off the end of the one before it
    bool wrapsFromPreviousLine(int lineNumber) const;
    int wrapGapBefore(int lineNumber) const;
    int wrapIndentWidth(int lineNumber) const;
    bool isEmpty() const { return buffer.size() == 0; }
    QString& line(int lineNumber);
    bool silenceLine(int lineNumber);
    bool silenceCurrentTriggerLine();
    void silenceText(int lineNumber, const QString& text);
    void silenceTextInCurrentTriggerLine(const QString& text);
    void setSilenceIncomingLines(bool enabled) { mSilenceIncomingLines = enabled; }
    bool getLineSilencing() const { return mSilenceIncomingLines; }
    bool isCharacterSilenced(int lineNumber, int column) const;
    // Colors of the current trigger-pass line as committed, before any
    // trigger ran; nullptr when lineNumber is not the line being processed:
    const TLineFormat* preTriggerPassLine(int lineNumber) const;
    // The one color pair shared by every character of that same line, or
    // nullptr when its colors vary or there is no snapshot for it:
    const TChar* preTriggerPassLineUniformColors(int lineNumber);
    // Where the line a trigger pass was handed is now, after triggers earlier in the
    // pass, or a nested pass, deleted or rewrapped lines above it or the buffer trimmed
    // its oldest; csmDetachedTriggerPassLine once the line itself has been deleted.
    // Any other line number is handed back as it is.
    int triggerPassLineNow(int lineNumber) const;
    // Where a span {start, length} of the line a trigger pass was handed is now, after
    // scripts earlier in the pass inserted, removed or replaced text in it; text patterns
    // match the line as it arrived, so their captures need this before they are used
    std::pair<int, int> triggerPassSpanNow(int lineNumber, int from, int length) const;
    bool triggerPassLineEdited(int lineNumber) const { return lineNumber >= 0 && lineNumber == mTriggerPassLineAsCommitted && !mTriggerPassLineEdits.empty(); }
    // What color matching reads for a pass line that has been deleted: its colors as
    // they arrived and its text as it was when it went
    const TLineFormat& detachedTriggerPassLine() const { return mPreTriggerPassLine; }
    const QString& detachedTriggerPassLineText() const { return mDetachedTriggerPassLineText; }
    static constexpr int csmDetachedTriggerPassLine = -2;
    // Whether a trigger pass, the current one or one a feedTriggers() paused, is running over the line,
    // or over one a wrap split it off
    bool triggerPassRunningOn(int lineNumber) const;
    bool triggerPassUnderWay() const { return !mEnclosingTriggerPasses.isEmpty(); }
    int find(int line, const QString& what, int pos);
    QStringList split(int line, const QString& splitter);
    QStringList split(int line, const QRegularExpression& splitter);
    bool replaceInLine(QPoint& start, QPoint& end, const QString& with, TChar& format);
    bool deleteLine(int);
    bool deleteLines(int from, int to);
    bool applyAttribute(const QPoint& P_begin, const QPoint& P_end, const TChar::AttributeFlags attributes, const bool state);
    bool applyLink(const QPoint& P_begin, const QPoint& P_end, const QStringList& linkFunction, const QStringList& linkHist, QVector<int> luaReference = QVector<int>());
    bool applyFgColor(const QPoint&, const QPoint&, const QColor&);
    bool applyBgColor(const QPoint&, const QPoint&, const QColor&);
    void appendBuffer(const TBuffer& chunk);
    bool moveCursor(QPoint& where);
    int getLastLineNumber();
    qint64 linesRemovedTotal() const { return mLinesRemovedTotal; }
    // Only the lines dropped off the top for the line limit, each of which moves every line left up by one
    qint64 linesTrimmedTotal() const { return mLinesTrimmedTotal; }
    QStringList getEndLines(int);
    void clear();

    struct CustomVisualCodes
    {
        std::string reset;
        std::string fg;
        std::string bg;
        std::string bold;
        std::string italic;
        std::string underline;
        std::string blink;
        std::string reset2;
        std::vector<std::string> inlineCodes;
    };

    void resetCustomEscapeState();
    void setNextChunkEndsWithPromptMarker(bool endsWithPrompt) { mNextChunkEndsWithPromptMarker = endsWithPrompt; }
    void clearLinkState(const QSet<int>& stillLiveLinkIds = {});
    QSet<int> collectActiveLinkIds() const;
    void clearLastLine();
    QPoint getEndPos();
    void translateToPlainText(std::string& incoming, bool isFromServer = false);
    // How many newlines the chunk being decoded carries in total, zero outside
    // one - see translateToPlainTextInner().
    int pendingChunkLines() const { return mPendingChunkLines; }
    // Commits a line held back by the server-wrap undoing (Host::mUndoServerWrap)
    // - public so that the connection teardown and Host's flush timer can
    // flush it:
    void flushPendingServerWrapJoin(const bool endsHyperlink = true);
    // Commits a table's rows held for its column widths
    void flushMarkdownHeldLines();
    // The tag of the paragraph the line belongs to, or null
    const TMarkdownBlock* markdownBlock(int lineNumber) const;
    const TMarkdown* markdown() const { return mpMarkdown.get(); }
    QString markdownParagraphText(int lineNumber) const;
    // The first and last row of the paragraph a row belongs to: a row that word wrapping split off, and that carries no
    // Markdown tag of its own, belongs with the row before it
    int paragraphHead(int row) const;
    int paragraphLast(int row) const;
    // The columns of a paragraph's first row that its tag's offsets count past
    int markdownHeadIndent(int head) const;
    void endMarkdown();
    QString spokenLine(int lineNumber) const;
    bool holdsServerWrapLine() const { return !mServerWrapPendingLine.isEmpty(); }
    // How long to hold a full-width line for its continuation before deciding
    // it really was complete:
    static constexpr int csmServerWrapFlushDelayMs = 300;
    void flushPendingDestinationContent();
    void resetCurrentTextFormat();
    // Drops any half-received ANSI sequence or multi-byte character, on both
    // the Game Server and the local channel. Only a connection boundary (or a
    // test fixture) should use this: a sequence split across Game Server
    // packets relies on that state surviving between calls to
    // translateToPlainText():
    void resetSequenceParserState();
    // timeStampOverride keeps the arrival time for held-back content being replayed; csmNoTimeStamp stamps it now:
    void append(const QString& chunk,
                int sub_start,
                int sub_end,
                const QColor& fg,
                const QColor& bg,
                const TChar::AttributeFlags flags = TChar::None,
                const int linkID = 0,
                const qint64 timeStampOverride = csmNoTimeStamp);
    // Only the bits within TChar::TestMask are considered for formatting:
    void append(const QString& chunk, const int sub_start, const int sub_end, const TChar& format, const int linkID = 0);
    void appendFormatted(const QString& text, const std::vector<TChar>& formatting, const TLinkStore& sourceLinkStore);
    void appendLine(const QString& chunk,
                    const int sub_start,
                    const int sub_end,
                    const QColor& fg,
                    const QColor& bg,
                    TChar::AttributeFlags flags = TChar::None,
                    const int linkID = 0,
                    const qint64 timeStampOverride = csmNoTimeStamp);
    void appendEmptyLine();
    void setWrapAt(int i) { mWrapAt = i; }
    void setWrapIndent(int i) { mWrapIndent = i; }
    void setWrapHangingIndent(int i) { mWrapHangingIndent = i; }
    void updateColors();
    void copyInto(const QPoint&, const QPoint&, TBuffer& slice) const;
    void cutInto(QPoint&, QPoint&, TBuffer& slice);
    void paste(QPoint&, const TBuffer&);
    void setBufferSize(int requestedLinesLimit, int batch);
    int getMaxBufferSize();
    // Replaces what getMaxBufferSize() estimates from the machine's memory, for a platform that stops a process long
    // before that is used up (Android); 0 goes back to the estimate
    static void setPlatformMaxBufferSize(int lines);
    int getLastClickedLinkIndex() const { return mLastClickedLinkIndex; }
    void setLastClickedLinkIndex(int index) { mLastClickedLinkIndex = index; }
    void clearLastClickedLinkIndex() { mLastClickedLinkIndex = 0; }
    static const QList<QByteArray> getEncodingNames();
    void logRemainingOutput();
    void appendLog(const QString& text);

    // OSC 8 hyperlink documentation examples - triggered by secret phrase
    void injectOSC8DocumentationExamples();
    // The Markdown Text for MUDs demo, written by its own command
    bool answerMarkdownDemoCommand(const QString& command);
    void injectMarkdownDemo();
    void changeMarkdownDemo(const QString& change);
    // For specs: how many lines the ingest worker parsed that this buffer committed without parsing them again
    quint64 linesParsedAhead() const;

    static Decoder decoderFor(const QByteArray&);
    // It would have been nice to do this with Qt's signals and slots but that
    // is apparently incompatible with using a default constructor - sigh!
    void encodingChanged(const QByteArray&);
    void clearSearchHighlights();

    static int lengthInGraphemes(const QString& text);


    std::vector<TChar> bufferLine;
    // stores the text attributes (TChars) that make up each line of text in the buffer
    std::deque<TLineFormat> buffer;
    // stores the actual content of lines
    QStringList lineBuffer;
    // each line's arrival time, see csmNoTimeStamp
    QList<qint64> timeBuffer;
    // stores a boolean whenever the line is a prompt one
    QList<bool> promptBuffer;
    // stores, for a line that word wrapping split off the one before it, how
    // many spaces the break dropped between the two - a copy puts them back;
    // for the first line of a paragraph, how many columns of wrap indent it carries
    QList<quint16> wrapGapBuffer;
    // An id of the line's Markdown tag, 0 for a line that has none or that column wrapping split off
    QList<quint32> markdownBuffer;
    // Each line's id, from 1, which no other line of the buffer is given while it lasts: a line keeps its id when lines
    // around it are trimmed or deleted, but for a wrapped row that takes the id of its paragraph's deleted first row,
    // and so does the first of the lines a rewrap splits it into. Empty except between keepLineIds() and
    // dropLineIds(), as only a frontend with no window reads them, and only while an app follows its lines.
    QList<qint64> lineIdBuffer;
    // Gives every line an id from now on, those already held included
    void keepLineIds();
    // Ids given after keepLineIds() is called again are new ones
    void dropLineIds();
    bool lineIdsKept() const { return mLineIdsKept; }
    TLinkStore mLinkStore;
    int mLinesLimit = 10000;
    int mBatchDeleteSize = 1000;
    int mWrapAt = 99999999;
    int mWrapIndent = 0;
    int mWrapHangingIndent = 0;
    int mCursorY = 0;
    bool mEchoingText = false;

private:
    // Reads which removed links are waiting for a sweep
    friend class TrackedLinkTrimTest;
    int mLinesUntilLinkSweep = 0;
    QSet<int> mLinkIdsRemovedSinceSweep;
    qint64 mLinesRemovedTotal = 0;
    qint64 mNextLineId = 1;
    bool mLineIdsKept = false;
    qint64 mLinesTrimmedTotal = 0;
    // Where spokenLine() last found a table's header, as a row plus mLinesTrimmedTotal, so each row of a long table
    // does not search back to it again
    mutable quint32 mSpokenHeaderTable = 0;
    mutable qint64 mSpokenHeaderLineId = -1;
    QHash<int, qint64> mLinkIdIssuedAtLine;
    bool linkHoldsState(const int id) const;
    QSet<int> collectLiveLinkIdsResettingIssueLines();
    QSet<int> liveLinkIdsOutsideTheLines();
    QSet<int> linkIdsOnTheLinesStillToCome() const;
    void dropStateOfRemovedLinks();
    void noteRemovedLinkId(int id, qint64 lastLine, bool tell = true);
    void noteRemovedLinks(const TLineFormat& line, qint64 lineNumber, int from = 0, int to = -1, bool tell = true);
    THyperlinkVisibilityManager* hyperlinkVisibilityManagerOrNull();
    TChar currentFormat() const;
    inline QList<WrapInfo> getWrapInfo(const QString& lineText, bool isNewline, bool startsIndented, const int maxWidth, const int indent, const int hangingIndent);
    void shrinkBuffer();
    void spliceInsertIntoPreTriggerPassLine(int y, int x, int count, const TChar& format);
    void spliceEraseFromPreTriggerPassLine(int y, int x, int xEnd);
    void wrapPreTriggerPassLine(const WrapInfo& firstSegment, int indentWidth);
    void noteFoundLines(int first, int last);
    void materialisePreTriggerPassLine(int y);
    void noteTriggerPassLineEdit(int y, int x, int removed, int inserted);
    void triggerPassLinesRemoved(int from, int to);
    void triggerPassSegmentTaken(int lineNumber);
    int remapLinkId(const TLinkStore& sourceLinkStore, int sourceLinkId, QHash<int, int>& remappedLinkIds, int line = -1);
    int calculateWrapPosition(int lineNumber, int begin, int end);
    void handleNewLine();
    void translateToPlainTextInner(std::string& incoming, bool isFromServer);
    void translateWholeText(std::string& incoming, bool isFromServer);
    // Also runs on the ingest worker: read Host only through the mpParseConfig accessors, and call speculationStops() before any effect, logging included
    void parseChunk(std::string& localBuffer, bool isFromServer, const QVector<QChar>& encodingLookupTable, size_t localBufferDecodableLength, TIngestJob* speculation, size_t startPosition = 0);
    bool speculationEligible() const;
    ParseState parseState() const;
    bool parseStateIs(const ParseState&) const;
    void setParseState(const ParseState&);
    ParseConfig parseConfig() const;
    bool parseConfigIs(const ParseConfig&) const;
    void replaySpeculatedLines(TIngestJob&, size_t& localBufferPosition, bool isFromServer);
    bool recordSpeculatedLine(char ch, size_t& localBufferPosition, bool forcedLineBreak);
    bool speculatedLineTooLong(size_t moreChars);
    void verifySpeculatedLine(const TSpeculatedLine&, char ch, size_t localBufferPosition, bool forcedLineBreak) const;
    // In the worker's buffer: marks the unit as not parsed ahead from here, before a side effect
    bool speculationStops()
    {
        if (Q_UNLIKELY(mpSpeculationSink)) {
            mSpeculationStopped = true;
            return true;
        }
        return false;
    }
    bool mxpProcessorEnabled() const;
    bool mxpClientBold() const;
    bool mxpClientItalic() const;
    bool mxpClientUnderline() const;
    bool mxpClientStrikeOut() const;
    bool hostHaveColorSpaceId() const;
    const QColor& hostForeground() const;
    const QColor& hostBackground() const;
    void swapParserSequenceState();
    void warnAboutDiscardedStringSequence(const QString& what, const std::string& localBuffer, const size_t spanStart, const size_t spanEnd);
    bool processUtf8Sequence(const std::string&, bool, size_t, size_t&, bool&);
    bool processGBSequence(const std::string&, bool, bool, size_t, size_t&, bool&);
    bool processBig5Sequence(const std::string&, bool, size_t, size_t&, bool&);
    bool processEUC_KRSequence(const std::string&, bool, size_t, size_t&, bool&);
    bool processJapaneseSequence(const std::string&, bool, size_t, size_t&, bool&);
    bool processDoubleByteSequence(const std::string&, bool, size_t, size_t&, bool&);
    static bool doubleByteLead(Decoder, quint8);
    static bool doubleByteTrail(Decoder, quint8);
    void styleForCurrentLink(TChar&);
    void flushPendingLead();
    void clearSequenceLatches();
    void endLocalFeedSequences();
    void appendReplacementCharacter(TChar);
    void appendMxpText(const QString&);
    void appendLinkedText(const QString&, TChar);
    static QStringDecoder multibyteDecoderFor(Decoder, const QByteArray&);
    bool decodeMultibyteSequence(QByteArrayView, QStringView&);
    // Views into the string decodeSGR() was handed, so none may outlive that call.
    using SgrParameters = QVarLengthArray<QStringView, 12>;
    void decodeSGR(QStringView);
    void decodeSGR38(const SgrParameters&, bool isColonSeparated = true);
    void decodeSGR48(const SgrParameters&, bool isColonSeparated = true);
    const QColor& ansiColor(int index) const;
    void setAnsiForeground(int index);
    void setAnsiBackground(int index);
    void decodeOSC(const QString&);
    bool hyperlinkActionsForUri(const QString& rawUrl, QStringList& command, QStringList& hint, bool* hasCustomTooltip = nullptr);
    void finaliseActiveHyperlink();
    void registerLinkVisibility(const int linkId, const int column, const int length, const Mudlet::HyperlinkStyling& styling);
    void carryActiveHyperlinkPastFlush(QString& line, const TLineFormat& format);
    void maskSpoilerText(const int linkId, QString& line, const TLineFormat& format, const int column, const int length);
    void maskSpoilerText(const int linkId, QString& line, const std::vector<TChar>& format, const int column, const int length);
    void forgetSpoilerTextOnTheLines(const QSet<int>& linkIds);
    void resetColors();
    bool commitLine(char ch, size_t& localBufferPosition, bool isFromServer = false, bool forcedLineBreak = false);
    void commitLineData(QString line, TLineFormat chars, char ch, quint32 markdownBlockId = 0);
    bool markdownApplies() const;
    bool markdownLineUnderWay() const;
    void retireMarkdownRows(int from, int to);
    void endOpenMarkdownMessage();
    void editMarkdownRanges(TMarkdownBlock& block, int cutFrom, int cutTo, int delta);
    void applyMarkdownLinkLooks(QString& text, const std::vector<TChar>& format, int id, int column, int length, const Mudlet::HyperlinkStyling& styling, bool onOneLine);
    void applyWaitingLinkLooks(QString& text, const TLineFormat& chars);
    int markdownHandOnDelta(int head, int next) const;
    void decodeMarkdownOSC(QStringView sequence);
    int setMarkdownTask(quint32 message, int number, bool done);
    bool commitMarkdownLine(QString& line, TLineFormat& chars, char ch);
    void commitMarkdownLines(QList<TMarkdownLine>&& lines);
    int addMarkdownLink(const TMarkdownLink& link, Mudlet::HyperlinkStyling& styling);
    int markdownRowOffset(int head, int row) const;
    void rebaseMarkdownBlock(quint32 id, int delta);
    void markdownLineEdited(int y, int x, int removed, int inserted);
    void linkMarkdownLine(TMarkdownLine& line);
    qint64 lineArrivalTime();
    bool dropSpaceAtWrap(QChar);
    bool endsAtServerWrapColumn() const;
    bool looksLikeWrappedProse(const QString& line) const;
    static bool segmentEndsSettledSentence(const QString& line);
    static bool startsWithListMarker(const QString& line);
    bool pendingLineHadRoomForNextWord() const;
    bool continuationRepeatsSegmentOpening() const;
    void joinPendingServerWrapOntoCurrent();
    void processMxpWatchdogCallback();
    void watchMxpTag(bool tagWrittenOut);
    void stopTagWatchdog();
    TChar::AttributeFlags computeCurrentAttributeFlags() const;

    // Helper function for parsing URI query parameters in OSC 8 hyperlinks
    bool parseUriQueryParameters(const QString& uri, Mudlet::HyperlinkStyling& styling, QMap<QString, QString>& parameters);
    // Helper function for parsing JSON format hyperlink configuration
    bool parseJsonHyperlinkConfig(const QString& jsonString, QMap<QString, QString>& parameters, Mudlet::HyperlinkStyling& styling, QString* errorDetails = nullptr);
    // Helper function for expanding shorthands in JSON object (recursive)
    QJsonObject expandJsonShorthands(const QJsonObject& obj);
    // Helper function for directly parsing JSON style object to HyperlinkStyling
    void parseJsonStyleToHyperlinkStyling(const QJsonObject& styleObj, Mudlet::HyperlinkStyling& styling);
    // Helper function for parsing JSON state style to StateStyle
    void parseJsonStateStyle(const QJsonObject& stateObj, Mudlet::HyperlinkStyling::StateStyle& stateStyle);
    // Helper function for parsing JSON selection config to SelectionSettings
    void parseJsonSelectionConfig(const QJsonObject& selectionObj, Mudlet::HyperlinkStyling::SelectionSettings& settings);
    // Helper function for JSON menu array conversion
    QStringList jsonMenuArrayToList(const QJsonArray& menuArray);
    // Helper function for parsing visibility JSON object into VisibilitySettings
    bool parseVisibilityFromJson(const QJsonObject& visibilityObj, Mudlet::HyperlinkStyling::VisibilitySettings& settings);
    // Helper function for appending query parameters to URIs (handles existing params)
    QString appendQueryParameters(const QString& uri, const QMap<QString, QString>& parameters);
    // Helper function for parsing visibility settings from JSON string
    bool parseVisibilitySettings(const QString& jsonString, Mudlet::HyperlinkStyling::VisibilitySettings& settings, QString* errorDetails = nullptr);
    // Helper function for parsing color values (hex, named, rgb)
    QColor parseColorValue(const QString& value);

    // The model this buffer is the text of. The hyperlink managers, the
    // current format and the console background are read off it, and whatever
    // a view should hear about goes out through its notifier, so none of it
    // needs a view. Unset on a scratch buffer, such as a copy or a cut, and
    // never copied: a copy is nobody's model's buffer.
    TConsoleModel* mpModel = nullptr;

    // First stage in decoding SGR/OCS sequences - set true when we see the
    // ASCII ESC character:
    bool mGotESC = false;
    // Set between the ESC '(', ')', '*' or '+' of an ISO 2022 character set
    // designation and the byte that names the set:
    bool mGotEscCharset = false;
    // Second stage in decoding SGR sequences - set true when we see the ASCII
    // ESC character followed by the '[' one:
    bool mGotCSI = false;
    // Second stage in decoding OSC sequences - set true when we see the ASCII
    // ESC character followed by the ']' one:
    bool mGotOSC = false;
    // Set alongside mGotOSC when the payload must be consumed up to the
    // terminator but not decoded: the other ANSI string sequences (DCS, SOS,
    // PM and APC, i.e. ESC followed by 'P', 'X', '^' or '_' respectively), and
    // an OSC that grew past MAX_OSC_SEQUENCE_LENGTH so that only part of its
    // payload is still to hand:
    bool mGotString = false;
    // Keeps warnAboutDiscardedStringSequence() to one report per connection:
    bool mWarnedAboutStringSequence = false;
    bool mIsDefaultColor = true;


    QColor mBlack;
    QColor mLightBlack;
    QColor mRed;
    QColor mLightRed;
    QColor mLightGreen;
    QColor mGreen;
    QColor mLightBlue;
    QColor mBlue;
    QColor mLightYellow;
    QColor mYellow;
    QColor mLightCyan;
    QColor mCyan;
    QColor mLightMagenta;
    QColor mMagenta;
    QColor mLightWhite;
    QColor mWhite;
    // These three replace three sets of three integers that were used to hold
    // colour components during the parsing of SGR sequences, they were called:
    // fgColor{R|G|B}, fgColorLight{R|G|B} and bgColor{R|G|B} apart from
    // anything else, the first and last sets had the same names as arguments
    // to several of the methods which meant the latter shadowed and masked
    // them off!
    QColor mForeGroundColor;
    QColor mForeGroundColorLight;
    QColor mBackGroundColor;
    // Which ANSI colour (0 to 15) each of those is, so OSC P and OSC R can
    // re-read it from the redefined palette; otherwise one of these:
    static constexpr qint8 csmHostColorIndex = -1;
    static constexpr qint8 csmDirectColorIndex = -2;
    qint8 mForeGroundAnsiIndex = csmHostColorIndex;
    qint8 mBackGroundAnsiIndex = csmHostColorIndex;

    QPointer<Host> mpHost;
    // Made on the first OSC 67 the main console's buffer reads
    std::unique_ptr<TMarkdown> mpMarkdown;
    // What each OSC 8 or Markdown link was sent as, for the Markdown tag of the line it is on
    QHash<int, QString> mHyperlinkUris;
    // The open OSC 8 link reached a Markdown line, so it carries on until its own sequence ends it
    bool mHyperlinkEnteredMarkdown = false;
    // An OSC 8 link's spoiler or visibility on a Markdown line, applied once the line is rendered, and whether the link
    // began on that line
    QHash<int, std::pair<Mudlet::HyperlinkStyling, bool>> mMarkdownLinkLooks;
    // For each link on the Markdown lines commitMarkdownLines() has yet to commit, how many of those lines carry it
    QHash<int, int> mMarkdownLinksToCommit;
    // Links whose visibility was registered for the line being committed, their length, and whether they start hidden
    struct PlacedLink
    {
        int id = 0;
        int length = 0;
        bool concealed = false;
        int column = 0;
        QString text;
        bool hiddenEarly = false;
    };
    void showMarkdownLinkText(int head, const PlacedLink& link);
    void hideLinksKeptWhole(QString& text, QList<PlacedLink>& links);
    void placeMarkdownLinks(const QList<PlacedLink>& links);
    QList<PlacedLink> mMarkdownLinksToPlace;
    // What translateToPlainText() is reading came from the game
    bool mParsingServerText = false;

    // --- Custom In-Band Escape State Machine ---
    // Holds state for structural/metadata tags (e.g., ESC<10chan_salesESC|...ESC>10 or ESC<50...ESC>50)
    // that are stripped from the main console and forwarded to Lua via sysCustomEscapeReceived.
    static constexpr size_t scmMaxCustomHeaderBytes = 256;
    static constexpr size_t scmMaxCustomBodyBytes = 65536;
    static constexpr qsizetype scmMaxCustomNestingDepth = 16;

    struct CustomEscapeFrame
    {
        std::string code;    // Two-character tag code (e.g., "10", "50", "62")
        std::string arg;     // Header argument before argSep (e.g., "chan_sales")
        std::string body;    // Enclosed payload text (with nested #RRGGBB tags if inside a channel frame)
        bool hasArg = false; // True if argSep was encountered in the opening header
    };

    // Snapshot of TBuffer's active text rendering properties so nested visual tags
    // (e.g., ESC<20FFFFFFESC|outer ESC<20FF0000ESC|innerESC>20 outerESC>20) restore cleanly.
    struct CustomStyleState
    {
        QColor fgColor;
        QColor bgColor;
        bool hasFg = false;
        bool hasBg = false;
        bool bold = false;
        bool italics = false;
        bool underline = false;
        bool blink = false;
    };

    bool processCustomEscapeStream(std::string& incoming);
    bool isInlineVisualTag(std::string_view code) const;
    bool isCustomInlineCode(std::string_view code) const;
    QString decodeCustomBytes(std::string_view raw) const;
    void applyCustomVisualOpen(std::string_view code, std::string_view arg, std::string& visibleOut);
    void applyCustomVisualClose(std::string_view code, std::string& visibleOut);
    void emitCustomEscapeEvent(const CustomEscapeFrame& frame);


    // Carries incomplete delimiter bytes across fragmented TCP packets.
    std::string mCustomEscapeCarry;

    // Stack of active structural/metadata tags (supports nested channel/data frames).
    QList<CustomEscapeFrame> mCustomEscapeStack;

    // Stack of active foreground/background colors and text attributes for inline visual tags.
    QList<CustomStyleState> mCustomStyleStack;
    CustomVisualCodes mCustomVisualCodes;

    // Sub-state flags while parsing opening/closing tag headers.
    bool mReadingCustomOpenHeader = false;
    bool mStrippingCustomCsi = false;
    bool mReadingCustomCloseHeader = false;
    bool mNextChunkEndsWithPromptMarker = false;
    bool mCustomTrackedInitialized = false;
    QColor mCustomTrackedFg;
    QColor mCustomTrackedBg;
    bool mCustomTrackedBold = false;
    bool mCustomTrackedItalics = false;
    bool mCustomTrackedUnderline = false;
    bool mCustomTrackedBlink = false;
    std::string mCustomHeaderBuffer;

    //*********end of ai snippet

    bool mBold = false;
    // By SGR 1 alone: mBold is also how 256-colour indexes 8 to 15 ask for their bright colour
    bool mBoldAsked = false;
    bool mItalics = false;
    bool mOverline = false;
    bool mReverse = false;
    bool mStrikeOut = false;
    bool mUnderline = false;
    bool mUnderlineWavy = false;
    bool mUnderlineDotted = false;
    bool mUnderlineDashed = false;
    // If BOTH of these ever get set than only mFastBlink is to be considered
    // set - when setting one ensure the other is reset:
    bool mBlink = false;
    bool mFastBlink = false;
    bool mConcealed = false;
    quint8 mAltFont = 0;

    QString mMudLine;
    TLineFormat mMudBuffer;
    bool mSilenceIncomingLines = false;
    TLineFormat mPreTriggerPassLine;
    // Parked between lines so the trigger-pass snapshot reuses its allocation:
    TLineFormat mSpareTriggerPassLine;
    int mPreTriggerPassLineNumber = -1;
    // The last of the lines a wrap split the pass line into, or the pass line itself
    int mTriggerPassLineLastSegment = -1;
    // Where the rest of a split pass line starts once its first part is deleted, which the console still shows
    int mTriggerPassLineTailFrom = -1;
    static int triggerPassSpanFirst(int passLine, int tailFrom) { return passLine >= 0 ? passLine : tailFrom; }
    // The index the current trigger pass was handed, which mPreTriggerPassLineNumber moves on from
    int mTriggerPassLineAsCommitted = -1;
    QString mDetachedTriggerPassLineText;
    struct TriggerPassLineEdit
    {
        int x = 0;
        int removed = 0;
        int inserted = 0;
    };
    // In the order made, each in the columns the line had at the time
    std::vector<TriggerPassLineEdit> mTriggerPassLineEdits;
    static void appendTriggerPassLineEdit(std::vector<TriggerPassLineEdit>& edits, int x, int removed, int inserted);
    struct EnclosingTriggerPass
    {
        int lineNumber = -1;
        QString detachedText;
        std::vector<TriggerPassLineEdit> edits;
        int lastSegment = -1;
        int tailFrom = -1;
    };
    // The passes a trigger calling feedTriggers() has paused. A member, not saved in
    // commitLineData()'s frame, as their lines move with deleted, rewrapped and
    // trimmed lines just as the current one does
    QList<EnclosingTriggerPass> mEnclosingTriggerPasses;
    // Meaningful only inside a trigger pass: false until something overwrites
    // the committed line, while the game's colors are still readable from it:
    bool mPreTriggerPassSnapshotTaken = true;
    // A line fed from inside the pass filled the pass's line, which it had left empty, so lineShown
    // sends the fed line and not the pass's as well
    bool mTriggerPassLineTaken = false;
    enum class PassLineUniformity { Unknown, Uniform, Mixed };
    // Worked out on demand, so a profile with no color triggers never pays for it:
    PassLineUniformity mPreTriggerPassLineUniformity = PassLineUniformity::Unknown;
    // A line that ended at the game's own wrap column (Host::mUndoServerWrap)
    // is held here instead of being committed, so its continuation can be
    // joined back on and triggers run once over the whole logical line:
    QString mServerWrapPendingLine;
    TLineFormat mServerWrapPendingBuffer;
    // Length of the last game line joined into the above. Once a paragraph
    // has been joined even once the held text is longer than the wrap column,
    // so the column the game actually broke at is only recoverable from this:
    qsizetype mServerWrapPendingSegmentLength = 0;
    // Opening of that same game line, kept so that a continuation repeating it
    // can be told from one that carries on where it left off:
    QString mServerWrapPendingSegmentStart;
    // Used to hold the unprocessed bytes that could be left at the end of a
    // packet if we detect that there should be more - will be prepended to the
    // next chunk of data from the Game Server. A local feed arrives whole, so
    // it never carries any over (endLocalFeedSequences()):
    std::string mIncompleteSequenceBytes;
    // The lead byte of a double-byte character that the game restyled before
    // sending its trail byte, with the rendition that paints its left half;
    // 0 when there is none, as no encoding uses that as a lead byte:
    char mPendingLead = 0;
    TChar mPendingLeadFormat;

    // The Game Server stream's parser sequence state (the mGot... latches,
    // mIncompleteSequenceBytes and the pending lead byte), parked here while
    // translateToPlainText() runs a locally generated feed, which starts clean
    // and ends whatever it left open, so that such text cannot consume or clear
    // a latch belonging to a sequence split across Game Server packets:
    bool mLocalGotESC = false;
    bool mLocalGotEscCharset = false;
    bool mLocalGotCSI = false;
    bool mLocalGotOSC = false;
    bool mLocalGotString = false;
    std::string mLocalIncompleteSequenceBytes;
    char mLocalPendingLead = 0;
    TChar mLocalPendingLeadFormat;
    // Set whilst a locally generated feed is being processed, so a nested feed
    // (e.g. an MXP <HR> inside locally fed text) does not swap the state again:
    bool mProcessingLocalFeed = false;
    int mPendingChunkLines = 0;
    quint64 mArrivalClockTicks = 0;
    qint64 mArrivalClockTime = 0;

    // keeps track of the previously logged buffer lines to ensure no log duplication
    // happens when you enter a command
    int lastLoggedFromLine = 0;
    int lastloggedToLine = 0;
    QString lastTextToLog;
    // appendLog() text written after lastTextToLog, so it keeps its place in arrival order
    QString mTextAppendedToLog;
    void logTextAppendedBehindPendingLine();
    // indices of lines being committed while their triggers run - a stack,
    // because a trigger calling feedTriggers() re-enters commitLine();
    // deleteLines() adjusts the entries so commitLine() can tell whether its
    // line survived trigger processing
    QList<int> mCommitLineIndices;

    QByteArray mEncoding;
    Decoder mDecoder = Decoder::Ascii;
    // Opening an ICU converter costs far more than decoding the one character
    // each processGBSequence() etc. call needs, so one is kept per encoding
    QStringDecoder mMultibyteDecoder;
    // Qt builds without ICU have no such converter, only a Qt5Compat codec
    QTextCodec* mLegacyMultibyteCodec = nullptr;
    // decodeMultibyteSequence() points its caller here, so each result lasts until the next call
    std::array<QChar, 8> mMultibyteDecoded;
    QString mMultibyteDecodedString;

    // OSC 8 hyperlink tracking
    QStringList mCurrentHyperlinkCommand;
    QStringList mCurrentHyperlinkHint;
    int mCurrentHyperlinkLinkId = 0;
    bool mHyperlinkActive = false;
    // The MXP link this OSC 8 hyperlink opened inside, which it overrides until it closes; 0 if none
    int mHyperlinkEnclosingMxpLinkId = 0;
    // Track hyperlink start position for visibility manager registration
    int mCurrentHyperlinkStartLine = 0;
    int mCurrentHyperlinkStartColumn = 0;
    // mCurrentHyperlinkStartColumn counts from the segment after held wrap text
    // rather than from the start of the line the two will be joined into
    bool mCurrentHyperlinkStartsAfterHeldText = false;
    // A spoiler that began in text held back for joining and closed before that
    // was resolved. Masking the held text then would change how it is joined, so
    // it is masked once it is: from the column it began at in the held text,
    // through this many characters of the text after it
    int mHeldSpoilerLinkId = 0;
    int mHeldSpoilerStartColumn = 0;
    int mHeldSpoilerContinuationLength = 0;
    // A link begun in held text that clear() ended rather than the game: should the held text turn
    // out to be a whole line, the link ends with it, as it would have had it still been open
    int mHeldLinkEndedByClear = 0;
    // Links with visibility settings closed while text is held back for joining. Where their text
    // ends up is known only once that is resolved - joined, or committed as a line of its own - so
    // each is registered then: from startColumn in the text it began in, through continuationLength
    // characters of the text after the held text.
    struct HeldVisibility
    {
        int linkId = 0;
        int startColumn = 0;
        int continuationLength = 0;
        bool startsAfterHeldText = false;
        Mudlet::HyperlinkStyling styling;
    };
    QList<HeldVisibility> mHeldVisibilities;
    QString mCurrentHyperlinkText;

    enum class WatchdogPhase { Phase1_Snapshot, Phase2_Unfreeze, None };
    static constexpr int MAX_TAG_TIMEOUT_MS = 1300;
    WatchdogPhase mWatchdogPhase = WatchdogPhase::None;
    std::unique_ptr<QTimer> mTagWatchdog;
    std::string mWatchdogTagSnapshot;

    // Enhanced OSC 8 hyperlink styling and menu support
    Mudlet::HyperlinkStyling mCurrentHyperlinkStyling;
    QStringList mCurrentHyperlinkMenu; // Label, command, label, command...

    // Link state tracking for interactive pseudo-classes
    QMap<int, Mudlet::HyperlinkStyling::LinkState> mLinkStates; // Track current state per linkIndex
    QMap<int, bool> mVisitedLinks;
    QMap<int, bool> mLinkSelectionState;
    QMap<int, QColor> mLinkOriginalBackgrounds;
    // The colors and flags a link's style puts on its characters
    struct LinkDrawing
    {
        QRgb foreground = 0;
        QRgb background = 0;
        bool hasForeground = false;
        bool hasBackground = false;
        TChar::AttributeFlags setFlags = TChar::None;
        TChar::AttributeFlags clearedFlags = TChar::None;

        bool operator==(const LinkDrawing&) const = default;
    };
    struct LinkLook
    {
        // Each of the link's characters in buffer order as printed, and as scripts changed it since: saveLinkLooks()
        // saves them as a line is committed, updateLinkCharacters() any it finds unsaved
        QList<TChar> printed;
        // What was last drawn over them, so a redraw takes back that and no more
        LinkDrawing drawing;
    };
    QMap<int, LinkLook> mLinkLooks;
    LinkDrawing drawingFor(int linkIndex, Mudlet::HyperlinkStyling::LinkState state) const;
    static LinkDrawing drawingOf(const Mudlet::HyperlinkStyling& styling);
    // The base and :any-link styles, which every state shares, drawn as the link's text prints
    LinkDrawing printDrawing(int linkIndex) const;
    int mPrintDrawingLinkId = 0;
    LinkDrawing mPrintDrawing;
    Mudlet::HyperlinkStyling getEffectiveHyperlinkStyling(int linkIndex, Mudlet::HyperlinkStyling::LinkState state) const;
    static void applyDrawing(TChar& character, const LinkDrawing& drawing);
    // The character with the drawing taken off: as printed, with whatever a script changed since
    static TChar undrawn(const TChar& character, const TChar& printed, const LinkDrawing& drawing);
    // The state a link returns to once the pointer, a pressed button and the caret have left it
    Mudlet::HyperlinkStyling::LinkState restingState(int linkIndex) const;
    void saveLinkLooks(int fromLine, int toLine);
    void drawLinkCharacters(int linkIndex, const LinkDrawing& drawing, int fromLine);
    void forgetLooksOfRemovedCharacters(int y, int from, int to);
    // What copyInto() works out once for each link it copies
    struct LinkCopy
    {
        // How many of the link's characters with a saved look are left from the copy's point to the end of the buffer
        qsizetype fromHere = 0;
        LinkDrawing resting;
    };
    // The link's character as it shows once the pointer, a pressed button and the caret have left it
    TChar restingCharacter(const TChar& character, int line, int column, QHash<int, LinkCopy>& links) const;
    QMap<int, QString> mLinkOriginalText;
    int mCurrentHoveredLinkIndex = 0; // Which link is currently hovered (0 = none)
    int mCurrentActiveLinkIndex = 0;  // Which link is currently being clicked (0 = none)
    int mCurrentFocusedLinkIndex = 0; // Which link has keyboard focus (0 = none)
    int mLastClickedLinkIndex = 0;    // Last clicked link - suppresses hover until mouse leaves

    // The lines that may hold a TChar::Found mark, so clearing them does not walk the
    // whole buffer; a conservative range, kept in step as lines are removed and rewrapped
    int mFirstFoundLine = -1;
    int mLastFoundLine = -1;

    // Flag to skip trigger processing during documentation injection
    bool mSkipTriggerProcessing = false;

    // Server wrap undoing: a line no shorter than this many characters below
    // the configured wrap column is a candidate wrapped segment (the game
    // breaks at the last space, so segments fall a partial word short);
    // whether it really was one is settled once the continuation arrives,
    // see csmServerWrapFitTolerance:
    static constexpr int csmServerWrapSlack = 15;
    // How many columns clear of the wrap column the continuation's first word
    // would have had to end before its fitting proves the game ended the line
    // itself. Text laid out by hand does not sit exactly on the column, so a
    // few columns to spare mean nothing: in captures of MorgenGrauen and
    // Discworld no genuine wrap left more than 7 free. Held lines start no
    // more than csmServerWrapSlack short of the column, so this can only ever
    // reject a continuation opening with a word of csmServerWrapSlack less
    // this many characters or fewer:
    static constexpr int csmServerWrapFitTolerance = 8;
    // How much of a held game line's opening is kept for comparing a
    // continuation against. Only the first csmServerWrapRepeatedWords shared
    // words and the spaces after them have to fall inside it, and this leaves
    // room for that even where a long name is one of them:
    static constexpr qsizetype csmServerWrapSegmentStartChars = 48;
    // How many opening words a continuation has to share with the held segment
    // before it is a message the game re-prefixed rather than a wrap. One is
    // far too common in prose to mean anything:
    static constexpr int csmServerWrapRepeatedWords = 2;
    // Stop joining once a logical line has grown this long - a runaway guard:
    static constexpr qsizetype csmServerWrapMaxJoinedLength = 10000;
    // A longer number opening a line is likelier a year or a price ending a
    // wrapped sentence than a list number; only "[...]" is trusted past it:
    static constexpr qsizetype csmMaxListNumberDigits = 3;
    // Past this a per-line accumulator's allocation is released, or one very long line (a help file dump,
    // a pasted log) would park its capacity all session, and a TChar is far bigger than a QChar:
    static constexpr size_t csmMaxRetainedLineCapacity = 8192;

    std::unique_ptr<TIngestPipeline> mpIngestPipeline;
    // The outermost game unit's job while this buffer parses it; nested feeds leave it alone
    TIngestJob* mpActiveSpeculation = nullptr;
    // Set only in the ingest worker's buffer, for the unit it is parsing ahead
    TIngestJob* mpSpeculationSink = nullptr;
    // Worker's buffer only: Host is main-thread state, so everything parseChunk() reaches reads it through this snapshot
    const ParseConfig* mpParseConfig = nullptr;
    // MUDLET_INGEST_THREAD=verify: the worker's line that main is parsing again, compared at its commit
    const TSpeculatedLine* mpVerifiedLine = nullptr;
    size_t mSpeculatedLineStart = 0;
    bool mSpeculationStopped = false;
    // Moves whenever mBlack..mLightWhite change, so a line parsed ahead with older colours is not used
    quint64 mColourGeneration = 0;

    // Timestamp to prevent duplicate OSC 8 documentation injection
    qint64 mLastOSC8DocsInjectionTime = 0;
    // The chores done in each showing of the Markdown demo, a bit for each, as the game that sent them would keep.
    // Each showing names its messages afresh, by its place here: an id means the most recent message to use it
    QList<quint8> mMarkdownDemoChores;

    // Track links that need selection styling applied after buffer commit
    QSet<int> mPendingSelectionStyling;
    // The first line committed while such a link was open or pending, so applying
    // its styling need not walk the whole scrollback; -1 when there is none
    int mSelectionStylingFromLine = -1;
    bool selectionLinkOpen() const { return mHyperlinkActive && mCurrentHyperlinkStyling.selection.hasSelectionSettings; }

public:
    // Methods for link state management (used by TTextEdit event handlers)
    void setLinkState(int linkIndex, Mudlet::HyperlinkStyling::LinkState state);
    Mudlet::HyperlinkStyling::LinkState getLinkState(int linkIndex) const;
    Mudlet::HyperlinkStyling getEffectiveHyperlinkStyling(int linkIndex) const;
    void setHoveredLink(int linkIndex);
    void setActiveLink(int linkIndex);
    void setFocusedLink(int linkIndex);
    // Whether the link has the caret on it, so its focus style or Mudlet's focus cue shows
    bool showsFocus(int linkIndex) const;
    void markLinkAsVisited(int linkIndex);
    bool isLinkVisited(int linkIndex) const;
    void setLinkSelected(int linkIndex, bool selected);
    bool isLinkSelected(int linkIndex) const;
    void revealSpoilerLink(int linkIndex);
    bool isSpoilerUnrevealed(int linkIndex) const { return mLinkOriginalText.contains(linkIndex); }
    // Whether a line still carries the link, concealed or not: the store keeps a removed line's links until a sweep
    bool linkHeld(int linkIndex) const;
    void clearGroupSelection(const QString& group, const QString& exceptValue);
    void applyPendingSelectionStyling();
    void updateLinkCharacters(int linkIndex, int fromLine = 0);
    // The bold and italic any of the link's states draws its text with, which can widen it
    TChar::AttributeFlags linkFontFlags(int linkIndex) const;
    int getHoveredLink() const { return mCurrentHoveredLinkIndex; }
    int getActiveLink() const { return mCurrentActiveLinkIndex; }
    int getFocusedLink() const { return mCurrentFocusedLinkIndex; }
    int getLinkIndexAt(int line, int column) const; // Get link index at specific position

    // A local: link with a menu opens it when activated, rather than running its first item
    bool linkOpensItsMenu(int linkIndex) const;
    // A local: link with nothing for a click to do: not a Tab stop, and read when the caret reaches it
    bool linkIsNote(int linkIndex) const;
    // Accessibility: find next/previous link from a given position for Tab navigation
    // Returns true if found, and sets outLine/outColumn to the start of the link
    // If wrapped is non-null, it is set to true when the search wrapped around the buffer
    bool findNextLink(int fromLine, int fromColumn, int& outLine, int& outColumn, bool* wrapped = nullptr) const;
    bool findPreviousLink(int fromLine, int fromColumn, int& outLine, int& outColumn, bool* wrapped = nullptr) const;
    // Get the tooltip text for a link (from hints or styling)
    QString getLinkTooltip(int linkIndex) const;
    void clearLinkIndices(int lineNumber, int startColumn, int count);                  // Clear link indices in a range
    void restoreLinkIndices(int lineNumber, int startColumn, int count, int linkIndex); // Restore link indices in a range

private:
    void noteLinkChanged(int linkIndex);
};

#ifndef QT_NO_DEBUG_STREAM
// Dumper for the TChar::AttributeFlags - so that qDebug gives a detailed broken
// down results when presented with the value rather than just a hex value.
// Note "inline" is REQUIRED:
inline QDebug& operator<<(QDebug& debug, const TChar::AttributeFlags& attributes)
{
    const QDebugStateSaver saver(debug);
    QString result = QLatin1String("TChar::AttributeFlags(");
    QStringList presentAttributes;
    if (attributes & TChar::Bold) {
        presentAttributes << QLatin1String("Bold (0x01)");
    }
    if (attributes & TChar::Italic) {
        presentAttributes << QLatin1String("Italic (0x02)");
    }
    if (attributes & TChar::Underline) {
        presentAttributes << QLatin1String("Underline (0x04)");
    }
    if (attributes & TChar::Overline) {
        presentAttributes << QLatin1String("Overline (0x08)");
    }
    if (attributes & TChar::StrikeOut) {
        presentAttributes << QLatin1String("StrikeOut (0x10)");
    }
    if (attributes & TChar::Reverse) {
        presentAttributes << QLatin1String("Reverse (0x20)");
    }
    if (attributes & TChar::Blink) {
        presentAttributes << QLatin1String("Blink (0x40)");
    }
    if (attributes & TChar::FastBlink) {
        presentAttributes << QLatin1String("FastBlink (0x80)");
    }
    if (attributes & TChar::AltFont1) {
        presentAttributes << QLatin1String("AltFont1 (0x100)");
    }
    if (attributes & TChar::AltFont2) {
        presentAttributes << QLatin1String("AltFont2 (0x200)");
    }
    if (attributes & TChar::AltFont3) {
        presentAttributes << QLatin1String("AltFont3 (0x400)");
    }
    if (attributes & TChar::AltFont4) {
        presentAttributes << QLatin1String("AltFont4 (0x800)");
    }
    if (attributes & TChar::AltFont5) {
        presentAttributes << QLatin1String("AltFont5 (0x1000)");
    }
    if (attributes & TChar::AltFont6) {
        presentAttributes << QLatin1String("AltFont6 (0x2000)");
    }
    if (attributes & TChar::AltFont7) {
        presentAttributes << QLatin1String("AltFont7 (0x4000)");
    }
    if (attributes & TChar::AltFont8) {
        presentAttributes << QLatin1String("AltFont8 (0x8000)");
    }
    if (attributes & TChar::AltFont9) {
        presentAttributes << QLatin1String("AltFont9 (0x10000)");
    }
    if (attributes & TChar::Concealed) {
        presentAttributes << QLatin1String("Concealed (0x20000)");
    }
    if (attributes & TChar::Found) {
        presentAttributes << QLatin1String("Found (0x100000)");
    }
    if (attributes & TChar::Echo) {
        presentAttributes << QLatin1String("Echo (0x200000)");
    }
    if (attributes & TChar::UnderlineWavy) {
        presentAttributes << QLatin1String("UnderlineWavy (0x400000)");
    }
    if (attributes & TChar::UnderlineDotted) {
        presentAttributes << QLatin1String("UnderlineDotted (0x800000)");
    }
    if (attributes & TChar::UnderlineDashed) {
        presentAttributes << QLatin1String("UnderlineDashed (0x1000000)");
    }
    if (attributes & TChar::Selected) {
        presentAttributes << QLatin1String("Selected (0x2000000)");
    }
    if (attributes & TChar::BoldAsked) {
        presentAttributes << QLatin1String("BoldAsked (0x4000000)");
    }
    if (attributes & TChar::Silenced) {
        presentAttributes << QLatin1String("Silenced (0x8000000)");
    }
    if (presentAttributes.isEmpty()) {
        result.append(QLatin1String("None (0x0))"));
    } else {
        result.append(presentAttributes.join(QLatin1String(", ")).append(QLatin1String(")")));
    }
    debug.nospace().noquote() << result;
    return debug;
}
#endif // QT_NO_DEBUG_STREAM

#endif // MUDLET_TBUFFER_H
