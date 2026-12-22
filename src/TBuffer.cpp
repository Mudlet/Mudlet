/***************************************************************************
 *   Copyright (C) 2008-2013 by Heiko Koehn - KoehnHeiko@googlemail.com    *
 *   Copyright (C) 2014 by Ahmed Charles - acharles@outlook.com            *
 *   Copyright (C) 2014-2018, 2020, 2022-2024, 2026 by Stephen Lyons       *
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


#include "TBuffer.h"

#include "Host.h"
#include "GmcpLinkUri.h"
#include "LuaLiteral.h"
#include "MailtoUri.h"
#include "MudletApp.h"
#include "TAppFrontend.h"
#include "TConsoleModel.h"
#include "TEvent.h"
#include "THyperlinkCompactManager.h"
#include "THyperlinkVisibilityManager.h"
#include "THyperlinkSelectionManager.h"
#include "TIngestPipeline.h"
#include "TMarkdown.h"
#include "TPrintSink.h"
#include "TStringUtils.h"
#include "UntrustedText.h"
#include "TTextProperties.h"
#include "TelnetUri.h"
#include "widechar_width.h"
#include "TEncodingHelper.h"
#include "SentryWrapper.h"

#include <QDateTime>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QRegularExpression>
#include <QTextBoundaryFinder>
#include <QTextCodec>
#include <QTime>
#include <QTimer>
#include <QUrlQuery>

#include <QScopeGuard>

#if defined(Q_PROCESSOR_X86_64) && (defined(Q_CC_GNU) || defined(Q_CC_CLANG))
#include <x86intrin.h>
#define MUDLET_REUSE_ARRIVAL_CLOCK
#endif

#include <algorithm>
#include <cstring>
#include <span>
#include <string_view>
#include <iterator>
#include <limits>
#include <optional>
#include <tuple>
#include <utility>
#include <chrono>

// for system physical memory info
#if defined(Q_OS_WINDOWS)
#include <Windows.h>
#elif defined(Q_OS_MACOS)
#include <sys/sysctl.h>
#include <sys/types.h>
#include <unistd.h>
#elif defined(Q_OS_DARWIN)
#include <os/proc.h>
#elif defined(Q_OS_HURD)
#include <errno.h>
#include <unistd.h>
#elif defined(Q_OS_OPENBSD)
// OpenBSD doesn't have a sysinfo.h
#include <sys/sysctl.h>
#include <unistd.h>
#elif defined(Q_OS_WASM)
#include <emscripten/heap.h>
#elif defined(Q_OS_UNIX)
// Including both GNU/Linux and FreeBSD
#include <sys/sysinfo.h>
#include <sys/types.h>
#include <unistd.h>
#else
// Any other OS?
#endif

using namespace std::chrono_literals;

namespace {

// credit to https://github.com/DigitalInBlue/Celero/blob/master/src/Memory.cpp
int64_t physicalMemoryTotal()
{
#if defined(Q_OS_WINDOWS)
    MEMORYSTATUSEX memInfo;
    memInfo.dwLength = sizeof(MEMORYSTATUSEX);
    GlobalMemoryStatusEx(&memInfo);
    return static_cast<int64_t>(memInfo.ullTotalPhys);
#elif defined(Q_OS_HURD)
    // GNU/Hurd does not have a sysinfo struct  yet:
    errno = 0;
    int64_t pageSize = sysconf(_SC_PAGESIZE);
    if (pageSize < 0) {
        if (errno) {
            qDebug().nospace().noquote() << "physicalMemoryTotal() WARNING - error returned from sysconf(_SC_PAGESIZE); errno: " << errno;
        } else {
            qDebug().nospace().noquote() << "physicalMemoryTotal() WARNING - indeterminent limit returned from sysconf(_SC_PAGESIZE).";
        }
        return -1;
    }
    int64_t pageCount = sysconf(_SC_PHYS_PAGES);
    if (pageCount < 0) {
        if (errno) {
            qDebug().nospace().noquote() << "physicalMemoryTotal() WARNING - error returned from sysconf(_SC_PHYS_PAGES); errno: " << errno;
        } else {
            qDebug().nospace().noquote() << "physicalMemoryTotal() WARNING - indeterminent limit returned from sysconf(_SC_PHYS_PAGES).";
        }
        return -1;
    }
    return pageSize * pageCount;
#elif defined(Q_OS_MACOS)
    int mib[2];
    mib[0] = CTL_HW;
    mib[1] = HW_MEMSIZE;

    int64_t memInfo{0};
    auto len = sizeof(memInfo);

    if (!sysctl(mib, 2, &memInfo, &len, nullptr, 0)) {
        return memInfo;
    }

    return -1;
#elif defined(Q_OS_DARWIN)
    // iOS has no swap and stops an app at a limit of its own, well short of the device's memory, so all
    // there is room for is what is left under that limit
    if (const size_t available = os_proc_available_memory(); available > 0) {
        return static_cast<int64_t>(available);
    }
    qWarning().nospace().noquote() << "physicalMemoryTotal() WARNING - os_proc_available_memory() did not say how much memory is left for Mudlet.";
    return -1;
#elif defined(Q_OS_OPENBSD)
    // Very similar to MacOS but uses a different second level name
    int mib[2];
    mib[0] = CTL_HW;
    mib[1] = HW_PHYSMEM64; // Or do we really want HW_USERMEM64?

    int64_t memInfo{0};
    auto len = sizeof(memInfo);

    if (!sysctl(mib, 2, &memInfo, &len, nullptr, 0)) {
        return memInfo;
    }

    return -1;
#elif defined(Q_OS_WASM)
    // The most the page's heap may grow to, which is all the memory this build can ever have
    return static_cast<int64_t>(emscripten_get_heap_max());
#elif defined(Q_OS_UNIX)
    // Including both GNU/Linux and FreeBSD:
    // Prefer sysctl() over sysconf() except sysctl() HW_REALMEM and HW_PHYSMEM
    // return static_cast<int64_t>(sysconf(_SC_PHYS_PAGES)) * static_cast<int64_t>(sysconf(_SC_PAGE_SIZE));
    struct sysinfo memInfo;
    sysinfo(&memInfo);
    int64_t const total = memInfo.totalram;
    return total * static_cast<int64_t>(memInfo.mem_unit);
#else
    return -1;
#endif
}

// Writes "rgb(r,g,b)" without the allocations QString::number() and arg() make
void appendHtmlRgb(QString& s, const QRgb color)
{
    const auto appendChannel = [&s](const int value) {
        char digits[3];
        qsizetype count = 0;
        if (value >= 100) {
            digits[count++] = static_cast<char>('0' + value / 100);
        }
        if (value >= 10) {
            digits[count++] = static_cast<char>('0' + (value / 10) % 10);
        }
        digits[count++] = static_cast<char>('0' + value % 10);
        s.append(QLatin1StringView(digits, count));
    };
    s.append(QLatin1StringView("rgb("));
    appendChannel(qRed(color));
    s.append(QLatin1Char(','));
    appendChannel(qGreen(color));
    s.append(QLatin1Char(','));
    appendChannel(qBlue(color));
    s.append(QLatin1Char(')'));
}

void appendHtmlEscaped(QString& s, const QChar* text, const qsizetype length)
{
    qsizetype runStart = 0;
    for (qsizetype i = 0; i < length; ++i) {
        const char16_t c = text[i].unicode();
        if (c != u'<' && c != u'>' && c != u'&') {
            continue;
        }
        s.append(text + runStart, i - runStart);
        s.append(c == u'<' ? QLatin1StringView("&lt;") : c == u'>' ? QLatin1StringView("&gt;") : QLatin1StringView("&amp;"));
        runStart = i + 1;
    }
    s.append(text + runStart, length - runStart);
}

// A wrap or hanging indent held to half the width: each wrapped segment pads indent columns per
// (maxWidth - indent) of text, so one near the width exhausts memory. One at or past the width is dropped,
// as is a negative one (the insert() applying it takes an unsigned count). Clamped at use, not in the
// setters, as the wrap width can change after them.
int clampedWrapIndent(const int indentSize, const int maxWidth)
{
    return (indentSize > 0 && indentSize < maxWidth) ? std::min(indentSize, maxWidth / 2) : 0;
}

// Whether the line has no LineFeed and fits widthAvailable by a column count never below getWrapInfo()'s: a
// grapheme is as wide as its first code point (an unpaired surrogate may pair with the next QChar there) or
// one column wider for VS16, and no width is negative. Out of line, keeping fitsUnwrapped() cheap to inline.
Q_NEVER_INLINE bool codePointColumnsFit(const QString& lineText, const qsizetype widthAvailable, const QPointer<Host>& host)
{
    // getWrapInfo() reads the same setting, and has no host to read it from only when it does not wrap at all
    const bool wideAmbiguous = host ? host->wideAmbiguousEAsianGlyphs() : true;
    qsizetype columns = 0;
    const qsizetype total = lineText.size();
    const QChar* const units = lineText.constData();
    for (qsizetype i = 0; i < total; ++i) {
        const char16_t unit = units[i].unicode();
        if (unit >= 0x20 && unit < 0x7F) {
            ++columns;
        } else if (unit == QChar::LineFeed) {
            return false;
        } else if (QChar::isHighSurrogate(unit) && i + 1 < total && units[i + 1].isLowSurrogate()) {
            columns += graphemeInfo::getWidth(QChar::surrogateToUcs4(unit, units[i + 1].unicode()), wideAmbiguous);
            ++i;
        } else if (QChar::isSurrogate(unit)) {
            columns += graphemeInfo::maxWidth;
        } else if (unit == 0xFE0F) {
            // VS16 may draw a one-column symbol before it as a two-column emoji
            ++columns;
        } else {
            columns += graphemeInfo::getWidth(unit, wideAmbiguous);
        }
        if (columns > widthAvailable) {
            return false;
        }
    }
    return true;
}

// True only if getWrapInfo() would find no break, decided without its scan, the costliest part of appending
// a line. No grapheme is wider than graphemeInfo::maxWidth columns or shorter than one QChar, and printable
// ASCII (which excludes LineFeed and Tab) is one column per QChar.
bool fitsUnwrapped(const QString& lineText, const qsizetype widthAvailable, const QPointer<Host>& host)
{
    if (lineText.size() * graphemeInfo::maxWidth <= widthAvailable) {
        return !lineText.contains(QChar::LineFeed);
    }
    if (lineText.size() <= widthAvailable) {
        if (lineBreakInfo::printableAscii(lineText)) {
            return true;
        }
    } else if (widthAvailable < 0 || lineBreakInfo::printableAscii(QStringView(lineText).first(widthAvailable + 1))) {
        return false;
    }
    return codePointColumnsFit(lineText, widthAvailable, host);
}

// Asks for the cache line holding the allocator's bookkeeping for a heap block,
// which freeing it reads first and which (in glibc) sits just below the address
// the allocator handed out - itself ownHeaderBytes below the contents for a
// container that keeps a header of its own in the block. Integer arithmetic
// because the contents may be a static's (an empty QString), where stepping a
// pointer outside the object is undefined; a prefetch itself never faults
// whatever it is aimed at.
inline void prefetchAllocatorHeader(const void* contents, const quintptr ownHeaderBytes)
{
#if defined(__GNUC__) || defined(__clang__)
    constexpr quintptr allocatorHeaderBytes = 8;
    __builtin_prefetch(reinterpret_cast<const void*>(reinterpret_cast<quintptr>(contents) - ownHeaderBytes - allocatorHeaderBytes));
#else
    Q_UNUSED(contents)
    Q_UNUSED(ownHeaderBytes)
#endif
}

// How much of a string sequence (OSC, DCS, SOS, PM or APC) is held while
// waiting for its terminator - beyond this the bytes are discarded as they
// arrive rather than buffered, so a server that never terminates one cannot
// grow mIncompleteSequenceBytes without bound
constexpr size_t MAX_OSC_SEQUENCE_LENGTH = 4096;

// How much of a discarded string sequence to quote in the warning about it
constexpr size_t STRING_SEQUENCE_EXCERPT_LENGTH = 40;

// How much of a chunk the multi-byte decoders may see. cTelnet strips the game's carriage returns
// (readPipe()) and appends one as a flush marker when the game pauses mid-line (slot_timerPosting()).
// Decoding a sequence against it loses the character (in Big5 and GB also the next byte); held back,
// it acts as a chunk boundary and still commits the line it came to flush.
size_t decodableLength(const std::string& data, const size_t length, const bool isFromServer)
{
    if (isFromServer && length && data[length - 1] == CHAR_CARRIAGE_RETURN) {
        return length - 1;
    }
    return length;
}

// Decodes to one QChar of the same value in every encoding, so runs can be bulk-copied: every 7-bit byte
// but the line endings, EOT and ESC, which the loop acts on. Other C0 controls decode to themselves.
// Not DEL: EUC-KR renders it as the replacement character.
bool bulkCopyableTextByte(const char byte)
{
    return static_cast<unsigned char>(byte) < 0x7F && byte != CHAR_NEW_LINE && byte != CHAR_CARRIAGE_RETURN && byte != CHAR_END_OF_TRANSMISSION && byte != CHAR_ESC;
}

// True when all eight bytes are printable ASCII (space to '~'), every one of
// which bulkCopyableTextByte() accepts. Anything else - including the control
// characters that are copyable - answers false and is left to the byte-wise
// test. Both halves are the classic "does any byte of the word..." tests: a
// borrow or carry can only leave a byte that already tripped the test, so they
// never report a clean word as dirty or the reverse.
bool eightPrintableAsciiBytes(const char* bytes)
{
    quint64 word = 0;
    std::memcpy(&word, bytes, sizeof(word));
    constexpr quint64 ones = 0x0101010101010101ULL;
    constexpr quint64 highBits = 0x8080808080808080ULL;
    const quint64 belowSpace = (word - ones * 0x20) & ~word & highBits;
    const quint64 aboveTilde = ((word + ones) | word) & highBits;
    return !(belowSpace | aboveTilde);
}

// As eightPrintableAsciiBytes(), but also false when any byte could start an MXP tag or entity
bool eightPlainMxpTextBytes(const char* bytes)
{
    if (!eightPrintableAsciiBytes(bytes)) {
        return false;
    }
    quint64 word = 0;
    std::memcpy(&word, bytes, sizeof(word));
    constexpr quint64 ones = 0x0101010101010101ULL;
    constexpr quint64 highBits = 0x8080808080808080ULL;
    const quint64 tagStarts = word ^ (ones * '<');
    const quint64 entityStarts = word ^ (ones * '&');
    return !(((tagStarts - ones) & ~tagStarts & highBits) | ((entityStarts - ones) & ~entityStarts & highBits));
}

bool plainMxpTextByte(const char byte)
{
    return bulkCopyableTextByte(byte) && byte != '<' && byte != '&';
}

// The byte classes of a CSI sequence, ECMA-48 5.4: a parameter string is
// made of bytes 0x30 to 0x3F ("0123456789:;<=>?"), so '<', '=', '>' and '?'
// do not end it when they turn up after the first byte - games do emit them
// there and every other terminal consumes them - but in the FIRST position
// they mark the whole sequence as private/reserved. Intermediate bytes are
// 0x20 to 0x2F and the final byte is 0x40 to 0x7E.
constexpr bool csiParameterByte(const char byte)
{
    return (static_cast<unsigned char>(byte) & 0xF0) == 0x30;
}

constexpr bool csiPrivateIntroducerByte(const char byte)
{
    return static_cast<unsigned char>(byte) >= 0x3C && static_cast<unsigned char>(byte) <= 0x3F;
}

constexpr bool csiIntermediateByte(const char byte)
{
    return (static_cast<unsigned char>(byte) & 0xF0) == 0x20;
}

constexpr bool csiFinalByte(const char byte)
{
    return static_cast<unsigned char>(byte) >= 0x40 && static_cast<unsigned char>(byte) <= 0x7E;
}

// An SGR parameter is nearly always a short run of digits, which this reads
// directly; anything else - a private byte, a number too long for an int -
// is left to QStringView::toInt(), whose general parse costs more than the
// rest of the sequence's handling.
bool sgrDigits(const QStringView parameter, int& value)
{
    if (parameter.isEmpty() || parameter.size() > 9) {
        return false;
    }
    int result = 0;
    for (const QChar c : parameter) {
        const char16_t unicode = c.unicode();
        if (unicode < u'0' || unicode > u'9') {
            return false;
        }
        result = result * 10 + (unicode - u'0');
    }
    value = result;
    return true;
}

// Maximum length of the bytes ahead of a CSI sequence's final byte before
// aborting - a valid one is only a handful of bytes, so this only trips on a
// malformed or hostile sequence, such as one that never sends a final byte
// (defense against a server growing mIncompleteSequenceBytes without bound
// across packets)
constexpr size_t MAX_CSI_SEQUENCE_LENGTH = 4096;
// Inline room for any SGR parameter string a game actually sends, avoiding the heap:
constexpr qsizetype SGR_INLINE_CHARS = 64;

// Some MUD drivers have no JSON boolean to send, so the forms Char.Login 2 accepts count too: "true"/"false"
// and "1"/"0" in any letter case, ignoring surrounding whitespace, and the numbers 1/0. Anything else is nullopt.
std::optional<bool> jsonBoolValue(const QJsonValue& val)
{
    if (val.isBool()) {
        return val.toBool();
    }
    if (val.isDouble()) {
        const double number = val.toDouble();
        if (number == 0 || number == 1) {
            return number == 1;
        }
    }
    if (val.isString()) {
        const QString text = val.toString().trimmed().toLower();
        if (text == qsl("true") || text == qsl("1")) {
            return true;
        }
        if (text == qsl("false") || text == qsl("0")) {
            return false;
        }
    }
    return std::nullopt;
}

// One parameter of an OSC 8 URI query, kept exactly as it arrived. The styling parser decodes
// only the values it consumes and decodeOSC() rebuilds the URL it opens out of the rest, so
// neither can work from a query that has already been decoded.
struct RawQueryParameter
{
    QString text;  // the whole parameter as it appeared, for rebuilding the query
    QString key;   // raw key, empty when the parameter has no separator
    QString value; // raw value, empty when the parameter has no separator
    bool hasSeparator = false;
};

// One character of a possibly percent-encoded value, with how much of the raw query it took up.
// A server may encode part of a config object and leave the rest raw, so the scan below has to
// recognise a brace whether it arrived as '{' or as %7B.
struct DecodedChar
{
    QChar ch;
    int width = 1;
};

DecodedChar decodedCharAt(const QString& text, const int index)
{
    if (text.at(index) == '%' && index + 2 < text.size()) {
        bool ok = false;
        const int code = QStringView{text}.mid(index + 1, 2).toInt(&ok, 16);
        if (ok) {
            return {QChar(code), 3};
        }
    }
    return {text.at(index), 1};
}

// Splits a query into parameters without decoding any of it, so that an escaped parameter name
// is not mistaken for a reserved one (RFC 3986 2.4). A config value sent as unencoded JSON can
// carry '&' inside its strings, so the end of one is found by counting braces rather than at
// the next '&' - both callers have to agree on that or one of them sees a parameter the other
// does not. Mirrors QString::split('&') otherwise, empty parameters included.
QList<RawQueryParameter> splitOscQueryParameters(const QString& query)
{
    QList<RawQueryParameter> parameters;

    int pos = 0;
    while (true) {
        const int nextAmp = query.indexOf('&', pos);
        const int ampEnd = (nextAmp == -1) ? query.size() : nextAmp;

        // Accept '%3D' as the key/value separator as well as '=', taking whichever comes first
        const int literalEq = query.indexOf('=', pos);
        const int encodedEq = query.indexOf(qsl("%3D"), pos, Qt::CaseInsensitive);
        int eqPos = -1;
        int eqLength = 0;
        if (literalEq >= 0 && literalEq < ampEnd && (encodedEq < 0 || literalEq < encodedEq)) {
            eqPos = literalEq;
            eqLength = 1;
        } else if (encodedEq >= 0 && encodedEq < ampEnd) {
            eqPos = encodedEq;
            eqLength = 3;
        }

        RawQueryParameter parameter;
        int paramEnd = ampEnd;

        if (eqPos >= 0) {
            const int valueStart = eqPos + eqLength;
            int valueEnd = ampEnd;
            parameter.hasSeparator = true;
            parameter.key = query.mid(pos, eqPos - pos);

            // JSON allows insignificant whitespace before the object, so the brace the scan
            // needs may not be the first character of the value
            int objectStart = valueStart;
            while (objectStart < query.size()) {
                const DecodedChar decoded = decodedCharAt(query, objectStart);
                if (!decoded.ch.isSpace()) {
                    break;
                }
                objectStart += decoded.width;
            }

            if (parameter.key == qsl("config") && objectStart < query.size() && decodedCharAt(query, objectStart).ch == '{') {
                int depth = 0;
                bool inString = false;
                bool escaped = false;
                // valueEnd keeps its initial ampEnd if the scan finds no closing brace: the JSON
                // is malformed, so the parser gets what there is and fails on it. Stopping at the
                // next '&' rather than running to the end keeps one unterminated object from
                // swallowing every parameter behind it and dropping them from the rebuilt URL

                for (int i = objectStart; i < query.size();) {
                    const DecodedChar decoded = decodedCharAt(query, i);
                    const QChar ch = decoded.ch;
                    i += decoded.width;

                    if (escaped) {
                        escaped = false;
                        continue;
                    }
                    if (ch == '\\') {
                        escaped = true;
                        continue;
                    }
                    if (ch == '"') {
                        inString = !inString;
                        continue;
                    }
                    if (!inString) {
                        if (ch == '{') {
                            ++depth;
                        } else if (ch == '}') {
                            --depth;
                            if (depth == 0) {
                                valueEnd = i;
                                break;
                            }
                        }
                    }
                }

                // The parameter still runs to the next '&', so that anything a server appended
                // after the object goes with it rather than being left on the rebuilt URL
                const int afterObject = query.indexOf('&', valueEnd);
                paramEnd = (afterObject == -1) ? query.size() : afterObject;
            }

            parameter.value = query.mid(valueStart, valueEnd - valueStart);
        }

        parameter.text = query.mid(pos, paramEnd - pos);
        parameters.append(parameter);

        if (paramEnd >= query.size()) {
            break;
        }
        pos = paramEnd + 1;
    }

    return parameters;
}

// Game servers choose OSC 8 link and menu URLs, so only these schemes may reach the system's URL handler
bool systemMayOpenUrl(const QUrl& url)
{
    const QString scheme = url.scheme().toLower();
    return scheme == qsl("http") || scheme == qsl("https") || scheme == qsl("ftp") || scheme == qsl("mailto");
}

} // anonymous namespace

TChar::TChar(const QColor& foreground, const QColor& background, const TChar::AttributeFlags flags, const int linkIndex)
: mFgColor(foreground.rgba())
, mBgColor(background.rgba())
, mFlags(flags)
, mLinkIndex(linkIndex > 0 ? static_cast<quint16>(linkIndex) : 0)
{
}

// Every empty line holds one of these, so the colors are not converted through QColor
TChar::TChar()
: mFgColor(qRgb(255, 255, 255))
, mBgColor(qRgb(0, 0, 0))
{
}

// Note: this operator compares ALL aspects of 'this' against 'other' which may
// not be wanted in every case:
bool TChar::operator==(const TChar& other) const
{
    return mLinkIndex == other.mLinkIndex && mFgColor == other.mFgColor && mBgColor == other.mBgColor && mFlags == other.mFlags && mRightHalf == other.mRightHalf;
}

namespace {
bool storableAsOne(const std::vector<TChar>& chars)
{
    if (chars.empty() || chars.front().isSelected()) {
        return false;
    }
    const TChar& first = chars.front();
    return std::all_of(chars.cbegin() + 1, chars.cend(), [&first](const TChar& character) {
        return character == first;
    });
}
} // namespace

TLineFormat::TLineFormat(std::vector<TChar>&& chars)
{
    if (storableAsOne(chars)) {
        mUniform = chars.front();
        mUniformCount = chars.size();
    } else {
        mChars = std::move(chars);
    }
}

TLineFormat::TLineFormat(const std::vector<TChar>& chars)
{
    if (storableAsOne(chars)) {
        mUniform = chars.front();
        mUniformCount = chars.size();
    } else {
        mChars = chars;
    }
}

std::vector<TChar>& TLineFormat::expand()
{
    if (mUniformCount) {
        // assign() copies, and a copied TChar is deselected
        const bool selected = mUniform.isSelected();
        mChars.assign(std::exchange(mUniformCount, 0), mUniform);
        if (selected) {
            for (TChar& character : mChars) {
                character.select();
            }
        }
    }
    return mChars;
}

void TLineFormat::select(const size_type from, const size_type to)
{
    if (from >= to) {
        return;
    }
    if (mUniformCount && from == 0 && to == mUniformCount) {
        mUniform.select();
        return;
    }
    std::vector<TChar>& chars = expand();
    for (TChar& character : std::span(chars).subspan(from, to - from)) {
        character.select();
    }
}

void TLineFormat::deselect()
{
    if (mUniformCount) {
        mUniform.deselect();
        return;
    }
    bool wasSelected = false;
    for (TChar& character : mChars) {
        if (character.isSelected()) {
            character.deselect();
            wasSelected = true;
        }
    }
    if (wasSelected && storableAsOne(mChars)) {
        mUniform = mChars.front();
        mUniformCount = mChars.size();
        // clear() would keep the heap block
        std::vector<TChar>().swap(mChars);
    }
}

void TLineFormat::insert(const size_type index, const size_type count, const TChar& format)
{
    if (!count) {
        return;
    }
    const TChar copy(format);
    if (mChars.empty() && (!mUniformCount || copy == mUniform)) {
        if (!mUniformCount) {
            mUniform = copy;
        }
        mUniformCount += count;
        return;
    }
    std::vector<TChar>& chars = expand();
    chars.insert(chars.begin() + static_cast<difference_type>(index), count, copy);
}

std::vector<TChar> TLineFormat::toVector() const
{
    if (mUniformCount) {
        return std::vector<TChar>(mUniformCount, mUniform);
    }
    return mChars;
}

namespace {
struct HalfRendition
{
    QRgb foreground;
    QRgb background;
    TChar::AttributeFlags flags;
    bool operator==(const HalfRendition& other) const { return foreground == other.foreground && background == other.background && flags == other.flags; }
};

size_t qHash(const HalfRendition& rendition, size_t seed = 0)
{
    return qHashMulti(seed, rendition.foreground, rendition.background, rendition.flags.toInt());
}

// Only games that split a character's bytes with SGR sequences add to this, and
// they use a handful of distinct renditions, so entries are never freed. Slot 0
// is unused, as a zero index means "not split". Main thread only.
std::vector<HalfRendition>& halfRenditions()
{
    static std::vector<HalfRendition> renditions(1);
    return renditions;
}

quint16 internHalfRendition(const HalfRendition& rendition)
{
    static QHash<HalfRendition, quint16> indexes;
    if (const auto found = indexes.constFind(rendition); found != indexes.cend()) {
        return found.value();
    }
    auto& renditions = halfRenditions();
    if (renditions.size() > std::numeric_limits<quint16>::max()) {
        // Only a hostile stream gets here: its further splits are painted in one colour
        return 0;
    }
    const auto index = static_cast<quint16>(renditions.size());
    renditions.push_back(rendition);
    indexes.insert(rendition, index);
    return index;
}
} // namespace

void TChar::setRightHalf(const QRgb foreground, const QRgb background, AttributeFlags flags)
{
    flags &= TestMask;
    if (foreground == mFgColor && background == mBgColor && flags == (mFlags & TestMask)) {
        mRightHalf = 0;
        return;
    }
    mRightHalf = internHalfRendition({foreground, background, flags});
}

void TChar::restyleRightHalf(const QRgb* foreground, const QRgb* background, const AttributeFlags mask, const AttributeFlags flags)
{
    // By value: interning may reallocate the table
    const HalfRendition right = halfRenditions()[mRightHalf];
    setRightHalf(foreground ? *foreground : right.foreground, background ? *background : right.background, (right.flags & ~mask) | (flags & mask));
}

TChar TChar::rightHalf() const
{
    TChar result(*this);
    // The copy-constructor deselects, but the half is painted as part of this character:
    result.mFlags = mFlags;
    if (mRightHalf) {
        const HalfRendition& right = halfRenditions()[mRightHalf];
        result.mFgColor = right.foreground;
        result.mBgColor = right.background;
        result.mFlags = (mFlags & ~TestMask) | right.flags;
        result.mRightHalf = 0;
    }
    return result;
}

quint8 TChar::alternateFont() const
{
    // As this is the most likely case check it first:
    if (!(mFlags & AltFontMask)) {
        return 0;
    }

    if (mFlags & AltFont9) {
        return 9;
    }
    if (mFlags & AltFont8) {
        return 8;
    }
    if (mFlags & AltFont7) {
        return 7;
    }
    if (mFlags & AltFont6) {
        return 6;
    }
    if (mFlags & AltFont5) {
        return 5;
    }
    if (mFlags & AltFont4) {
        return 4;
    }
    if (mFlags & AltFont3) {
        return 3;
    }
    if (mFlags & AltFont2) {
        return 2;
    }
    return 1;
}

#ifndef QT_NO_DEBUG
static quint64 colorFingerprint(const TLineFormat& line)
{
    quint64 hash = 14695981039346656037ULL;
    // Runs twice per line in every debug build, where a range-for's iterator calls are not inlined
    if (line.uniform()) {
        const TChar& character = line.front();
        for (std::size_t i = 0, total = line.size(); i < total; ++i) {
            hash = (hash ^ character.foregroundRgba()) * 1099511628211ULL;
            hash = (hash ^ character.backgroundRgba()) * 1099511628211ULL;
        }
        return hash;
    }
    for (const TChar *character = line.heapData(), *end = character + line.size(); character != end; ++character) {
        hash = (hash ^ character->foregroundRgba()) * 1099511628211ULL;
        hash = (hash ^ character->backgroundRgba()) * 1099511628211ULL;
    }
    return hash;
}
#endif

// Store for text and attributes (such as character color) to be drawn on screen
// Contents are rendered by a TTextEdit
TBuffer::TBuffer(Host* pH)
: mBlack(pH->mBlack)
, mLightBlack(pH->mLightBlack)
, mRed(pH->mRed)
, mLightRed(pH->mLightRed)
, mLightGreen(pH->mLightGreen)
, mGreen(pH->mGreen)
, mLightBlue(pH->mLightBlue)
, mBlue(pH->mBlue)
, mLightYellow(pH->mLightYellow)
, mYellow(pH->mYellow)
, mLightCyan(pH->mLightCyan)
, mCyan(pH->mCyan)
, mLightMagenta(pH->mLightMagenta)
, mMagenta(pH->mMagenta)
, mLightWhite(pH->mLightWhite)
, mWhite(pH->mWhite)
, mForeGroundColor(pH->mFgColor)
, mForeGroundColorLight(pH->mFgColor)
, mBackGroundColor(pH->mBgColor)
, mpHost(pH)
, mTagWatchdog(std::make_unique<QTimer>())
{
    mTagWatchdog->setSingleShot(true);
    QObject::connect(mTagWatchdog.get(), &QTimer::timeout, [this]() {
        processMxpWatchdogCallback();
    });
    // All additions to the buffer must use append()/appendLine() to preserve formatting via TChar.
    // Direct modification of the `buffer` vector may bypass formatting and should be avoided.
    clear();

#ifdef QT_DEBUG
    // Validate the encoding tables in case there has been an edit which breaks
    // things:
    for (const auto& table : csmEncodingTable.getEncodings()) {
        Q_ASSERT_X(table.size() == 128, "TBuffer", "Mis-sized encoding look-up table.");
    }
#endif
}

TBuffer::~TBuffer()
{
    if (mTagWatchdog) {
        // The timeout lambda captures 'this', and so does the deferred
        // continuation the watchdog queues against this timer. Destroying the
        // timer with the buffer, just below, drops both:
        mTagWatchdog->stop();
    }
}

TBuffer::TBuffer(const TBuffer& other)
: bufferLine(other.bufferLine)
, buffer(other.buffer)
, lineBuffer(other.lineBuffer)
, timeBuffer(other.timeBuffer)
, promptBuffer(other.promptBuffer)
, wrapGapBuffer(other.wrapGapBuffer)
, markdownBuffer(other.markdownBuffer.size(), 0)
, lineIdBuffer(other.lineIdBuffer)
, mLinkStore(other.mLinkStore)
, mLinesLimit(other.mLinesLimit)
, mBatchDeleteSize(other.mBatchDeleteSize)
, mWrapAt(other.mWrapAt)
, mWrapIndent(other.mWrapIndent)
, mWrapHangingIndent(other.mWrapHangingIndent)
, mCursorY(other.mCursorY)
, mEchoingText(other.mEchoingText)
, mGotESC(other.mGotESC)
, mGotEscCharset(other.mGotEscCharset)
, mGotCSI(other.mGotCSI)
, mGotOSC(other.mGotOSC)
, mGotString(other.mGotString)
, mIsDefaultColor(other.mIsDefaultColor)
, mBlack(other.mBlack)
, mLightBlack(other.mLightBlack)
, mRed(other.mRed)
, mLightRed(other.mLightRed)
, mLightGreen(other.mLightGreen)
, mGreen(other.mGreen)
, mLightBlue(other.mLightBlue)
, mBlue(other.mBlue)
, mLightYellow(other.mLightYellow)
, mYellow(other.mYellow)
, mLightCyan(other.mLightCyan)
, mCyan(other.mCyan)
, mLightMagenta(other.mLightMagenta)
, mMagenta(other.mMagenta)
, mLightWhite(other.mLightWhite)
, mWhite(other.mWhite)
, mForeGroundColor(other.mForeGroundColor)
, mForeGroundColorLight(other.mForeGroundColorLight)
, mBackGroundColor(other.mBackGroundColor)
, mForeGroundAnsiIndex(other.mForeGroundAnsiIndex)
, mBackGroundAnsiIndex(other.mBackGroundAnsiIndex)
, mpHost(other.mpHost)
, mBold(other.mBold)
, mBoldAsked(other.mBoldAsked)
, mItalics(other.mItalics)
, mOverline(other.mOverline)
, mReverse(other.mReverse)
, mStrikeOut(other.mStrikeOut)
, mUnderline(other.mUnderline)
, mUnderlineWavy(other.mUnderlineWavy)
, mUnderlineDotted(other.mUnderlineDotted)
, mUnderlineDashed(other.mUnderlineDashed)
, mBlink(other.mBlink)
, mFastBlink(other.mFastBlink)
, mConcealed(other.mConcealed)
, mAltFont(other.mAltFont)
, mMudLine(other.mMudLine)
, mMudBuffer(other.mMudBuffer)
, mServerWrapPendingLine(other.mServerWrapPendingLine)
, mServerWrapPendingBuffer(other.mServerWrapPendingBuffer)
, mServerWrapPendingSegmentLength(other.mServerWrapPendingSegmentLength)
, mServerWrapPendingSegmentStart(other.mServerWrapPendingSegmentStart)
, mIncompleteSequenceBytes(other.mIncompleteSequenceBytes)
, mPendingLead(other.mPendingLead)
, mPendingLeadFormat(other.mPendingLeadFormat)
, mLocalGotESC(other.mLocalGotESC)
, mLocalGotEscCharset(other.mLocalGotEscCharset)
, mLocalGotCSI(other.mLocalGotCSI)
, mLocalGotOSC(other.mLocalGotOSC)
, mLocalGotString(other.mLocalGotString)
, mLocalIncompleteSequenceBytes(other.mLocalIncompleteSequenceBytes)
, mLocalPendingLead(other.mLocalPendingLead)
, mLocalPendingLeadFormat(other.mLocalPendingLeadFormat)
, mProcessingLocalFeed(other.mProcessingLocalFeed)
, lastLoggedFromLine(other.lastLoggedFromLine)
, lastloggedToLine(other.lastloggedToLine)
, lastTextToLog(other.lastTextToLog)
, mTextAppendedToLog(other.mTextAppendedToLog)
, mEncoding(other.mEncoding)
, mDecoder(other.mDecoder)
, mMultibyteDecoder(multibyteDecoderFor(other.mDecoder, other.mEncoding))
, mLegacyMultibyteCodec(other.mLegacyMultibyteCodec)
, mCurrentHyperlinkCommand(other.mCurrentHyperlinkCommand)
, mCurrentHyperlinkHint(other.mCurrentHyperlinkHint)
, mCurrentHyperlinkLinkId(other.mCurrentHyperlinkLinkId)
, mHyperlinkActive(other.mHyperlinkActive)
, mHyperlinkEnclosingMxpLinkId(other.mHyperlinkEnclosingMxpLinkId)
, mWatchdogPhase(other.mWatchdogPhase)
, mTagWatchdog(std::make_unique<QTimer>())
, mWatchdogTagSnapshot(other.mWatchdogTagSnapshot)
, mCurrentHyperlinkStyling(other.mCurrentHyperlinkStyling)
, mCurrentHyperlinkMenu(other.mCurrentHyperlinkMenu)
, mLinkStates(other.mLinkStates)
, mVisitedLinks(other.mVisitedLinks)
, mLinkOriginalBackgrounds(other.mLinkOriginalBackgrounds)
, mLinkLooks(other.mLinkLooks)
, mCurrentHoveredLinkIndex(other.mCurrentHoveredLinkIndex)
, mCurrentActiveLinkIndex(other.mCurrentActiveLinkIndex)
, mCurrentFocusedLinkIndex(other.mCurrentFocusedLinkIndex)
, mFirstFoundLine(other.mFirstFoundLine)
, mLastFoundLine(other.mLastFoundLine)
, mSelectionStylingFromLine(other.mSelectionStylingFromLine)
{
    mNextLineId = other.mNextLineId;
    mLineIdsKept = other.mLineIdsKept;
    mTagWatchdog->setSingleShot(true);
    QObject::connect(mTagWatchdog.get(), &QTimer::timeout, [this]() {
        processMxpWatchdogCallback();
    });
}

TBuffer& TBuffer::operator=(const TBuffer& other)
{
    if (this != &other) {
        bufferLine = other.bufferLine;
        buffer = other.buffer;
        mSelectionStylingFromLine = other.mSelectionStylingFromLine;
        lineBuffer = other.lineBuffer;
        timeBuffer = other.timeBuffer;
        promptBuffer = other.promptBuffer;
        wrapGapBuffer = other.wrapGapBuffer;
        // A copy holds text only: its tags would name blocks in the source's store
        markdownBuffer = QList<quint32>(other.markdownBuffer.size(), 0);
        mpMarkdown.reset();
        lineIdBuffer = other.lineIdBuffer;
        mNextLineId = other.mNextLineId;
        mLineIdsKept = other.mLineIdsKept;
        mLinkStore = other.mLinkStore;
        mLinesLimit = other.mLinesLimit;
        mBatchDeleteSize = other.mBatchDeleteSize;
        mWrapAt = other.mWrapAt;
        mWrapIndent = other.mWrapIndent;
        mWrapHangingIndent = other.mWrapHangingIndent;
        mCursorY = other.mCursorY;
        mEchoingText = other.mEchoingText;
        mGotESC = other.mGotESC;
        mGotEscCharset = other.mGotEscCharset;
        mGotCSI = other.mGotCSI;
        mGotOSC = other.mGotOSC;
        mGotString = other.mGotString;
        mIsDefaultColor = other.mIsDefaultColor;
        ++mColourGeneration;
        mBlack = other.mBlack;
        mLightBlack = other.mLightBlack;
        mRed = other.mRed;
        mLightRed = other.mLightRed;
        mLightGreen = other.mLightGreen;
        mGreen = other.mGreen;
        mLightBlue = other.mLightBlue;
        mBlue = other.mBlue;
        mLightYellow = other.mLightYellow;
        mYellow = other.mYellow;
        mLightCyan = other.mLightCyan;
        mCyan = other.mCyan;
        mLightMagenta = other.mLightMagenta;
        mMagenta = other.mMagenta;
        mLightWhite = other.mLightWhite;
        mWhite = other.mWhite;
        mForeGroundColor = other.mForeGroundColor;
        mForeGroundColorLight = other.mForeGroundColorLight;
        mBackGroundColor = other.mBackGroundColor;
        mForeGroundAnsiIndex = other.mForeGroundAnsiIndex;
        mBackGroundAnsiIndex = other.mBackGroundAnsiIndex;
        mpHost = other.mpHost;
        mBold = other.mBold;
        mBoldAsked = other.mBoldAsked;
        mItalics = other.mItalics;
        mOverline = other.mOverline;
        mReverse = other.mReverse;
        mStrikeOut = other.mStrikeOut;
        mUnderline = other.mUnderline;
        mUnderlineWavy = other.mUnderlineWavy;
        mUnderlineDotted = other.mUnderlineDotted;
        mUnderlineDashed = other.mUnderlineDashed;
        mBlink = other.mBlink;
        mFastBlink = other.mFastBlink;
        mConcealed = other.mConcealed;
        mAltFont = other.mAltFont;
        mMudLine = other.mMudLine;
        mMudBuffer = other.mMudBuffer;
        mServerWrapPendingLine = other.mServerWrapPendingLine;
        mServerWrapPendingBuffer = other.mServerWrapPendingBuffer;
        mServerWrapPendingSegmentLength = other.mServerWrapPendingSegmentLength;
        mServerWrapPendingSegmentStart = other.mServerWrapPendingSegmentStart;
        mIncompleteSequenceBytes = other.mIncompleteSequenceBytes;
        mPendingLead = other.mPendingLead;
        mPendingLeadFormat = other.mPendingLeadFormat;
        mLocalGotESC = other.mLocalGotESC;
        mLocalGotEscCharset = other.mLocalGotEscCharset;
        mLocalGotCSI = other.mLocalGotCSI;
        mLocalGotOSC = other.mLocalGotOSC;
        mLocalGotString = other.mLocalGotString;
        mLocalIncompleteSequenceBytes = other.mLocalIncompleteSequenceBytes;
        mLocalPendingLead = other.mLocalPendingLead;
        mLocalPendingLeadFormat = other.mLocalPendingLeadFormat;
        mProcessingLocalFeed = other.mProcessingLocalFeed;
        lastLoggedFromLine = other.lastLoggedFromLine;
        lastloggedToLine = other.lastloggedToLine;
        lastTextToLog = other.lastTextToLog;
        mTextAppendedToLog = other.mTextAppendedToLog;
        mEncoding = other.mEncoding;
        mDecoder = other.mDecoder;
        mMultibyteDecoder = multibyteDecoderFor(mDecoder, mEncoding);
        mLegacyMultibyteCodec = other.mLegacyMultibyteCodec;
        mCurrentHyperlinkCommand = other.mCurrentHyperlinkCommand;
        mCurrentHyperlinkHint = other.mCurrentHyperlinkHint;
        mCurrentHyperlinkLinkId = other.mCurrentHyperlinkLinkId;
        mHyperlinkActive = other.mHyperlinkActive;
        mHyperlinkEnclosingMxpLinkId = other.mHyperlinkEnclosingMxpLinkId;
        mWatchdogPhase = other.mWatchdogPhase;
        mWatchdogTagSnapshot = other.mWatchdogTagSnapshot;
        mCurrentHyperlinkStyling = other.mCurrentHyperlinkStyling;
        mCurrentHyperlinkMenu = other.mCurrentHyperlinkMenu;
        mLinkStates = other.mLinkStates;
        mVisitedLinks = other.mVisitedLinks;
        mLinkOriginalBackgrounds = other.mLinkOriginalBackgrounds;
        mLinkLooks = other.mLinkLooks;
        mCurrentHoveredLinkIndex = other.mCurrentHoveredLinkIndex;
        mCurrentActiveLinkIndex = other.mCurrentActiveLinkIndex;
        mCurrentFocusedLinkIndex = other.mCurrentFocusedLinkIndex;
        mFirstFoundLine = other.mFirstFoundLine;
        mLastFoundLine = other.mLastFoundLine;

        mTagWatchdog = std::make_unique<QTimer>();
        mTagWatchdog->setSingleShot(true);
        QObject::connect(mTagWatchdog.get(), &QTimer::timeout, [this]() {
            processMxpWatchdogCallback();
        });
    }
    return *this;
}

void TBuffer::setBufferSize(int requestedLinesLimit, int batch)
{
    if (requestedLinesLimit < 100) {
        requestedLinesLimit = 100;
    }
    // clip the maximum to something reasonable that the machine can handle
    auto max = getMaxBufferSize();
    if (requestedLinesLimit > max) {
        qWarning().nospace() << "setBufferSize(): " << requestedLinesLimit << "lines for buffer requested but your computer can only handle " << max << ", clipping it";
        mLinesLimit = max;
    } else {
        mLinesLimit = requestedLinesLimit;
    }
    // checked against the clipped limit: shrinkBuffer() pops a whole batch as
    // soon as the buffer passes it, and a batch bigger than that pops lines
    // that are not there
    if (batch >= mLinesLimit) {
        batch = mLinesLimit / 10;
    }
    // shrinkBuffer() pops one line per batch step, so a batch of none at all
    // switches trimming off and lets the buffer grow past its limit
    if (batch < 1) {
        batch = 1;
    }

    mBatchDeleteSize = batch;
    mLinesUntilLinkSweep = 0;
}

/* static */ QString TBuffer::formatTimeStamp(const qint64 msecs)
{
    if (msecs == csmNoTimeStamp) {
        return QString();
    }
    if (msecs == csmWrappedLineTimeStamp) {
        return smBlankTimeStamp;
    }
    // The local-time conversion consults the timezone database on every call, so the last answer is kept for
    // the run of lines a log or a paint reads that arrived within one millisecond
    static qint64 lastMSecs = csmNoTimeStamp;
    static QString lastText;
    if (msecs != lastMSecs) {
        lastMSecs = msecs;
        lastText = QDateTime::fromMSecsSinceEpoch(msecs).time().toString(smTimeStampFormat);
    }
    return lastText;
}

/* static */ void TBuffer::setPlatformMaxBufferSize(const int lines)
{
    smPlatformMaxBufferSize = lines > 0 ? std::max(lines, 100) : 0;
}

// naive calculation to get a reasonable limit for a maximum buffer size
int TBuffer::getMaxBufferSize()
{
    if (smPlatformMaxBufferSize) {
        return smPlatformMaxBufferSize;
    }
    const int64_t memoryTotal = physicalMemoryTotal();
    // Mudlet is 32bit mainly on Windows, see where the practical limit for a process 2GB:
    // https://docs.microsoft.com/en-us/windows/win32/memory/memory-limits-for-windows-releases#memory-and-address-space-limits
    // 64bit: set to 80% of what is available to us, swap not included
    // the query answers -1 when it fails, which would leave room for no lines at all
    const int64_t maxProcessMemoryBytes = (QSysInfo::WordSize == 32 || memoryTotal <= 0) ? 1600_MB : (memoryTotal * 0.80);
    auto maxLines = (maxProcessMemoryBytes / TCHAR_IN_BYTES) / mpHost->mWrapAt;
    // now we've calculated how many lines can we fit in 80% of memory, ignoring memory use for other things like triggers/aliases, Lua scripts, etc
    // so shave that down by 20%
    maxLines = (maxLines / 100) * 80;

    // a huge wrap width divides the estimate down to nothing, but few lines
    // are ever that long, so keep the floor setBufferSize() gives a request;
    // a wrap of 1 on a machine with a lot of memory overflows an int
    return static_cast<int>(std::clamp<int64_t>(maxLines, 100, std::numeric_limits<int>::max()));
}

void TBuffer::updateColors()
{
    Host* pH = mpHost;
    if (!pH) {
        qWarning() << "TBuffer::updateColors() ERROR - Called when mpHost pointer is nullptr";
        return;
    }

    ++mColourGeneration;
    mBlack = pH->mBlack;
    mLightBlack = pH->mLightBlack;
    mRed = pH->mRed;
    mLightRed = pH->mLightRed;
    mLightGreen = pH->mLightGreen;
    mGreen = pH->mGreen;
    mLightBlue = pH->mLightBlue;
    mBlue = pH->mBlue;
    mLightYellow = pH->mLightYellow;
    mYellow = pH->mYellow;
    mLightCyan = pH->mLightCyan;
    mCyan = pH->mCyan;
    mLightMagenta = pH->mLightMagenta;
    mMagenta = pH->mMagenta;
    mLightWhite = pH->mLightWhite;
    mWhite = pH->mWhite;
    // Text still to come keeps its SGR colours, taking any ANSI one from the new palette
    if (mForeGroundAnsiIndex >= 0) {
        setAnsiForeground(mForeGroundAnsiIndex);
    } else if (mForeGroundAnsiIndex == csmHostColorIndex) {
        mForeGroundColor = pH->mFgColor;
        mForeGroundColorLight = pH->mFgColor;
    }
    if (mBackGroundAnsiIndex >= 0) {
        setAnsiBackground(mBackGroundAnsiIndex);
    } else if (mBackGroundAnsiIndex == csmHostColorIndex) {
        mBackGroundColor = pH->mBgColor;
    }
}

QPoint TBuffer::getEndPos()
{
    int x = 0;
    int y = 0;
    if (!buffer.empty()) {
        y = buffer.size() - 1;
        if (!buffer.at(y).empty()) {
            x = buffer.at(y).size() - 1;
        }
    }
    QPoint P_end(x, y);
    return P_end;
}

// If buffer is empty zero is now returned and that is also returned if it only
// contains ONE line
int TBuffer::getLastLineNumber()
{
    if (static_cast<int>(buffer.size()) > 0) {
        return static_cast<int>(buffer.size()) - 1;
    }
    return 0; //-1;
}

int TBuffer::addLink(bool trigMode, const QString& text, QStringList& command, QStringList& hint, const TChar& format, const QVector<int>& luaReference)
{
    const int id = addLinkToStore(command, hint, luaReference);

    if (!trigMode) {
        append(text, 0, text.length(), format.foreground(), format.background(), format.mFlags, id);
    } else {
        appendLine(text, 0, text.length(), format.foreground(), format.background(), format.mFlags, id);
    }
    return id;
}

int TBuffer::addLinkToStore(const QStringList& links, const QStringList& hints, const QVector<int>& luaReference, const QString& expireName, const int line)
{
    // The store recycles ids, so a link removed since the last sweep would hand
    // its visited, spoiler and interaction state to the one that takes its id
    const int nextId = mLinkStore.nextLinkID();
    if (mLinkIdsRemovedSinceSweep.contains(nextId)) {
        if (linkHoldsState(nextId)) {
            dropStateOfRemovedLinks();
        } else {
            mLinkIdsRemovedSinceSweep.remove(nextId);
        }
    }
    const int id = mLinkStore.addLinks(links, hints, mpHost, luaReference, expireName);
    mLinkIdIssuedAtLine.insert(id, mLinesRemovedTotal + (line < 0 ? static_cast<int>(buffer.size()) - 1 : line));
    return id;
}

bool TBuffer::linkHoldsState(const int id) const
{
    return mLinkStates.contains(id) || mVisitedLinks.contains(id) || mLinkSelectionState.contains(id) || mLinkOriginalBackgrounds.contains(id) || mLinkLooks.contains(id)
           || mLinkOriginalText.contains(id) || mPendingSelectionStyling.contains(id) || mCurrentHoveredLinkIndex == id || mCurrentActiveLinkIndex == id || mCurrentFocusedLinkIndex == id
           || mLastClickedLinkIndex == id;
}

// Unlike clearLinkState() this leaves the store alone, as it runs while links are being added
void TBuffer::dropStateOfRemovedLinks()
{
    QSet<int> liveLinkIds = collectLiveLinkIdsResettingIssueLines();
    if (mpModel) {
        liveLinkIds |= mpModel->mHyperlinkVisibilityManager.trackedLinkIds();
    }
    for (const int id : std::as_const(mLinkIdsRemovedSinceSweep)) {
        if (liveLinkIds.contains(id)) {
            continue;
        }
        mLinkStates.remove(id);
        mVisitedLinks.remove(id);
        mLinkSelectionState.remove(id);
        mLinkOriginalBackgrounds.remove(id);
        mLinkLooks.remove(id);
        mLinkOriginalText.remove(id);
        mPendingSelectionStyling.remove(id);
        mHyperlinkUris.remove(id);
        mMarkdownLinkLooks.remove(id);
        for (int* index : {&mCurrentHoveredLinkIndex, &mCurrentActiveLinkIndex, &mCurrentFocusedLinkIndex, &mLastClickedLinkIndex}) {
            if (*index == id) {
                *index = 0;
            }
        }
    }
    mLinkIdsRemovedSinceSweep.clear();
}

// Line numbers here count every line ever removed, so they stay put as the buffer is trimmed
void TBuffer::noteRemovedLinkId(const int id, const qint64 lastLine, const bool tell)
{
    // Once the store has wrapped, an id handed out again further down belongs to that newer
    // link, and recording it would make every trim of a link-dense buffer rescan the buffer.
    // The focused id is always recorded, as that newer link may never have reached the buffer.
    if (id == mCurrentFocusedLinkIndex || mLinkIdIssuedAtLine.value(id, -1) <= lastLine) {
        mLinkIdsRemovedSinceSweep.insert(id);
        // Every time, not just the first: a link that runs over two lines goes with the last of them
        if (tell) {
            noteLinkChanged(id);
        }
    }
}

// to < 0 runs to the end of the line
void TBuffer::noteRemovedLinks(const TLineFormat& line, const qint64 lineNumber, const int from, const int to, const bool tell)
{
    if (mLinkStore.pristine()) {
        return;
    }
    int previousId = 0;
    const int end = to < 0 ? static_cast<int>(line.size()) : to;
    for (int x = from; x < end; ++x) {
        const int id = line[x].linkIndex();
        if (id && id != previousId) {
            noteRemovedLinkId(id, lineNumber, tell);
            previousId = id;
        }
    }
}

/* ANSI color codes: sequence = "ESCAPE + [ code_1; ... ; code_n m"
      -----------------------------------------
      0 reset
      1 intensity bold on
      2 intensity faint on
      3 italics on
      4 underline on
      5 blink on slow
      6 blink on fast
      7 inverse on
      9 strikethrough on
      10 ? TODO
      22 intensity normal (not bold, not faint)
      23 italics off
      24 underline off
      25 blink off
      26 RESERVED (for proportional spacing)
      27 inverse off
      29 strikethrough off
      30 fg black
      31 fg red
      32 fg green
      33 fg yellow
      34 fg blue
      35 fg magenta
      36 fg cyan
      37 fg white
      39 fg default
      40 bg black
      41 bg red
      42 bg green
      43 bg yellow
      44 bg blue
      45 bg magenta
      46 bg cyan
      47 bg white
      49 bg default
      50 RESERVED (for proportional spacing)
      51 framed on
      52 encircled on
      53 overlined on
      54 framed / encircled off
      55 overlined off

      Notes for code 38/48:
      38:0 implementation defined (48:0 is NOT allowed)

      38:1 transparent foreground
      48:1 transparent background

      sequences for 24(32 for '4')-bit Color support:
      38:2:???:0-255:0-255:0-255:XXX:0-255:0-1 (direct) RGB space foreground color
      48:2:???:0-255:0-255:0-255:XXX:0-255:0-1 (direct) RGB space background color
      38:3:???:0-255:0-255:0-255:XXX:0-255:0-1 (direct) CMY space foreground color
      48:3:???:0-255:0-255:0-255:XXX:0-255:0-1 (direct) CMY space background color
      38:4:???:0-255:0-255:0-255:0-255:0-255:0-1 (direct) CMYK space foreground color
      48:4:???:0-255:0-255:0-255:0-255:0-255:0-1 (direct) CMYK space background color
      The third parameter is the color space id but this is expected to be the
      "default" value which is an empty string. The seventh parameter may be used
      to specify a tolerance value (an integer) and parameter eight may be used
      to specify a colour space associated with the tolerance (0 for CIELUV,
      1 for CIELAB).

      sequences for (indexed) 256 Color support:
      38:5:0-256 (indexed) foreground color
      48:5:0-256 (indexed) background color:
          0x00-0x07:   0 -   7 standard colors (as in ESC [ 30–37 m)
          0x08-0x0F:   8 -  15 high intensity colors (as in ESC [ 90–97 m)
          0x10-0xE7:  16 - 231 6 × 6 × 6 = 216 colors: 16 + 36 × r + 6 × g + b (0 ≤ r, g, b ≤ 5)
          0xE8-0xFF: 232 - 255 grayscale from black to white in 24 steps

      Also note that for the 38 and 48 codes the parameter elements SHOULD be
      separated by ':' but some interpretations erroneously use ';'.  Also
      "empty" parameter elements represent a default value and that empty
      elements at the end can be omitted.
 */

void TBuffer::clearSequenceLatches()
{
    mGotESC = false;
    mGotEscCharset = false;
    mGotCSI = false;
    mGotOSC = false;
    mGotString = false;
    mIncompleteSequenceBytes.clear();
}

void TBuffer::resetSequenceParserState()
{
    clearSequenceLatches();
    mPendingLead = 0;
    mLocalGotESC = false;
    mLocalGotEscCharset = false;
    mLocalGotCSI = false;
    mLocalGotOSC = false;
    mLocalGotString = false;
    mLocalIncompleteSequenceBytes.clear();
    mLocalPendingLead = 0;
    mWarnedAboutStringSequence = false;
    // Markdown is off when a connection opens, and the last one's ids name nothing on this one
    if (mpMarkdown) {
        mpMarkdown->mOn = false;
        mpMarkdown->mLineInMarkdown = false;
        mpMarkdown->mMessages.forgetIds();
        endOpenMarkdownMessage();
        // A link Markdown carried past its line ends with its connection, as one on any other line ends with its line
        if (mHyperlinkActive && mHyperlinkEnteredMarkdown) {
            finaliseActiveHyperlink();
        }
        mMarkdownLinkLooks.clear();
    }
}

void TBuffer::warnAboutDiscardedStringSequence(const QString& what, const std::string& localBuffer, const size_t spanStart, const size_t spanEnd)
{
    // A game that gets this wrong usually gets it wrong on every line, and in
    // a release build every warning also becomes a Sentry breadcrumb, so say
    // it once per connection and quote enough of the payload to identify which
    // of the game's features misbehaved:
    if (mWarnedAboutStringSequence) {
        return;
    }
    mWarnedAboutStringSequence = true;
    const size_t excerptLength = std::min(spanEnd - spanStart, STRING_SEQUENCE_EXCERPT_LENGTH);
    qWarning().noquote().nospace() << "TBuffer::translateToPlainText(...) WARNING - " << (mGotString ? "a DCS/SOS/PM/APC" : "an OSC") << " sequence " << what
                                   << ", discarding it to recover. It began \"" << QString::fromLatin1(localBuffer.data() + spanStart, static_cast<int>(excerptLength))
                                   << "\". Further such sequences on this connection are not reported.";
}

void TBuffer::swapParserSequenceState()
{
    std::swap(mGotESC, mLocalGotESC);
    std::swap(mGotEscCharset, mLocalGotEscCharset);
    std::swap(mGotCSI, mLocalGotCSI);
    std::swap(mGotOSC, mLocalGotOSC);
    std::swap(mGotString, mLocalGotString);
    std::swap(mIncompleteSequenceBytes, mLocalIncompleteSequenceBytes);
    std::swap(mPendingLead, mLocalPendingLead);
    std::swap(mPendingLeadFormat, mLocalPendingLeadFormat);
}

void TBuffer::endLocalFeedSequences()
{
    // A local feed arrives whole, so a sequence it left open was never going to
    // be finished - carried over, it would swallow the start of the next feed:
    if (Q_UNLIKELY(mPendingLead)) {
        flushPendingLead();
    }
    if (mGotOSC) {
        // mIncompleteSequenceBytes holds the payload so far:
        warnAboutDiscardedStringSequence(qsl("was not terminated before the end of the locally fed text"), mIncompleteSequenceBytes, 0, mIncompleteSequenceBytes.size());
    }
    clearSequenceLatches();
}

void TBuffer::translateToPlainText(std::string& incoming, const bool isFromServer)
{
    //******start of ai snippet
    // Intercept custom in-band escape sequences (e.g., BatMUD ESC<nn...ESC>nn) before ANSI parsing.
    // Returns immediately (zero overhead) when no custom delimiters are registered on mpHost.
    // Intercept custom in-band escape sequences (e.g., BatMUD ESC<nn...ESC>nn) before ANSI parsing.
    // Returns immediately (zero overhead) when no custom delimiters are registered on mpHost.
    if (isFromServer && mpHost && mpHost->hasCustomEscapeDelimiters()) {
        processCustomEscapeStream(incoming);
    }

    //****end of ai snippet
    // The mGot... latches and mIncompleteSequenceBytes persist between calls so
    // that a sequence split across Game Server packets still parses.
    // Locally generated text (feedTriggers(), MMCP chat messages, MXP
    // insertions) runs through the same parser, so swap in a separate set of
    // that state for the duration of such a feed - otherwise local text
    // arriving between two packets would consume or clear a latch that the
    // server stream is still relying on. The flag keeps a nested local feed
    // (e.g. an MXP <HR> inside locally fed text) from swapping the server
    // state back in part way through:
    if (isFromServer) {
        translateToPlainTextInner(incoming, true);
        return;
    }

    const bool enclosingReadingLocalText = mpHost && mpHost->mMxpProcessor.setReadingLocalText(true);
    auto endLocalText = qScopeGuard([this, enclosingReadingLocalText] {
        if (mpHost) {
            mpHost->mMxpProcessor.setReadingLocalText(enclosingReadingLocalText);
        }
    });

    if (mProcessingLocalFeed) {
        // Text a trigger or an MXP tag feeds while the enclosing feed is still
        // being read is whole too
        translateWholeText(incoming, false);
        return;
    }

    mProcessingLocalFeed = true;
    swapParserSequenceState();
    translateToPlainTextInner(incoming, false);
    endLocalFeedSequences();
    swapParserSequenceState();
    mProcessingLocalFeed = false;
}

// Text that arrives whole gets a clean parser state, and leaves the one it found as it was
void TBuffer::translateWholeText(std::string& incoming, const bool isFromServer)
{
    const bool enclosingGotESC = std::exchange(mGotESC, false);
    const bool enclosingGotEscCharset = std::exchange(mGotEscCharset, false);
    const bool enclosingGotCSI = std::exchange(mGotCSI, false);
    const bool enclosingGotOSC = std::exchange(mGotOSC, false);
    const bool enclosingGotString = std::exchange(mGotString, false);
    std::string enclosingIncompleteSequenceBytes = std::exchange(mIncompleteSequenceBytes, {});
    const char enclosingPendingLead = std::exchange(mPendingLead, 0);
    const TChar enclosingPendingLeadFormat = mPendingLeadFormat;
    translateToPlainTextInner(incoming, isFromServer);
    endLocalFeedSequences();
    mGotESC = enclosingGotESC;
    mGotEscCharset = enclosingGotEscCharset;
    mGotCSI = enclosingGotCSI;
    mGotOSC = enclosingGotOSC;
    mGotString = enclosingGotString;
    mIncompleteSequenceBytes = std::move(enclosingIncompleteSequenceBytes);
    mPendingLead = enclosingPendingLead;
    mPendingLeadFormat = enclosingPendingLeadFormat;
}

#if defined(MUDLET_REUSE_ARRIVAL_CLOCK)
namespace {
// A TSC that halts in sleep states, as older CPUs' do, would miss the time a script blocks the thread for.
// cpuid directly: <cpuid.h>'s __cpuid macro collides with the function of that name MinGW's <intrin.h> declares.
const bool scInvariantTsc = [] {
    unsigned int eax = 0x80000000, ebx = 0, ecx = 0, edx = 0;
    asm("cpuid" : "+a"(eax), "=b"(ebx), "+c"(ecx), "=d"(edx));
    if (eax < 0x80000007) {
        return false;
    }
    eax = 0x80000007;
    ecx = 0;
    asm("cpuid" : "+a"(eax), "=b"(ebx), "+c"(ecx), "=d"(edx));
    return (edx & (1U << 8)) != 0;
}();
// A quarter of a millisecond in TSC ticks, measured over at least 100 ms: rates run from hundreds of MHz to
// several GHz, and an emulator picks its own. Zero, so no reuse, until then.
quint64 sArrivalClockReuseTicks = 0;
quint64 sCalibrationTicks = 0;
qint64 sCalibrationWallStart = 0;
std::chrono::steady_clock::time_point sCalibrationStart;

void calibrateArrivalClock(const quint64 ticks, const qint64 wallNow)
{
    const auto now = std::chrono::steady_clock::now();
    const auto micros = std::chrono::duration_cast<std::chrono::microseconds>(now - sCalibrationStart).count();
    if (sCalibrationTicks && ticks > sCalibrationTicks) {
        if (micros < 100'000) {
            return;
        }
        const quint64 ticksPerMicrosecond = (ticks - sCalibrationTicks) / static_cast<quint64>(micros);
        // The wall clock, which moves in 16 ms steps on Windows, counts a suspend that a TSC may run through and
        // steady_clock leaves out; cores whose TSCs disagree can claim any rate. Either way, measure again.
        const bool noSuspend = qAbs((wallNow - sCalibrationWallStart) * 1000 - micros) < 20'000;
        if (noSuspend && ticksPerMicrosecond < 10'000) {
            sArrivalClockReuseTicks = ticksPerMicrosecond * 250;
            return;
        }
    }
    sCalibrationStart = now;
    sCalibrationWallStart = wallNow;
    // After the clocks here, before them at the far end: a preemption in between can only shrink the rate
    sCalibrationTicks = __rdtsc();
}
} // namespace
#endif

// A system clock read serialises the pipeline, which shows in a flood of lines; a bare TSC read does not
qint64 TBuffer::lineArrivalTime()
{
#if defined(MUDLET_REUSE_ARRIVAL_CLOCK)
    if (scInvariantTsc) {
        const quint64 ticks = __rdtsc();
        if (ticks - mArrivalClockTicks < sArrivalClockReuseTicks) {
            return mArrivalClockTime;
        }
        mArrivalClockTicks = ticks;
        mArrivalClockTime = QDateTime::currentMSecsSinceEpoch();
        if (!sArrivalClockReuseTicks) {
            calibrateArrivalClock(ticks, mArrivalClockTime);
        }
        return mArrivalClockTime;
    }
#endif
    return QDateTime::currentMSecsSinceEpoch();
}

void TBuffer::translateToPlainTextInner(std::string& incoming, const bool isFromServer)
{
    // Lets the trigger engine tell a flood from a trickle (TriggerUnit::processDataStream()). Restored,
    // not cleared, on exit: a nested feed re-enters here while the outer chunk is still being decoded.
    const int previousPendingLines = mPendingChunkLines;
    mPendingChunkLines = static_cast<int>(std::count(incoming.cbegin(), incoming.cend(), '\n'));
    // Only the game turns Markdown on or off: text a script feeds is never Markdown and leaves the game's alone
    const bool wasParsingServerText = std::exchange(mParsingServerText, isFromServer);
    const auto serverTextGuard = qScopeGuard([this, wasParsingServerText] {
        mParsingServerText = wasParsingServerText;
    });
    const auto pendingLinesGuard = qScopeGuard([this, previousPendingLines] {
        mPendingChunkLines = previousPendingLines;
    });

    // Parsed in place, and written to in three places: the bytes held over
    // from a sequence the last packet cut in half are prepended to the front
    // before the scan starts, an MXP entity expansion rewrites the head of the
    // text, and a synthesised line break (MXP <BR> or &newline;) overwrites the
    // byte it was found at through the ch reference the scan holds. So the
    // caller's string is not meaningful afterwards (cTelnet::postData() copies
    // it first for MMCP):
    std::string& localBuffer = incoming;

    Host* pHost = mpHost;
    if (!pHost) {
        qWarning() << "TBuffer::translateToPlainText(...) ERROR: Cannot access Host instance at this time - data has been lost.";
        return; // We really have a problem
    }

    // Check this each packet
    const QByteArray usedEncoding = mpHost->mTelnet.getEncoding();
    if (mEncoding != usedEncoding) {
        encodingChanged(usedEncoding);
        // A held character is in the old encoding but a held CSI or OSC (payload read as UTF-8) is not;
        // only the game's bytes are carried across feeds, and a local feed has the channels swapped
        std::string& serverHeldBytes = isFromServer ? mIncompleteSequenceBytes : mLocalIncompleteSequenceBytes;
        const bool serverHoldsSequence = isFromServer ? (mGotCSI || mGotOSC) : (mLocalGotCSI || mLocalGotOSC);
        if (!serverHeldBytes.empty() && !serverHoldsSequence) {
#if defined(DEBUG_SGR_PROCESSING) || defined(DEBUG_OSC_PROCESSING) || defined(DEBUG_UTF8_PROCESSING) || defined(DEBUG_GB_PROCESSING) || defined(DEBUG_BIG5_PROCESSING)
            qDebug() << "TBuffer::translateToPlainText(...) WARNING - Dumping residual bytes that were carried over from previous packet onto incoming data - the encoding has changed and they may no "
                        "longer be usable!";
#endif
            serverHeldBytes.clear();
            appendReplacementCharacter(TChar((!mIsDefaultColor && mBold) ? mForeGroundColorLight : mForeGroundColor, mBackGroundColor, computeCurrentAttributeFlags()));
        }
        (isFromServer ? mLocalIncompleteSequenceBytes : mIncompleteSequenceBytes).clear();
        mPendingLead = 0;
        mLocalPendingLead = 0;
    }

    if (!mIncompleteSequenceBytes.empty()) {
        // On the local channel only while the sequence they came from is still open: without them its rest
        // would be read as a sequence of its own
        if (isFromServer || mGotCSI || mGotOSC) {
#if defined(DEBUG_SGR_PROCESSING) || defined(DEBUG_OSC_PROCESSING) || defined(DEBUG_UTF8_PROCESSING) || defined(DEBUG_GB_PROCESSING) || defined(DEBUG_BIG5_PROCESSING)
            qDebug() << "TBuffer::translateToPlainText(...) Prepending residual bytes onto incoming data!";
#endif
            localBuffer.insert(0, mIncompleteSequenceBytes);
        }
        mIncompleteSequenceBytes.clear();
    }

    crashIfRequested();

    // Fixup table for our own, substitute QTextCodecs:
    QByteArray encodingTableToUse{mEncoding};
    if (mEncoding == "M_CP437") {
        encodingTableToUse = "CP437";
    } else if (mEncoding == "M_CP667") {
        encodingTableToUse = "CP667";
    } else if (mEncoding == "M_CP737") {
        encodingTableToUse = "CP737";
    } else if (mEncoding == "M_CP869") {
        encodingTableToUse = "CP869";
    } else if (mEncoding == "M_MEDIEVIA") {
        encodingTableToUse = "MEDIEVIA";
    }

    const QVector<QChar> encodingLookupTable = csmEncodingTable.getLookupTable(encodingTableToUse);
    // If the encoding is "ASCII", "ISO 8859-1", "UTF-8", "GBK", "GB18030",
    // "BIG5", "BIG5-HKSCS" or "EUC-KR" (which are not in the table)
    // encodingLookupTable will be empty otherwise the 128 values in the
    // returned table will be used for all the text data that gets through the
    // following ANSI code and other out-of-band data processing - doing this
    // means that a (fast) lookup in the QVector can be done as opposed to a
    // repeated switch(...) and branch to one of a series of decoding methods
    // each with another up to 128 value switch()

    if (localBuffer.empty()) {
        return;
    }
    const size_t decodable = decodableLength(localBuffer, localBuffer.length(), isFromServer);

    TIngestJob* speculation = nullptr;
    if (isFromServer && !mpActiveSpeculation && decodable == localBuffer.length() && mPendingChunkLines >= TIngestPipeline::csmMinimumLines && speculationEligible()) {
        if (!mpIngestPipeline) {
            mpIngestPipeline = std::make_unique<TIngestPipeline>(pHost);
        }
        speculation = mpIngestPipeline->begin(*this, localBuffer, decodable, encodingLookupTable);
        mpActiveSpeculation = speculation;
    }
    const auto speculationGuard = qScopeGuard([this, speculation] {
        if (speculation) {
            mpIngestPipeline->end(*speculation);
            mpActiveSpeculation = nullptr;
            mpVerifiedLine = nullptr;
        }
    });

    parseChunk(localBuffer, isFromServer, encodingLookupTable, decodable, speculation);
}

// Forced inline: parseChunk() is past the size where the compiler inlines into it on its own
Q_ALWAYS_INLINE bool TBuffer::mxpProcessorEnabled() const
{
    // MXP follows the Markdown state at the line's first character, so <details> is never a tag
    return !mpParseConfig && mpHost->mMxpProcessor.isEnabled() && !markdownLineUnderWay();
}

Q_ALWAYS_INLINE bool TBuffer::mxpClientBold() const
{
    return Q_UNLIKELY(mpParseConfig) ? mpParseConfig->mxpBold : mpHost->mMxpClient.bold();
}

Q_ALWAYS_INLINE bool TBuffer::mxpClientItalic() const
{
    return Q_UNLIKELY(mpParseConfig) ? mpParseConfig->mxpItalic : mpHost->mMxpClient.italic();
}

Q_ALWAYS_INLINE bool TBuffer::mxpClientUnderline() const
{
    return Q_UNLIKELY(mpParseConfig) ? mpParseConfig->mxpUnderline : mpHost->mMxpClient.underline();
}

Q_ALWAYS_INLINE bool TBuffer::mxpClientStrikeOut() const
{
    return Q_UNLIKELY(mpParseConfig) ? mpParseConfig->mxpStrikeOut : mpHost->mMxpClient.strikeOut();
}

Q_ALWAYS_INLINE bool TBuffer::hostHaveColorSpaceId() const
{
    return Q_UNLIKELY(mpParseConfig) ? mpParseConfig->haveColorSpaceId : mpHost->getHaveColorSpaceId();
}

Q_ALWAYS_INLINE const QColor& TBuffer::hostForeground() const
{
    return Q_UNLIKELY(mpParseConfig) ? mpParseConfig->hostForeground : mpHost->mFgColor;
}

Q_ALWAYS_INLINE const QColor& TBuffer::hostBackground() const
{
    return Q_UNLIKELY(mpParseConfig) ? mpParseConfig->hostBackground : mpHost->mBgColor;
}

void TBuffer::parseChunk(
        std::string& localBuffer, const bool isFromServer, const QVector<QChar>& encodingLookupTable, size_t localBufferDecodableLength, TIngestJob* speculation, const size_t startPosition)
{
    // The complete two byte escape sequences (DECSC, DECRC, RIS and a stray
    // ST) that games do send and that Mudlet has to swallow. Only these: any
    // other byte after an ESC is text, and printing it is no worse than what
    // Mudlet has always done, whereas eating it loses real output:
    const QByteArray cShortEscape = QByteArrayLiteral("78c\\");

    size_t localBufferLength = localBuffer.length();
    size_t localBufferPosition = startPosition;
    if (Q_UNLIKELY(speculation)) {
        replaySpeculatedLines(*speculation, localBufferPosition, isFromServer);
    }

    // If we are resolving/interpolating an MXP entity, the interpolated text
    // ends at localBuffer[endOfMXPEntity - 1]. This variable used to avoid an
    // (infinite) recursion like <!EN E "foobar&E;>&E;
    // Recursively interpolating a predefined entity like <!EN E "foobar&frac12;>&E;
    // will work though.
    size_t endOfMXPEntity = 0;

    // A similar index which points behind the name of a literal entity name like
    // &unknown; which does not exist and will be printed literal, w/o
    // any MXP interpretation. Again, this avoid endless recursion trying to
    // resolve an unsolvable entity. We need the hassle in both cases, as the
    // the resolved values may be in a character encoding that must be decoded by
    // Mudlet.
    size_t endOfLiteralEntity = 0;

    while (true) {
        if (localBufferPosition >= localBufferLength) {
            return;
        }

        char& ch = localBuffer[localBufferPosition];
        // Set when a line break is synthesised (MXP <br>/&newline;) rather
        // than being a genuine newline in the game's output stream:
        bool forcedLineBreak = false;
        if (ch == '\033') {
            if (!mGotOSC) {
                // The terminator for an OSC is the String Terminator but that
                // is the ESC character followed by (the single character)
                // '\\' so must not respond to an ESC here - though the code
                // arrangement should avoid looping around this loop while
                // seeking this character pair anyhow...

                // If MXP is building a tag when we see ESC, the tag is invalid
                // because ANSI escape sequences cannot be part of MXP tags.
                // Output the partial tag as literal text before processing ESC.
                if (mxpProcessorEnabled() && mpHost->mMxpProcessor.getMxpTagBuilder().isInsideTag()) {
                    appendMxpText(mpHost->mMxpProcessor.abortCurrentTag());
                    stopTagWatchdog();
                }

                mGotESC = true;
                mGotEscCharset = false;
                ++localBufferPosition;
                continue;
            }
        }

        if ((mGotESC || mGotEscCharset) && localBufferPosition >= localBufferDecodableLength) {
            // Mid escape sequence and only the flush marker is left (decodableLength()) - the loop head already
            // returned for an empty chunk. Tested against it, the sequence would be abandoned and its rest print
            // as text, so keep the latch for the next chunk and commit the line the marker came to flush. The
            // CSI scan below tests for the marker first, as it is also reached when a chunk merely ran out:
            commitLine(CHAR_CARRIAGE_RETURN, localBufferPosition, isFromServer, false);
            return;
        }

        if (mGotEscCharset) {
            mGotEscCharset = false;
            if (static_cast<unsigned char>(ch) >= 0x30 && static_cast<unsigned char>(ch) <= 0x7E) {
                ++localBufferPosition;
                continue;
            }
            // Only a final byte can name a character set, so this was a stray
            // ESC after all and the byte is text.
        }

        if (mGotESC) {
            mGotESC = false;
            if (Q_UNLIKELY(mPendingLead) && ch != '[') {
                // Only SGR may come between the bytes of a double-byte character:
                flushPendingLead();
            }
            // cTelnet::StringSequenceTracker repeats the string sequence introducers below and the endings of those
            // sequences, so that the BEL ending one does not ring the bell: a change to either goes into both.
            if (ch == '[' || ch == ']') {
                mGotCSI = (ch == '[');
                mGotOSC = (ch == ']');
                ++localBufferPosition;
                continue;
            }
            if (ch == 'P' || ch == 'X' || ch == '^' || ch == '_') {
                // DCS, SOS, PM and APC string sequences carry data that
                // Mudlet does not use - consume them with the OSC code below
                // but skip decoding the payload:
                mGotOSC = true;
                mGotString = true;
                ++localBufferPosition;
                continue;
            }
            if (ch == '(' || ch == ')' || ch == '*' || ch == '+') {
                // An ISO 2022 character set designation such as ESC ( B; the
                // byte after this one names the set:
                mGotEscCharset = true;
                ++localBufferPosition;
                continue;
            }
            if (cShortEscape.indexOf(ch) >= 0) {
                ++localBufferPosition;
                continue;
            }
            // Any other byte is text: a stray ESC in the game's output must
            // not swallow it, and consuming a multibyte character's lead byte
            // would orphan its continuation bytes.
        }

        if (mGotCSI) {
            // Lookahead over the parameter string - see csiParameterByte() and csiPrivateIntroducerByte().
            size_t const spanStart = localBufferPosition;
            size_t spanEnd = spanStart;
            while (spanEnd < localBufferLength && csiParameterByte(localBuffer[spanEnd])) {
                ++spanEnd;
            }
            // Then over any intermediate bytes, and the parameter bytes a malformed sequence has after them,
            // or that tail would reach the screen as game text:
            size_t const parametersEnd = spanEnd;
            while (spanEnd < localBufferLength && (csiIntermediateByte(localBuffer[spanEnd]) || csiParameterByte(localBuffer[spanEnd]))) {
                ++spanEnd;
            }
            bool const hasIntermediateBytes = spanEnd != parametersEnd;

            if (spanEnd - spanStart >= MAX_CSI_SEQUENCE_LENGTH) {
                // The sequence is far longer than any valid CSI (which is only
                // a handful of bytes): discard it, along with its final byte if
                // that is what stopped the scan, instead of buffering it without
                // bound while waiting for a final byte that a hostile server may
                // never send.
                if (speculationStops()) {
                    return;
                }
                qWarning().noquote().nospace() << "TBuffer::translateToPlainText(...) WARNING - CSI sequence reached " << MAX_CSI_SEQUENCE_LENGTH << " bytes, discarding it to recover.";
                localBufferPosition += spanEnd - spanStart + (spanEnd < localBufferLength && csiFinalByte(localBuffer[spanEnd]) ? 1 : 0);
                mGotCSI = false;
                if (Q_UNLIKELY(mPendingLead)) {
                    flushPendingLead();
                }
                // Go around while loop again:
                continue;
            }

            if (spanEnd >= localBufferDecodableLength) {
                // We ran to the end of the buffer while still inside a CSI
                // sequence - therefore we have got a split between data packets
                // and are not in a position to process the current line further.
                // A flush marker is not held with it (decodableLength()), as the OSC path below drops
                // one from its payload: it would never match a parameter byte, so the rest would print as text.

                mIncompleteSequenceBytes = localBuffer.substr(spanStart, localBufferDecodableLength - spanStart);
                if (localBufferDecodableLength < localBufferLength) {
                    // The marker still has to commit the text ahead of the sequence, and going round
                    // again inside a CSI would feed it back into the scan above:
                    size_t markerPosition = localBufferDecodableLength;
                    commitLine(CHAR_CARRIAGE_RETURN, markerPosition, isFromServer, false);
                }
                return;
            }

            if (Q_UNLIKELY(mPendingLead) && (hasIntermediateBytes || localBuffer[spanEnd] != 'm')) {
                flushPendingLead();
            }

            // Only a final byte belongs to the sequence: any other byte that cut one short, such as a newline,
            // an escape or a character's lead byte, is left to be read, or eating it would join two lines, drop
            // the next sequence or break a character
            const bool hasFinalByte = csiFinalByte(localBuffer[spanEnd]);

            // Only now that a complete sequence is in hand, test whether the
            // first byte is within the usable subset of the allowed value - or
            // not. Doing this any earlier would consume a sequence split across
            // packets without leaving the trailing bytes for the next one.
            if (csiPrivateIntroducerByte(localBuffer[spanStart])) {
                // Oh dear, the CSI parameter string sequence begins with one of
                // the reserved characters ('<', '=', '>' or '?') which we
                // can/do not handle
#if defined(DEBUG_CSI_PROCESSING)
                qDebug().noquote().nospace() << "TBuffer::translateToPlainText(...) INFO - detected a private/reserved CSI sequence beginning with \"CSI"
                                             << localBuffer.substr(spanStart, spanEnd - spanStart).c_str() << "\" which Mudlet cannot interpret.";
#endif
                localBufferPosition += spanEnd - spanStart + (hasFinalByte ? 1 : 0);
                mGotCSI = false;
                // Go around while loop again:
                continue;
            }

            // The final byte, in the (ASCII) range '@' to '~', is what
            // determines what on earth the CSI is for; the end of that range,
            // 'p' to '~', is for "private" or "experimental" use.

            if (hasIntermediateBytes && hasFinalByte) {
                // We do not handle any sequences with intermediate bytes, so
                // report it and skip it along with its final byte - which the
                // general step at the end of this block does
                if (speculationStops()) {
                    return;
                }
                qDebug().noquote().nospace() << "TBuffer::translateToPlainText(...) INFO - detected a CSI sequence with an 'intermediate' byte ('" << localBuffer[parametersEnd]
                                             << "') and a 'final' byte ('" << localBuffer[spanEnd] << "') which Mudlet cannot interpret.";
            } else if (hasFinalByte) {
                // We have a valid CSI sequence - but is it one we handle?
                // We currently only handle the 'm' for SGR and the 'z' for
                // Zuggsoft's MXP protocol:
                const quint8 modeChar = static_cast<unsigned char>(localBuffer[spanEnd]);
                switch (modeChar) {
                case static_cast<quint8>('m'): {
                    // We have a complete SGR sequence:
#if defined(DEBUG_SGR_PROCESSING)
                    qDebug().nospace().noquote() << "    Consider the SGR sequence: \"" << localBuffer.substr(spanStart, spanEnd - spanStart).c_str() << "\"";
#endif
                    // Only non-private parameter bytes get here, each a single UTF-16 unit, so no QString is needed:
                    QVarLengthArray<char16_t, SGR_INLINE_CHARS> sgrChars(spanEnd - spanStart);
                    for (size_t i = spanStart; i < spanEnd; ++i) {
                        sgrChars[i - spanStart] = static_cast<unsigned char>(localBuffer[i]);
                    }
                    decodeSGR(QStringView(sgrChars));
                    if (Q_UNLIKELY(mSpeculationStopped)) {
                        return;
                    }
                } break;

                case static_cast<quint8>('z'):
                    // We have a control sequence for MXP
                    if (speculationStops()) {
                        return;
                    }
#if defined(DEBUG_MXP_PROCESSING)
                    qDebug().nospace().noquote() << "    Consider the MXP control sequence: \"" << localBuffer.substr(localBufferPosition, spanEnd - spanStart).c_str() << "\"";
#endif
                    if (isFromServer && (mpHost->mTelnet.isMXPEnabled() || mpHost->getForceMXPProcessorOn())) {
                        mGotCSI = false;

                        const QString code = QString(localBuffer.substr(localBufferPosition, spanEnd - spanStart).c_str());
                        mpHost->mMxpProcessor.setMode(code);
                    }

                    break;

                case static_cast<quint8>('C'): {
                    // A workaround for the ONE cursor movement command we CAN
                    // emulate - the CUF Cursor forward one:
                    // Needed for mud.durismud.com see forum message topic:
                    // https://forums.mudlet.org/viewtopic.php?f=9&t=22887
                    const int dataLength = spanEnd - spanStart;
                    // fromRawData() does not copy, so the bytes have to outlive temp:
                    // point it into localBuffer rather than at any temporary
                    const QByteArray temp = QByteArray::fromRawData(localBuffer.data() + localBufferPosition, dataLength);
                    bool isOk = false;
                    const int requested = temp.toInt(&isOk);
                    // The count comes from the game, and unbounded, one sequence or a
                    // run of them could ask for gigabytes of spaces. The margin is not
                    // the wrap width: games send lines longer than that and the
                    // spaces have to survive the wrap.
                    constexpr qsizetype rightMargin = 1000;
                    const qsizetype room = std::max<qsizetype>(0, rightMargin - 1 - mMudLine.size());
                    const int spacesNeeded = static_cast<int>(std::min<qsizetype>(requested, room));
                    if (isOk && requested > 0) {
                        // Note: we are using the background color for the
                        // foreground color as well so that we are transparent:
                        const TChar c(mBackGroundColor, mBackGroundColor, computeCurrentAttributeFlags());
                        for (int spaceCount = 0; spaceCount < spacesNeeded; ++spaceCount) {
                            mMudLine.append(QChar::Space);
                            mMudBuffer.append(1, c);
                        }
                        // For debugging:
                        //                        qDebug().noquote().nospace() << "TBuffer::translateToPlainText(...) INFO - CUF (cursor forward) sequence of form CSI" << temp << "C received, converting into " << spacesNeeded << " spaces.";
                    } else {
                        if (speculationStops()) {
                            return;
                        }
                        qDebug().noquote().nospace() << "TBuffer::translateToPlainText(...) INFO - Unhandled sequence of form CSI..." << temp
                                                     << "C received, that is supposed to be a CUF (cursor forward) sequence but doesn't make sense, Mudlet will ignore it.";
                    }

                } break;

                case static_cast<quint8>('J'): {
                    if (speculationStops()) {
                        return;
                    }
                    /*
                     * Also seen in output from mud.durismud.com see 'C' case above:
                     * Is ED 'Erase Display' command and has three variants:
                     * * 0 (or omitted): clear from cursor to end of screen
                     *   - which is a NOP for us!
                     * * 1: clear from cursor to beginning of screen
                     *   - which is a NWIH for us!
                     * * 2: clear entire screen and delete all lines saved in
                     *   scrollback buffer - which is again a NWIH for us...!
                     */
                    const int dataLength = spanEnd - spanStart;
                    // fromRawData() does not copy, so the bytes have to outlive temp:
                    // point it into localBuffer rather than at any temporary
                    const QByteArray temp = QByteArray::fromRawData(localBuffer.data() + localBufferPosition, dataLength);
                    bool isOk = false;
                    const int argValue = temp.toInt(&isOk);
                    if (isOk) {
                        if (argValue >= 0 && argValue < 3) {
                            qDebug().noquote().nospace() << "TBuffer::translateToPlainText(...) INFO - ED (erase in display) sequence of form CSI" << temp
                                                         << "J received,\nrejecting as incompatible with Mudlet.";
                        } else {
                            qDebug().noquote().nospace() << "TBuffer::translateToPlainText(...) INFO - Invalid ED (erase in display) sequence of form CSI" << temp
                                                         << "J received,\nwhich Mudlet will ignore.";
                        }
                    } else {
                        qDebug().noquote().nospace() << "TBuffer::translateToPlainText(...) INFO - Unhandled sequence of form CSI..." << temp
                                                     << "J received, that is supposed to\nbe a ED (erase in display) sequence but it doesn't make sense, Mudlet will ignore it.";
                    }
                } break;

                default: // Unhandled other (valid) CSI final byte sequences will end up here
                    if (speculationStops()) {
                        return;
                    }
                    qDebug().noquote().nospace() << "TBuffer::translateToPlainText(...) INFO - Unhandled sequence of form CSI..." << localBuffer[spanEnd] << " received, Mudlet will ignore it.";

                } // End of switch(modeChar) {}
            } else {
                if (speculationStops()) {
                    return;
                }
                qDebug().noquote().nospace() << "TBuffer::translateToPlainText(...) INFO - detected an invalid CSI sequence beginning with \"CSI"
                                             << localBuffer.substr(spanStart, spanEnd - spanStart).c_str() << " which Mudlet will ignore.";
            } // End of the isAValidFinalByte test

            mGotCSI = false;
            localBufferPosition += spanEnd - spanStart + (hasFinalByte ? 1 : 0);
            // Go around while loop again:
            continue;

        } // End of if (mGotCSI)

        if (mGotOSC) {
            if (speculationStops()) {
                return;
            }
            // Also reached - with mGotString set - whenever the payload is to
            // be consumed but not decoded: a DCS, SOS, PM or APC sequence, or
            // an OSC already truncated by the length cap below.
            // Lookahead and find the end of the sequence, which is whichever
            // comes first of:
            // - ST (String Terminator): ESC followed by '\' (backslash)
            // - BEL (0x07): Common alternative used by xterm and many MUDs
            // - the end of the line it started on. ECMA-48 does allow an <LF>
            //   inside a "command string", but honouring that lets a single
            //   unterminated sequence blacken the rest of the session

            // A "character string" is a sequence of any character except Start
            // of String (SOS) or String Terminator (ST) and the latter is ESC
            // followed by '\\' (a single \ BTW) in the 7-bit code case (the
            // former is encoded as ESC followed by 'X'):
            size_t const spanStart = localBufferPosition;
            size_t spanEnd = spanStart;
            // Looking at spanEnd-1 at the starting position is safe: either
            // the sequence started earlier in this buffer, so the byte behind
            // is its introducer (or, after a trip round the length cap below,
            // more of its payload), or spanStart is 0 and the spanEnd > 0
            // guard keeps the read in bounds. The scan stops short of a flush
            // marker (decodableLength()): counted as payload, it would take a
            // sequence one byte under the cap over it, and the line it came to
            // flush would not be committed.
            while (spanEnd < localBufferDecodableLength && (spanEnd - spanStart) < MAX_OSC_SEQUENCE_LENGTH && localBuffer[spanEnd] != '\x07' && !endsStringSequence(localBuffer[spanEnd])
                   && !((spanEnd > 0 && localBuffer[spanEnd - 1] == '\033') && localBuffer[spanEnd] == '\\')) {
                ++spanEnd;
            }

            // Determine what terminated the loop
            const bool foundBEL = (spanEnd < localBufferLength && localBuffer[spanEnd] == '\x07');
            const bool foundST = (spanEnd < localBufferLength && spanEnd > 0 && localBuffer[spanEnd - 1] == '\033' && localBuffer[spanEnd] == '\\');
            const bool foundLineEnding = (spanEnd < localBufferLength && endsStringSequence(localBuffer[spanEnd]));
            const bool exceededLength = ((spanEnd - spanStart) >= MAX_OSC_SEQUENCE_LENGTH);

            if (foundBEL) {
                // BEL terminator - sequence content excludes the BEL
                if (!mGotString) {
                    decodeOSC(QString(localBuffer.substr(spanStart, spanEnd - spanStart).c_str()));
                }
                mGotOSC = false;
                mGotString = false;
                localBufferPosition = spanEnd + 1; // Skip past BEL
                continue;
            }

            if (foundST) {
                // ST terminator (ESC \) - sequence content excludes the ESC before backslash
                if (!mGotString) {
                    decodeOSC(QString(localBuffer.substr(spanStart, spanEnd - spanStart - 1).c_str()));
                }
                mGotOSC = false;
                mGotString = false;
                localBufferPosition = spanEnd + 1; // Skip past backslash
                continue;
            }

            if (foundLineEnding) {
                // A stray introducer - a game that emits one would otherwise
                // black out every line that followed it for the rest of the
                // session, so give up on the sequence at the end of the line
                // and leave the line ending itself to be processed as usual:
                warnAboutDiscardedStringSequence(qsl("was not terminated before the end of its line"), localBuffer, spanStart, spanEnd);
                mGotOSC = false;
                mGotString = false;
                localBufferPosition = spanEnd;
                continue;
            }

            if (exceededLength) {
                if (!mGotString) {
                    // An OSC is the only one of these whose payload Mudlet
                    // acts on, so it is the only one that loses anything by
                    // being consumed rather than decoded. A DCS or APC over
                    // the cap is ordinary - a Sixel image or a Kitty graphic
                    // legitimately runs to many times it:
                    warnAboutDiscardedStringSequence(qsl("passed %1 bytes, so its command will be ignored").arg(MAX_OSC_SEQUENCE_LENGTH), localBuffer, spanStart, spanEnd);
                    // An OSC 8 link start ends the open link even when it is dropped, as decodeOSC() does for
                    // one it rejects: a URI too long for the cap is only ever seen here
                    const std::string_view payload = std::string_view(localBuffer).substr(spanStart, spanEnd - spanStart);
                    if (mHyperlinkActive && mpHost && mpHost->mEnableOSC8Hyperlinks && payload.starts_with("8;")) {
                        const size_t uriStart = payload.find(';', 2);
                        // Parameters that run past the cap hide the URI, so it is taken for a link start like any other
                        const std::string_view uri = uriStart == std::string_view::npos ? std::string_view() : payload.substr(uriStart + 1);
                        const std::string_view preset = "preset:";
                        // A URI cut off part way through "preset:" may still be one
                        if (uri.empty() || uri.substr(0, preset.size()) != preset.substr(0, uri.size())) {
                            finaliseActiveHyperlink();
                        }
                    }
                }
                // Stay in the sequence and consume the rest as it arrives, but
                // what is left is no longer the whole payload so it must not
                // reach the OSC decoder when the terminator turns up:
                mGotString = true;
                // Hold on to a trailing ESC so that a String Terminator that
                // straddles this boundary is still recognised:
                localBufferPosition = (localBuffer[spanEnd - 1] == '\033') ? spanEnd - 1 : spanEnd;
                continue;
            }

            // This is safe because we're under the length limit. The only
            // carriage returns that reach here are the ones cTelnet injects to
            // flush a line that is still arriving, and they are always the
            // last byte of the chunk that carried them: drop them rather than
            // keep them as payload, or one landing between the ESC and the
            // backslash of a String Terminator would hide that terminator:
            mIncompleteSequenceBytes.clear();
            std::remove_copy(localBuffer.cbegin() + spanStart, localBuffer.cend(), std::back_inserter(mIncompleteSequenceBytes), CHAR_CARRIAGE_RETURN);
            // As for a split CSI, the flush marker still has to commit the text ahead of the sequence - but not
            // inside an open link: this may be its closing OSC 8, and a link split across lines loses its
            // visibility settings (finaliseActiveHyperlink()):
            if (localBufferDecodableLength < localBufferLength && !mHyperlinkActive) {
                size_t markerPosition = localBufferDecodableLength;
                commitLine(CHAR_CARRIAGE_RETURN, markerPosition, isFromServer, false);
            }
            return;
        }

        // We are outside of a CSI or OSC sequence if we get to here:

        // Not for a flush marker (decodableLength()), which a character's bytes may straddle:
        if (Q_UNLIKELY(mPendingLead) && localBufferPosition < localBufferDecodableLength && !doubleByteTrail(mDecoder, static_cast<quint8>(ch))) {
            flushPendingLead();
        }

        bool mxpTakesDecodedCharacter = false;
        if (localBufferPosition >= endOfLiteralEntity && mxpProcessorEnabled()) {
            // MXP rewrites the unit in place, so the worker's offsets stop matching it
            if (Q_UNLIKELY(speculation)) {
                mpIngestPipeline->end(*speculation);
                speculation = nullptr;
                mpVerifiedLine = nullptr;
            }
            if (mpHost->mTelnet.isMXPEnabled() || mpHost->getForceMXPProcessorOn()) {
                if ((ch & 0x80) && encodingLookupTable.isEmpty() && mDecoder != Decoder::Latin1 && mDecoder != Decoder::Ascii && mpHost->mMxpProcessor.readingText()) {
                    // The decoder takes the rest of a multi-byte character without coming back round the
                    // loop, and holds an incomplete one for the next packet, which goes round again
                    mxpTakesDecodedCharacter = true;
                } else if (mpHost->mMxpProcessor.mode() != MXP_MODE_LOCKED) {
                    // The comparison signals to the processor, if custom entities may be resolved
                    // (countermeasure against infinite recursion)
                    TMxpProcessingResult const result = mpHost->mMxpProcessor.processMxpInput(ch, localBufferPosition >= endOfMXPEntity);
                    watchMxpTag(result == HANDLER_INSERT_ENTITY_SYS || result == HANDLER_INSERT_AND_REPROCESS);

                    switch (result) {
                    case HANDLER_NEXT_CHAR:
                        localBufferPosition++;
                        continue;
                    case HANDLER_COMMIT_LINE: // BR tag or &newline;
                        ch = '\n';
                        forcedLineBreak = true;
                        goto COMMIT_LINE;
                    case HANDLER_INSERT_ENTITY_CUST:
                        // custom entity value set with <!EN>, recurse except for other custom entities
                        [[fallthrough]];
                    case HANDLER_INSERT_ENTITY_LIT: {
                        // Unknown entity name like &unknown; push back into buffer for codeset interpretation,
                        // but no MXP parsing.

                        // We replace the already processed text with the entity value into the buffer and restart
                        // processing it for charset encoding but with limited MXP handling.
                        // A CUST value is decoded text, so encode it with the session's encoding
                        // (not toLatin1(), which would flatten non-Latin1 characters to '?') for the
                        // re-decode below. A LIT value is the raw, undecoded entity bytes held as one
                        // Latin1 code unit per byte (see TEntityHandler::handle()), so toLatin1() is
                        // an exact byte passthrough - re-encoding it would double-encode those bytes
                        // and orphan any continuation bytes still ahead in the buffer. Either way the
                        // byte length, not the QString length, is what the offset bookkeeping needs.
                        const QByteArray entityValueBytes =
                                result == HANDLER_INSERT_ENTITY_CUST ? TEncodingHelper::encode(mpHost->mMxpProcessor.getEntityValue(), mEncoding) : mpHost->mMxpProcessor.getEntityValue().toLatin1();
                        size_t valueLength = entityValueBytes.size();
                        localBuffer.replace(0, localBufferPosition + 1, entityValueBytes.constData(), entityValueBytes.size());

                        if (result == HANDLER_INSERT_ENTITY_LIT) {
                            if (localBufferPosition < endOfMXPEntity) {
                                // This is a special case, our unknown entity might actually be a custom one
                                // inside a custom one which we refused to resolve to avoid an endless recursion.
                                // So we carefully adjust the end marker s.t. custom entities are not reenabled
                                // too early
                                endOfMXPEntity -= localBufferPosition + 1 - valueLength;
                                endOfLiteralEntity = valueLength;
                            } else {
                                endOfMXPEntity = valueLength;
                            }
                            endOfLiteralEntity = valueLength;
                        } else {
                            // HANDLER_INSERT_ENTITY_CUST
                            endOfMXPEntity = valueLength;
                            endOfLiteralEntity = 0;
                        }

                        // Now restart the loop to parse the newly inserted text
                        localBufferLength = localBuffer.length();
                        localBufferDecodableLength = decodableLength(localBuffer, localBufferLength, isFromServer);
                        localBufferPosition = 0;
                        continue;
                    }
                    case HANDLER_INSERT_ENTITY_SYS: {
                        // System entities are literal QString / UTF values which we just 'print'
                        // There is no further MXP or Codeset evaluation
                        appendMxpText(mpHost->mMxpProcessor.getEntityValue());
                        // We already handled the input, go to the next character
                        localBufferPosition++;
                        continue;
                    }
                    case HANDLER_INSERT_AND_REPROCESS: {
                        // Insert text like HANDLER_INSERT_ENTITY_SYS, but don't increment position.
                        // Used for error recovery: output the rejected/incomplete tag as literal
                        // text, then reprocess the current character (which may be a newline,
                        // an ANSI escape, or the character after an unrecognized tag name)
                        appendMxpText(mpHost->mMxpProcessor.getEntityValue());
                        // Do NOT increment position - the current character needs to be reprocessed
                        continue;
                    }
                    default:
                        //HANDLER_FALL_THROUGH -> do nothing
                        assert(localBuffer[localBufferPosition] == ch);
                    }
                } else if (mpHost->mMxpProcessor.getMxpTagBuilder().isInsideTag()) {
                    // Mode is LOCKED but we're inside a tag that started in a different mode.
                    // We need to continue feeding characters to the tag builder to complete the tag.
                    TMxpProcessingResult const result = mpHost->mMxpProcessor.processMxpInput(ch, localBufferPosition >= endOfMXPEntity);
                    watchMxpTag(result == HANDLER_INSERT_ENTITY_SYS || result == HANDLER_INSERT_AND_REPROCESS);

                    switch (result) {
                    case HANDLER_NEXT_CHAR:
                        localBufferPosition++;
                        continue;
                    case HANDLER_INSERT_ENTITY_SYS: {
                        // Tag was not handled, output as text
                        appendMxpText(mpHost->mMxpProcessor.getEntityValue());
                        localBufferPosition++;
                        continue;
                    }
                    case HANDLER_INSERT_AND_REPROCESS: {
                        appendMxpText(mpHost->mMxpProcessor.getEntityValue());
                        continue;
                    }
                    default:
                        localBufferPosition++;
                        continue;
                    }
                } else {
                    mpHost->mMxpProcessor.processRawInput(ch);
                }
            }

            if (CHAR_IS_COMMIT_CHAR(ch)) {
                // after a newline (but not a <br>) return to default mode
                // BUT only if we're not in the middle of parsing a tag (tags can span lines)
                if (!mpHost->mMxpProcessor.getMxpTagBuilder().isInsideTag()) {
                    // Any line end the game sends but cTelnet's flush marker uses up a <NOBR>; only a newline is ignored
                    const bool noBreak = isFromServer && ch != CHAR_CARRIAGE_RETURN && mpHost->mMxpProcessor.takeIgnoredNewline();
                    const bool ignoreNewline = noBreak && ch == CHAR_NEW_LINE;
                    // The line still ends for the line modes, so a secure line cannot run on into the next one
                    mpHost->mMxpProcessor.resetToDefaultMode(!ignoreNewline);
                    if (ignoreNewline) {
                        localBufferPosition++;
                        continue;
                    }
                }
            }
        }

    COMMIT_LINE:
        if (commitLine(ch, localBufferPosition, isFromServer, forcedLineBreak)) {
            if (Q_UNLIKELY(speculation)) {
                replaySpeculatedLines(*speculation, localBufferPosition, isFromServer);
            } else if (Q_UNLIKELY(mSpeculationStopped)) {
                return;
            }
            continue;
        }
        // PLACEMARKER: Incoming text decoding
        // Used to double up the TChars for Utf-8 byte sequences that produce
        // a surrogate pair (non-BMP):
        bool isTwoTCharsNeeded = false;
        // A decoder ran out mid-sequence and stored its bytes for the next chunk:
        bool heldIncompleteSequence = false;
        // The byte just decoded was the trail of a character whose lead byte is in mPendingLead:
        bool completesSplitCharacter = false;
        const size_t charStart = localBufferPosition;

        if (!encodingLookupTable.isEmpty()) {
            auto index = static_cast<quint8>(ch);
            if (index < 128) {
                mMudLine.append(QChar::fromLatin1(ch));
            } else {
                mMudLine.append(encodingLookupTable.at(index - 128));
            }
        } else if (mDecoder == Decoder::Latin1) {
            mMudLine.append(QChar::fromLatin1(ch));
        } else if (mDecoder == Decoder::Utf8) {
            heldIncompleteSequence = !processUtf8Sequence(localBuffer, isFromServer, localBufferDecodableLength, localBufferPosition, isTwoTCharsNeeded);
        } else if (mDecoder != Decoder::Ascii) {
            if (Q_UNLIKELY(mPendingLead)) {
                // Anything but a trail byte flushed the lead before getting here
                const std::string pair{mPendingLead, ch};
                size_t pairPosition = 0;
                processDoubleByteSequence(pair, isFromServer, pair.size(), pairPosition, isTwoTCharsNeeded);
                mPendingLead = 0;
                completesSplitCharacter = true;
            } else if (Q_UNLIKELY(localBufferPosition + 1 < localBufferDecodableLength && localBuffer[localBufferPosition + 1] == '\033') && doubleByteLead(mDecoder, static_cast<quint8>(ch))) {
                // Some games restyle the right half of a character between its
                // two bytes; hold the lead byte and let the SGR be parsed as usual:
                mPendingLead = ch;
                mPendingLeadFormat = TChar((!mIsDefaultColor && mBold) ? mForeGroundColorLight : mForeGroundColor, mBackGroundColor, computeCurrentAttributeFlags());
                if (mxpTakesDecodedCharacter) {
                    mpHost->mMxpProcessor.processRawInput(QByteArrayView(&ch, 1));
                }
                ++localBufferPosition;
                continue;
            } else {
                heldIncompleteSequence = !processDoubleByteSequence(localBuffer, isFromServer, localBufferDecodableLength, localBufferPosition, isTwoTCharsNeeded);
            }
        } else {
            // Default - no encoding case - reject anything that has MS Bit set
            // as that isn't ASCII which is what no encoding specifies!
            if (ch & 0x80) {
                // Was going to ignore this byte, not add a TChar instance
                // either and move on:
                // ++localBufferPosition;
                // continue;
                // but instead insert the "Replacement Character Marker"
                mMudLine.append(QChar::ReplacementCharacter);
            } else {
                mMudLine.append(ch);
            }
        }

        if (mxpTakesDecodedCharacter && !heldIncompleteSequence) {
            mpHost->mMxpProcessor.processRawInput(QByteArrayView(localBuffer.data() + charStart, static_cast<qsizetype>(localBufferPosition - charStart + 1)));
        }

        if (heldIncompleteSequence) {
            // The rest of the sequence is in the next chunk, but a withheld flush marker still has
            // this line to commit, so go round once more for it:
            if (localBufferDecodableLength < localBufferLength) {
                localBufferPosition = localBufferDecodableLength;
                continue;
            }
            return;
        }

        TChar c((!mIsDefaultColor && mBold) ? mForeGroundColorLight : mForeGroundColor, mBackGroundColor, computeCurrentAttributeFlags());
        if (Q_UNLIKELY(completesSplitCharacter)) {
            // Styled before the SGR that came between the bytes, which styles the right half:
            const TChar rightHalf(c);
            c = mPendingLeadFormat;
            c.setRightHalf(rightHalf);
        }

        styleForCurrentLink(c);

        if (isTwoTCharsNeeded) {
            // CHECK: Do we need to duplicate stuff for mMXP_LINK_MODE - yes I think we do:
            mMudBuffer.append(1, c);
            mMudBuffer.append(1, c);
            if (mHyperlinkActive) {
                // Capture the column position when the first character of the hyperlink is added
                if (mCurrentHyperlinkText.isEmpty()) {
                    mCurrentHyperlinkStartColumn = static_cast<int>(mMudBuffer.size()) - 2; // -2 because we just added 2 chars
                }
                mCurrentHyperlinkText += QString(QChar(ch));
                mCurrentHyperlinkText += QString(QChar(ch));
            }
        } else {
            mMudBuffer.append(1, c);
            if (mHyperlinkActive) {
                // Capture the column position when the first character of the hyperlink is added
                if (mCurrentHyperlinkText.isEmpty()) {
                    mCurrentHyperlinkStartColumn = static_cast<int>(mMudBuffer.size()) - 1; // -1 because we just added 1 char
                }
                mCurrentHyperlinkText += QString(QChar(ch));
            } else if (!completesSplitCharacter) {
                // Plain text bytes decode to themselves with the format just computed, so a run takes one
                // append and one fill. Not hyperlink text, built per character. MXP must see every byte,
                // but between tags and entities it only hands them on as content, which it takes a run at once.
                const bool mxpSeesText = mxpProcessorEnabled() && (mpHost->mTelnet.isMXPEnabled() || mpHost->getForceMXPProcessorOn());
                if (!mxpSeesText || (localBufferPosition + 1 >= endOfLiteralEntity && mpHost->mMxpProcessor.mode() != MXP_MODE_LOCKED && mpHost->mMxpProcessor.readingText())) {
                    size_t runEnd = localBufferPosition + 1;
                    const char* const bytes = localBuffer.data();
                    if (mxpSeesText) {
                        while (runEnd + 8 <= localBufferLength && eightPlainMxpTextBytes(bytes + runEnd)) {
                            runEnd += 8;
                        }
                        while (runEnd < localBufferLength && plainMxpTextByte(bytes[runEnd])) {
                            ++runEnd;
                        }
                    } else {
                        while (runEnd + 8 <= localBufferLength && eightPrintableAsciiBytes(bytes + runEnd)) {
                            runEnd += 8;
                        }
                        while (runEnd < localBufferLength && bulkCopyableTextByte(bytes[runEnd])) {
                            ++runEnd;
                        }
                    }
                    const size_t runLength = runEnd - (localBufferPosition + 1);
                    if (runLength) {
                        if (Q_UNLIKELY(mpSpeculationSink) && speculatedLineTooLong(runLength)) {
                            return;
                        }
                        if (mxpSeesText) {
                            mpHost->mMxpProcessor.processRawInput(QByteArrayView(bytes + localBufferPosition + 1, static_cast<qsizetype>(runLength)));
                        }
                        mMudLine.append(QLatin1StringView(bytes + localBufferPosition + 1, static_cast<qsizetype>(runLength)));
                        mMudBuffer.append(runLength, c);
                        localBufferPosition = runEnd - 1;
                    }
                }
            }
        }

        if (Q_UNLIKELY(mpSpeculationSink) && speculatedLineTooLong(0)) {
            return;
        }
        ++localBufferPosition;
    }
}

TBuffer::ParseState TBuffer::parseState() const
{
    ParseState state;
    state.foreground = mForeGroundColor;
    state.foregroundLight = mForeGroundColorLight;
    state.background = mBackGroundColor;
    state.foregroundAnsiIndex = mForeGroundAnsiIndex;
    state.backgroundAnsiIndex = mBackGroundAnsiIndex;
    state.pendingLeadFormat = mPendingLeadFormat;
    state.incompleteSequenceBytes = mIncompleteSequenceBytes;
    state.decoder = mDecoder;
    state.pendingLead = mPendingLead;
    state.altFont = mAltFont;
    state.gotEsc = mGotESC;
    state.gotEscCharset = mGotEscCharset;
    state.gotCsi = mGotCSI;
    state.gotOsc = mGotOSC;
    state.gotString = mGotString;
    state.isDefaultColor = mIsDefaultColor;
    state.bold = mBold;
    state.boldAsked = mBoldAsked;
    state.italics = mItalics;
    state.overline = mOverline;
    state.reverse = mReverse;
    state.strikeOut = mStrikeOut;
    state.underline = mUnderline;
    state.underlineWavy = mUnderlineWavy;
    state.underlineDotted = mUnderlineDotted;
    state.underlineDashed = mUnderlineDashed;
    state.blink = mBlink;
    state.fastBlink = mFastBlink;
    state.concealed = mConcealed;
    state.hyperlinkActive = mHyperlinkActive;
    return state;
}

bool TBuffer::parseStateIs(const ParseState& state) const
{
    return mGotESC == state.gotEsc && mGotEscCharset == state.gotEscCharset && mGotCSI == state.gotCsi && mGotOSC == state.gotOsc && mGotString == state.gotString
           && mIsDefaultColor == state.isDefaultColor && mBold == state.bold && mItalics == state.italics && mOverline == state.overline && mReverse == state.reverse && mStrikeOut == state.strikeOut
           && mUnderline == state.underline && mUnderlineWavy == state.underlineWavy && mUnderlineDotted == state.underlineDotted && mUnderlineDashed == state.underlineDashed && mBlink == state.blink
           && mFastBlink == state.fastBlink && mConcealed == state.concealed && mHyperlinkActive == state.hyperlinkActive && mAltFont == state.altFont && mPendingLead == state.pendingLead
           && mDecoder == state.decoder && mIncompleteSequenceBytes == state.incompleteSequenceBytes && mForeGroundColor == state.foreground && mForeGroundColorLight == state.foregroundLight
           && mBackGroundColor == state.background && mForeGroundAnsiIndex == state.foregroundAnsiIndex && mBackGroundAnsiIndex == state.backgroundAnsiIndex
           && mPendingLeadFormat == state.pendingLeadFormat && mBoldAsked == state.boldAsked;
}

void TBuffer::setParseState(const ParseState& state)
{
    mForeGroundColor = state.foreground;
    mForeGroundColorLight = state.foregroundLight;
    mBackGroundColor = state.background;
    mForeGroundAnsiIndex = state.foregroundAnsiIndex;
    mBackGroundAnsiIndex = state.backgroundAnsiIndex;
    mPendingLeadFormat = state.pendingLeadFormat;
    mIncompleteSequenceBytes = state.incompleteSequenceBytes;
    mDecoder = state.decoder;
    mPendingLead = state.pendingLead;
    mAltFont = state.altFont;
    mGotESC = state.gotEsc;
    mGotEscCharset = state.gotEscCharset;
    mGotCSI = state.gotCsi;
    mGotOSC = state.gotOsc;
    mGotString = state.gotString;
    mIsDefaultColor = state.isDefaultColor;
    mBold = state.bold;
    mBoldAsked = state.boldAsked;
    mItalics = state.italics;
    mOverline = state.overline;
    mReverse = state.reverse;
    mStrikeOut = state.strikeOut;
    mUnderline = state.underline;
    mUnderlineWavy = state.underlineWavy;
    mUnderlineDotted = state.underlineDotted;
    mUnderlineDashed = state.underlineDashed;
    mBlink = state.blink;
    mFastBlink = state.fastBlink;
    mConcealed = state.concealed;
    mHyperlinkActive = state.hyperlinkActive;
}

TBuffer::ParseConfig TBuffer::parseConfig() const
{
    Host* pHost = mpHost;
    ParseConfig config;
    config.hostForeground = pHost->mFgColor;
    config.hostBackground = pHost->mBgColor;
    config.colourGeneration = mColourGeneration;
    config.haveColorSpaceId = pHost->getHaveColorSpaceId();
    config.mxpBold = pHost->mMxpClient.bold();
    config.mxpItalic = pHost->mMxpClient.italic();
    config.mxpUnderline = pHost->mMxpClient.underline();
    config.mxpStrikeOut = pHost->mMxpClient.strikeOut();
    config.mxpColourOrLink = pHost->mMxpClient.isInLinkMode() || pHost->mMxpClient.hasFgColor() || pHost->mMxpClient.hasBgColor();
    return config;
}

bool TBuffer::parseConfigIs(const ParseConfig& config) const
{
    Host* pHost = mpHost;
    return config.colourGeneration == mColourGeneration && !pHost->mMxpProcessor.isEnabled() && config.haveColorSpaceId == pHost->getHaveColorSpaceId() && config.mxpBold == pHost->mMxpClient.bold()
           && config.mxpItalic == pHost->mMxpClient.italic() && config.mxpUnderline == pHost->mMxpClient.underline() && config.mxpStrikeOut == pHost->mMxpClient.strikeOut()
           && config.hostForeground == pHost->mFgColor && config.hostBackground == pHost->mBgColor
           && config.mxpColourOrLink == (pHost->mMxpClient.isInLinkMode() || pHost->mMxpClient.hasFgColor() || pHost->mMxpClient.hasBgColor());
}

quint64 TBuffer::linesParsedAhead() const
{
    return mpIngestPipeline ? mpIngestPipeline->replayedLines() : 0;
}

bool TBuffer::speculationEligible() const
{
    if (!TIngestPipeline::enabled() || mpParseConfig || mpSpeculationSink || !mpModel) {
        return false;
    }
    if (mDecoder != Decoder::Utf8 && mDecoder != Decoder::Latin1 && mDecoder != Decoder::Ascii) {
        return false;
    }
    const TMxpMudlet& mxpClient = mpHost->mMxpClient;
    if (mpMarkdown && mpHost->mEnableMarkdown && (mpMarkdown->mOn || mpMarkdown->mLineInMarkdown || mpMarkdown->mOpenMessage)) {
        return false;
    }
    return !mGotOSC && !mHyperlinkActive && !mpHost->mMxpProcessor.isEnabled() && !mxpClient.isInLinkMode() && !mxpClient.hasFgColor() && !mxpClient.hasBgColor();
}

// No arena could take the line, so stop before it grows further: what the worker frees, its thread's heap keeps
bool TBuffer::speculatedLineTooLong(const size_t moreChars)
{
    if (static_cast<size_t>(mMudLine.size()) + moreChars <= TIngestJob::csmMaxTextChars && (mMudBuffer.uniform() || mMudBuffer.size() + moreChars <= TIngestJob::csmMaxFormatChars)) {
        return false;
    }
    mpSpeculationSink->mResumeFrom = mSpeculatedLineStart + 1;
    mSpeculationStopped = true;
    return true;
}

bool TBuffer::recordSpeculatedLine(const char ch, size_t& localBufferPosition, const bool forcedLineBreak)
{
    TIngestJob& job = *mpSpeculationSink;
    const int index = job.mReady.load(std::memory_order_relaxed);
    const size_t textLength = static_cast<size_t>(mMudLine.size());
    const bool uniform = mMudBuffer.uniform() || mMudBuffer.empty();
    const size_t formatLength = mMudBuffer.size();
    if (job.mCancel.load(std::memory_order_relaxed)) {
        mSpeculationStopped = true;
        ++localBufferPosition;
        return true;
    }
    if (static_cast<size_t>(index) >= job.mLines.size() || job.mTextUsed + textLength > job.mText.size() || (!uniform && job.mFormatUsed + formatLength > job.mFormats.size())) {
        // A line too long for the arenas on its own is left to main, or the job would be queued for it again and again
        job.mResumeFrom = index ? mSpeculatedLineStart : mSpeculatedLineStart + 1;
        mSpeculationStopped = true;
        ++localBufferPosition;
        return true;
    }
    TSpeculatedLine& line = job.mLines[static_cast<size_t>(index)];
    line.start = mSpeculatedLineStart;
    line.end = localBufferPosition;
    line.commitChar = ch;
    line.forcedLineBreak = forcedLineBreak;
    line.textOffset = static_cast<quint32>(job.mTextUsed);
    line.textLength = static_cast<quint32>(textLength);
    std::copy_n(mMudLine.constData(), textLength, job.mText.data() + job.mTextUsed);
    job.mTextUsed += textLength;
    line.uniform = uniform;
    line.formatLength = static_cast<quint32>(formatLength);
    if (uniform) {
        if (formatLength) {
            line.uniformFormat = mMudBuffer.front();
        }
    } else {
        line.formatOffset = static_cast<quint32>(job.mFormatUsed);
        std::copy(mMudBuffer.begin(), mMudBuffer.end(), job.mFormats.begin() + static_cast<std::ptrdiff_t>(job.mFormatUsed));
        job.mFormatUsed += formatLength;
    }
    mMudLine.resize(0);
    mMudBuffer.clear();
    line.stateAtCommit = parseState();
    job.mReady.store(index + 1, std::memory_order_release);
    ++localBufferPosition;
    mSpeculatedLineStart = localBufferPosition;
    return true;
}

namespace {
TLineFormat speculatedLineFormat(const TIngestJob& job, const TSpeculatedLine& line)
{
    TLineFormat format;
    if (line.uniform) {
        format.append(line.formatLength, line.uniformFormat);
    } else {
        const auto first = job.mFormats.cbegin() + line.formatOffset;
        format.expand().assign(first, first + line.formatLength);
    }
    return format;
}

QStringView speculatedLineText(const TIngestJob& job, const TSpeculatedLine& line)
{
    return QStringView(job.mText.data() + line.textOffset, static_cast<qsizetype>(line.textLength));
}
} // namespace

void TBuffer::verifySpeculatedLine(const TSpeculatedLine& line, const char ch, const size_t localBufferPosition, const bool forcedLineBreak) const
{
    const TIngestJob& job = *mpActiveSpeculation;
    const TLineFormat format = speculatedLineFormat(job, line);
    bool same = line.end == localBufferPosition && line.commitChar == ch && line.forcedLineBreak == forcedLineBreak && speculatedLineText(job, line) == mMudLine && format.size() == mMudBuffer.size()
                && parseStateIs(line.stateAtCommit);
    for (size_t i = 0; same && i < mMudBuffer.size(); ++i) {
        same = format[i] == mMudBuffer[i];
    }
    if (!same) {
        qWarning().noquote() << "TBuffer ingest worker MISMATCH on line:" << mMudLine << "- the worker's:" << speculatedLineText(job, line);
    }
}

void TBuffer::replaySpeculatedLines(TIngestJob& job, size_t& localBufferPosition, const bool isFromServer)
{
    for (;;) {
        const int ready = job.mReady.load(std::memory_order_acquire);
        while (job.mNext < ready && job.mLines[static_cast<size_t>(job.mNext)].start < localBufferPosition) {
            ++job.mNext;
        }
        if (job.mNext >= ready) {
            if (mpIngestPipeline->resume(*this, job, localBufferPosition) || mpIngestPipeline->awaitLines(job, ready)) {
                continue;
            }
            return;
        }
        const TSpeculatedLine& line = job.mLines[static_cast<size_t>(job.mNext)];
        const ParseState& stateBefore = job.mNext ? job.mLines[static_cast<size_t>(job.mNext - 1)].stateAtCommit : job.mStartState;
        if (line.start != localBufferPosition || !mMudLine.isEmpty() || !mMudBuffer.empty() || !parseStateIs(stateBefore) || !parseConfigIs(job.mConfig)) {
            return;
        }
        ++job.mNext;
        if (Q_UNLIKELY(TIngestPipeline::verifying())) {
            mpVerifiedLine = &line;
            return;
        }
        mpIngestPipeline->noteReplayed();
        setParseState(line.stateAtCommit);
        size_t commitPosition = line.end;
        Host* pHost = mpHost;
        if (mServerWrapPendingLine.isEmpty() && !mHyperlinkActive && !pHost->mMxpFrameManager.hasActiveDestination()
            && !(pHost->mUndoServerWrap && isFromServer && line.commitChar == '\n' && !line.forcedLineBreak && line.textLength)) {
            // What commitLine() reduces to here, without copying the line through the accumulators
            commitLineData(line.textLength ? speculatedLineText(job, line).toString() : QString(), speculatedLineFormat(job, line), line.commitChar);
            ++commitPosition;
        } else {
            mMudLine.append(speculatedLineText(job, line));
            mMudBuffer = speculatedLineFormat(job, line);
            commitLine(line.commitChar, commitPosition, isFromServer, line.forcedLineBreak);
        }
        localBufferPosition = commitPosition;
    }
}

void TBuffer::flushPendingDestinationContent()
{
    if (!mpHost || mMudLine.isEmpty()) {
        return;
    }

    if (mpHost->mMxpFrameManager.hasActiveDestination()) {
        if (TPrintSink* destSink = mpHost->mMxpFrameManager.currentDestinationSink()) {
            destSink->printFormatted(mMudLine, mMudBuffer.expand(), mLinkStore);
            mMudLine.clear();
            mMudBuffer.clear();
        }
    }
}

void TBuffer::resetCurrentTextFormat()
{
    if (!mpHost) {
        return;
    }

    // Reset to default colors and attributes - equivalent to SGR 0
    mIsDefaultColor = true;
    mForeGroundColor = mpHost->mFgColor;
    mForeGroundColorLight = mpHost->mFgColor;
    mBackGroundColor = mpHost->mBgColor;
    mForeGroundAnsiIndex = csmHostColorIndex;
    mBackGroundAnsiIndex = csmHostColorIndex;
    mBold = false;
    mBoldAsked = false;
    mItalics = false;
    mOverline = false;
    mReverse = false;
    mStrikeOut = false;
    mUnderline = false;
    mUnderlineWavy = false;
    mUnderlineDotted = false;
    mUnderlineDashed = false;
    mBlink = false;
    mFastBlink = false;
    mConcealed = false;
    mAltFont = 0;
}

bool TBuffer::commitLine(char ch, size_t& localBufferPosition, const bool isFromServer, const bool forcedLineBreak)
{
    if (!CHAR_IS_COMMIT_CHAR(ch)) {
        return false;
    }
    if (Q_UNLIKELY(mpSpeculationSink)) {
        return recordSpeculatedLine(ch, localBufferPosition, forcedLineBreak);
    }
    if (Q_UNLIKELY(mpVerifiedLine)) {
        verifySpeculatedLine(*std::exchange(mpVerifiedLine, nullptr), ch, localBufferPosition, forcedLineBreak);
    }

    // DE: MUD Zeilen werden immer am Zeilenanfang geschrieben
    // EN: MUD lines are always written at the beginning of the line

    // FIXME: This is the point where we should renormalise the new text
    // data - of course there is the theoretical chance that the new
    // text would alter the prior contents but as that is on a separate
    // line there should not be any changes to text before a line feed
    // which sort of seems to be implied by the current value of ch:

    // Check if there's an active MXP DEST - route to destination frame
    if (mpHost->mMxpFrameManager.hasActiveDestination()) {
        if (TPrintSink* destSink = mpHost->mMxpFrameManager.currentDestinationSink()) {
            flushPendingServerWrapJoin(endsStringSequence(ch) || mMudLine.isEmpty());
            if (mHyperlinkActive) {
                if (endsStringSequence(ch) && !mCurrentHyperlinkText.isEmpty()) {
                    finaliseActiveHyperlink();
                } else {
                    carryActiveHyperlinkPastFlush(mMudLine, mMudBuffer);
                }
            }
            if (!mMudLine.isEmpty()) {
                destSink->printFormatted(mMudLine, mMudBuffer.expand(), mLinkStore);
            }
            mMudLine.clear();
            mMudBuffer.clear();
            ++localBufferPosition;
            // Skip creating lines in main console while destination is active
            return true;
        }
    }

    // A Markdown line is a whole line as the game sent it, so it is never held to be joined
    const bool markdownLine = markdownLineUnderWay();
    if (mpHost->mUndoServerWrap && isFromServer && ch == '\n' && !forcedLineBreak && !mMudLine.isEmpty() && !markdownLine) {
        // The game wraps its own output and this is a genuine newline from
        // it: a segment that runs right up to the game's wrap column is
        // probably not a whole line, so hold it back and join its
        // continuation on instead of committing it. Everything else -
        // prompts ('\xff' from GA/EOR), timer-flushed fragments ('\r'),
        // MXP <br> breaks and blank lines - is a real line boundary.
        const bool proseSegment = looksLikeWrappedProse(mMudLine);
        if (!mServerWrapPendingLine.isEmpty()) {
            // A held segment was only wrapped if what follows continues it:
            // prose rather than art, not a list entry, indented by no more
            // than the single space some games move the break to instead of
            // swallowing it, not opening with the words the held segment
            // opened with, and opening with a word that would not have fitted
            // on the line above. Anything else means the held line was
            // complete after all:
            const bool deeplyIndented = mMudLine.at(0).isSpace() && mMudLine.size() > 1 && mMudLine.at(1).isSpace();
            if (deeplyIndented || !proseSegment || startsWithListMarker(mMudLine) || continuationRepeatsSegmentOpening() || pendingLineHadRoomForNextWord()) {
                flushPendingServerWrapJoin();
            }
        }
        // Deliberately judged before the pending line is joined on: ending at
        // the game's wrap column is a property of the segment as the game
        // sent it, not of the longer joined line. A segment that finished a
        // sentence there is not held at all, see
        // segmentEndsSettledSentence().
        const bool segmentLooksWrapped = endsAtServerWrapColumn() && proseSegment && !segmentEndsSettledSentence(mMudLine);
        const qsizetype segmentLength = mMudLine.size();
        const QString segmentStart = segmentLooksWrapped ? mMudLine.left(csmServerWrapSegmentStartChars) : QString();
        joinPendingServerWrapOntoCurrent();
        if (segmentLooksWrapped && mMudLine.size() <= csmServerWrapMaxJoinedLength) {
            mServerWrapPendingLine.swap(mMudLine);
            mServerWrapPendingBuffer.swap(mMudBuffer);
            mServerWrapPendingSegmentLength = segmentLength;
            mServerWrapPendingSegmentStart = segmentStart;
            mCurrentHyperlinkStartsAfterHeldText = mHyperlinkActive && mCurrentHyperlinkText.isEmpty();
            if (mpModel) {
                emit mpModel->mNotifier.serverWrapLineHeld();
            }
            ++localBufferPosition;
            return true;
        }
    } else {
        // Any other kind of line ending means held text was a complete line
        // after all - commit it on its own first. The held text ended at the
        // game's own newline, so a link begun in it ends with it too - unless
        // the flush marker came part way through text that continues it.
        flushPendingServerWrapJoin(endsStringSequence(ch) || mMudLine.isEmpty());
    }

    // End any hyperlink the game left open. OSC 8 lets a link span lines, but a
    // send: link runs a command, so an unclosed one would make all later output
    // clickable. Not on Mudlet's own flush marker, which only means the rest of
    // the line has not arrived yet (endsStringSequence()), and not above, where
    // a line held back for joining returns: the link carries on into the rest.
    // Nor before the link has any text: one opened just before a line break is
    // for the line after it.
    if (mHyperlinkActive) {
        // The Markdown standard carries an open OSC 8 link across lines, as color is, and past its message's end
        mHyperlinkEnteredMarkdown = mHyperlinkEnteredMarkdown || markdownLine;
        if (endsStringSequence(ch) && !mCurrentHyperlinkText.isEmpty() && !mHyperlinkEnteredMarkdown) {
            finaliseActiveHyperlink();
        } else if (markdownLine && mCurrentHyperlinkLinkId > 0 && mCurrentHyperlinkStyling.isSpoiler) {
            // Masked once Markdown has taken its markers and spaces out of the line, which would take masked text with them
            mMarkdownLinkLooks.insert(mCurrentHyperlinkLinkId, {mCurrentHyperlinkStyling, false});
            mCurrentHyperlinkStartColumn = 0;
        } else {
            carryActiveHyperlinkPastFlush(mMudLine, mMudBuffer);
        }
        // Only whether a carried link has text yet is read, and one carried from line to line would gather all of it
        if (mHyperlinkActive && mHyperlinkEnteredMarkdown && mCurrentHyperlinkText.size() > 1) {
            mCurrentHyperlinkText.truncate(1);
        }
    }

    // Copy out and clear rather than swap: the accumulators keep their allocation (regrowing costs more than
    // the copy) and stored lines are exactly sized, not worst-case; past csmMaxRetainedLineCapacity the
    // accumulator is released instead. Emptied before the commit so nested passes from commitLineData() can
    // use them.
    QString line;
    if (!mMudLine.isEmpty()) {
        line = QString(mMudLine.constData(), mMudLine.size());
        mMudLine.resize(0);
    }
    TLineFormat chars(mMudBuffer);
    mMudBuffer.clear();
    if (static_cast<size_t>(mMudLine.capacity()) > csmMaxRetainedLineCapacity) {
        QString().swap(mMudLine);
    }
    if (mMudBuffer.capacity() > csmMaxRetainedLineCapacity) {
        TLineFormat().swap(mMudBuffer);
    }
    if (Q_UNLIKELY(mpMarkdown) && isFromServer && commitMarkdownLine(line, chars, ch)) {
        ++localBufferPosition;
        return true;
    }
    // A prompt, or a line Markdown was turned off under, is committed as sent: links whose looks waited for the line to
    // be read as Markdown take them here
    QList<PlacedLink> placements;
    if (Q_UNLIKELY(!mMarkdownLinkLooks.isEmpty())) {
        applyWaitingLinkLooks(line, chars);
        placements = std::exchange(mMarkdownLinksToPlace, {});
        hideLinksKeptWhole(line, placements);
    }
    commitLineData(std::move(line), std::move(chars), ch);
    if (Q_UNLIKELY(!placements.isEmpty())) {
        placeMarkdownLinks(std::move(placements));
    }
    ++localBufferPosition;
    return true;
}

void TBuffer::commitLineData(QString line, TLineFormat chars, const char ch, const quint32 markdownBlockId)
{
    // An empty '\r' commit, such as the posting timer's flush, ends no line of text: drop it before the
    // blank-line setting below can turn it into a line of one space
    if (line.isEmpty() && ch == '\r') {
        return;
    }
    // A GA or EOR with no text since the last line ending; decided before the blank-line setting fills the line
    const bool emptyPrompt = line.isEmpty() && ch == '\xff';
    // Qt struggles to report blank lines on Windows to screen readers, this is a workaround
    // https://bugreports.qt.io/browse/QTBUG-105035
    if (Q_UNLIKELY(line.isEmpty())) {
        if (mpHost->mBlankLineBehaviour == Host::BlankLineBehaviour::Hide) {
            return;
        } else if (mpHost->mBlankLineBehaviour == Host::BlankLineBehaviour::ReplaceWithSpace) { // NOLINT(readability-else-after-return)
            // Note: we are using the background color for the
            // foreground color as well so that we are transparent:
            const TChar c(mBackGroundColor, mBackGroundColor, computeCurrentAttributeFlags());
            line.append(QChar::Space);
            chars.append(1, c);
        }
    }

    if (static_cast<size_t>(line.size()) != chars.size()) {
        qWarning() << "TBuffer::translateToPlainText(...) WARNING: mismatch in new text "
                      "data character and attribute data items!";
    }
    // This line ends text a script left open, which wrapLine() held back from the log for more to come.
    // Inside a pass the enclosing commit's wrap logs it instead, so logging it here would repeat it.
    if (!lineBuffer.isEmpty() && !lineBuffer.back().isEmpty() && mCommitLineIndices.isEmpty()) {
        log(lineBuffer.size() - 1, lineBuffer.size() - 1);
    }
    if (lineBuffer.isEmpty()) {
        appendEmptyLine();
    }
    // Kept so that an empty prompt nothing is written into can put the buffer back as it found it
    const QString emptyPromptText = emptyPrompt ? line : QString();
    const bool belowOpenText = !lineBuffer.back().isEmpty();
    const bool fillsPassLine = emptyPrompt && !belowOpenText && triggerPassRunningOn(static_cast<int>(lineBuffer.size()) - 1);
    const qint64 openLineTime = timeBuffer.back();
    if (belowOpenText) {
        if (!line.isEmpty()) {
            lineBuffer << std::move(line);
        } else {
            lineBuffer << QString();
        }
        buffer.push_back(std::move(chars));
        timeBuffer << lineArrivalTime();
        if (ch == '\xff') {
            promptBuffer.append(true);
        } else {
            promptBuffer.append(false);
        }
        wrapGapBuffer.append(0);
        markdownBuffer.append(markdownBlockId);
        if (mLineIdsKept) {
            lineIdBuffer.append(mNextLineId++);
        }
    } else {
        if (!line.isEmpty()) {
            // The last line is empty, so this is the whole of it
            lineBuffer.back() = std::move(line);
        } else {
            lineBuffer.back().append(QString());
        }
        // A commit re-entered from a pass (feedTriggers(), MXP) fills the empty last line, which may be
        // the one the enclosing pass is still running over:
        if (static_cast<int>(buffer.size()) - 1 == mPreTriggerPassLineNumber) {
            mTriggerPassLineTaken = true;
        }
        triggerPassSegmentTaken(static_cast<int>(buffer.size()) - 1);
        materialisePreTriggerPassLine(static_cast<int>(buffer.size()) - 1);
        buffer.back() = std::move(chars);
        timeBuffer.back() = lineArrivalTime();
        if (ch == '\xff') {
            promptBuffer.back() = true;
        } else {
            promptBuffer.back() = false;
        }
        markdownBuffer.back() = markdownBlockId;
    }
    // Every game line passes here (TConsoleModel::print() sees only client output). Mirroring before runTriggers()
    // keeps arrival order, so script output in response follows it, but lines that triggers gag or rewrite
    // are still mirrored as sent; what triggers write into them is held and follows as lines of its own,
    // ahead of any later output. Mirroring at log() below would trade the other way and copy wrapLine()'s
    // fragments instead of the line as sent. An empty prompt carries no text of the game's to copy; what
    // triggers write into it is held as for any line.
    if (Q_UNLIKELY(MudletApp::smMirrorToStdOut) && !emptyPrompt) {
        if (Q_LIKELY(mpModel)) {
            // Read back out of the buffer rather than from line, which every
            // path above has moved from by now
            mpModel->mirrorLineToStdOut(lineBuffer.back());
        } else {
            static bool mirrorWithoutConsoleReported = false;
            if (!mirrorWithoutConsoleReported) {
                mirrorWithoutConsoleReported = true;
                qWarning() << "--mirror: a buffer with no console model is committing lines, which cannot be copied to standard output";
            }
        }
    }
    const int lineIndex = lineBuffer.size() - 1;
    if (auto* pHyperlinkManager = hyperlinkVisibilityManagerOrNull()) {
        pHyperlinkManager->anchorLinksAwaitingTheirLine(lineIndex);
    }
    const bool printedLineEnded = mpModel && mpModel->mPrintedLineEnded;
    const bool passCommittedLines = mpModel && mpModel->mPassCommittedLines;
    const QPoint userCursorBeforePass = mpModel ? mpModel->mUserCursor : QPoint();
    const int engineCursorBeforePass = mpModel ? mpModel->mEngineCursor : 0;
    if (Q_LIKELY(mpModel)) {
        mpModel->endPrintedLine();
        ++mpModel->mLinesCommitted;
        emit mpModel->mNotifier.lineCommitted(lineIndex);
    }
    mCommitLineIndices.append(lineIndex);
    // A line committed from inside a pass (feedTriggers()) can delete, rewrap or trim lines above
    // that pass's line; deleteLines() moves no cursor, so one a script
    // still has on that line is moved with it below
    const int enclosingPassLine = mPreTriggerPassLineNumber;
    const bool userCursorOnEnclosingPassLine = mpModel && enclosingPassLine >= 0 && mpModel->mUserCursor.y() == enclosingPassLine;
    const bool engineCursorOnEnclosingPassLine = mpModel && enclosingPassLine >= 0 && mpModel->mEngineCursor == enclosingPassLine;
    if (!mPendingSelectionStyling.isEmpty() || selectionLinkOpen()) {
        mSelectionStylingFromLine = (mSelectionStylingFromLine < 0) ? lineIndex : std::min(mSelectionStylingFromLine, lineIndex);
    }
    int passLineAfterTriggers = lineIndex;
    // Where the line is once the triggers are done with it, -1 if they deleted it, and its last part if they wrapped it
    int linkLooksLine = lineIndex;
    int linkLooksLastLine = lineIndex;
    int shownFirst = lineIndex;
    int shownLast = lineIndex;
    bool passRan = false;
    bool passLineTaken = false;
    bool printedInPass = false;
    if (!mSkipTriggerProcessing) {
        // Color triggers match the colors as received, so a line recolored earlier in the pass keeps its
        // originals; materialisePreTriggerPassLine() copies them lazily as most lines are never touched.
        // An enclosing pass is about to lose its state to this one, so snapshot its line now - a recolor
        // from inside this pass would aim at this line instead:
        materialisePreTriggerPassLine(mPreTriggerPassLineNumber);
        // Save/restore gives each nested pass its own snapshot; the spare member recycles its allocation:
        TLineFormat savedPassLine;
        savedPassLine.swap(mPreTriggerPassLine);
        if (Q_LIKELY(mpModel)) {
            mpModel->mPassCommittedLines = false;
        }
        mEnclosingTriggerPasses.append(
                {mPreTriggerPassLineNumber, std::exchange(mDetachedTriggerPassLineText, QString()), std::exchange(mTriggerPassLineEdits, {}), mTriggerPassLineLastSegment, mTriggerPassLineTailFrom});
        const int savedPassLineAsCommitted = mTriggerPassLineAsCommitted;
        const bool savedPassSnapshotTaken = mPreTriggerPassSnapshotTaken;
        const PassLineUniformity savedPassLineUniformity = mPreTriggerPassLineUniformity;
        const bool savedPassLineTaken = std::exchange(mTriggerPassLineTaken, false);
        mPreTriggerPassLine.swap(mSpareTriggerPassLine);
        mPreTriggerPassLine.clear();
        mPreTriggerPassSnapshotTaken = false;
        mPreTriggerPassLineNumber = lineIndex;
        mTriggerPassLineLastSegment = lineIndex;
        mTriggerPassLineTailFrom = -1;
        mTriggerPassLineAsCommitted = lineIndex;
        mPreTriggerPassLineUniformity = PassLineUniformity::Unknown;
#ifndef QT_NO_DEBUG
        const quint64 committedColors = colorFingerprint(buffer.back());
#endif
        mpHost->runTriggers(lineIndex);
        if (mSilenceIncomingLines) {
            silenceCurrentTriggerLine();
        }
        // Text printed during the pass clears the flag the commit set
        printedInPass = mpModel && !mpModel->mPrintedLineEnded;
#ifndef QT_NO_DEBUG
        // A write bypassing materialisePreTriggerPassLine() fails silently (color triggers match the
        // recolored text), so catch it here, wherever earlier triggers moved the line to:
        if (!mPreTriggerPassSnapshotTaken && mPreTriggerPassLineNumber >= 0 && mPreTriggerPassLineNumber < static_cast<int>(buffer.size())) {
            Q_ASSERT_X(colorFingerprint(buffer[mPreTriggerPassLineNumber]) == committedColors,
                       "TBuffer::commitLineData",
                       "a trigger recolored the line without going through materialisePreTriggerPassLine()");
        }
#endif
        passLineAfterTriggers = (mPreTriggerPassLineNumber >= 0) ? mPreTriggerPassLineNumber : lineIndex;
        linkLooksLine = std::max(mPreTriggerPassLineNumber, -1);
        linkLooksLastLine = std::max(linkLooksLine, mTriggerPassLineLastSegment);
        // Followed through wraps, which mCommitLineIndices is not
        passRan = true;
        shownFirst = triggerPassSpanFirst(mPreTriggerPassLineNumber, mTriggerPassLineTailFrom);
        shownLast = (shownFirst >= 0) ? std::max(mTriggerPassLineLastSegment, shownFirst) : -1;
        mSpareTriggerPassLine.swap(mPreTriggerPassLine);
        if (mSpareTriggerPassLine.capacity() > csmMaxRetainedLineCapacity) {
            TLineFormat().swap(mSpareTriggerPassLine);
        }
        mPreTriggerPassLine.swap(savedPassLine);
        EnclosingTriggerPass enclosing = mEnclosingTriggerPasses.takeLast();
        mPreTriggerPassLineNumber = enclosing.lineNumber;
        mTriggerPassLineLastSegment = enclosing.lastSegment;
        mTriggerPassLineTailFrom = enclosing.tailFrom;
        mDetachedTriggerPassLineText = std::move(enclosing.detachedText);
        mTriggerPassLineEdits = std::move(enclosing.edits);
        mTriggerPassLineAsCommitted = savedPassLineAsCommitted;
        mPreTriggerPassSnapshotTaken = savedPassSnapshotTaken;
        mPreTriggerPassLineUniformity = savedPassLineUniformity;
        passLineTaken = std::exchange(mTriggerPassLineTaken, savedPassLineTaken);
        // What the pass around this one writes next lands below this line, not on a piece left open in it
        if (Q_LIKELY(mpModel)) {
            mpModel->mPassCommittedLines = !mEnclosingTriggerPasses.isEmpty();
            if (mpModel->mPassCommittedLines) {
                mpModel->endPrintedLine();
            }
        }
    }
    // An empty prompt the triggers wrote nothing into, deleted or put a line below ends no line of text, so it
    // leaves the buffer as it found it: the open line it filled stays open, or the line it added below text a
    // script left open goes again
    const int lastLine = static_cast<int>(lineBuffer.size()) - 1;
    const bool dropEmptyPrompt = emptyPrompt && !fillsPassLine && !passLineTaken && linkLooksLine >= 0 && linkLooksLine == lastLine && linkLooksLastLine == linkLooksLine
                                 && (!belowOpenText || linkLooksLine == lineIndex) && lineBuffer.at(lastLine) == emptyPromptText;
    // An empty prompt is not copied as it arrives, so for one that stays on screen the text left open above it
    // is ended here, and what triggers wrote onto it goes out as its line
    if (emptyPrompt && !dropEmptyPrompt && Q_UNLIKELY(MudletApp::smMirrorToStdOut) && Q_LIKELY(mpModel)) {
        mpModel->mirrorKeptEmptyPrompt((linkLooksLine >= 0 && !passLineTaken && !fillsPassLine) ? linkLooksLine : -1, emptyPromptText);
    }
    if (Q_LIKELY(mpModel) && Q_UNLIKELY(mpModel->mNotifier.lineShownConnected())) {
        const bool shown = (passRan ? shownFirst >= 0 : mCommitLineIndices.last() >= 0) && !passLineTaken && !dropEmptyPrompt;
        emit mpModel->mNotifier.lineShown(shown ? shownFirst : -1, shown ? shownLast : -1);
    }

    // NOTE: it MAY have been clobbered by the trigger engine!
    // Wrapping starts from wherever the triggers left the line. If deleteLine()
    // removed it, 'lineIndex' may now be past the end of the buffer; clamp to the
    // last valid line so that any text inserted via echo() into the preceding
    // line (which may contain embedded '\n' characters from insertInLine) is
    // still wrapped correctly.
    const int lastValidLine = static_cast<int>(lineBuffer.size()) - 1;
    const int wrapStartLine = (lastValidLine >= 0) ? std::min(passLineAfterTriggers, lastValidLine) : 0;
    // Spares wrapLine()'s setup for the usual last line that fits; one with no text or no TChars still goes
    // through, as wrapLine() rebuilds it. The width must not exceed getWrapInfo()'s widthAvailable for mWrapAt.
    const bool fitsAsIs = wrapStartLine == lastValidLine && !lineBuffer.at(wrapStartLine).isEmpty() && !buffer[wrapStartLine].empty()
                          && fitsUnwrapped(lineBuffer.at(wrapStartLine), wrapsFromPreviousLine(wrapStartLine) ? mWrapAt : mWrapAt - clampedWrapIndent(mWrapIndent, mWrapAt), mpHost);
    // The lines below it are those nested commits saved the looks of, which the wrap below rewraps too
    const int linesBelowLinkLooks = lastValidLine - linkLooksLastLine;
    const int addedLines = (fitsAsIs || dropEmptyPrompt) ? 0 : wrapLine(wrapStartLine, mWrapAt, mWrapIndent, mWrapHangingIndent);
    // Not for a line the triggers deleted, nor one a nested commit took over and saved the looks of itself
    if (linkLooksLine >= 0 && linkLooksLine == wrapStartLine && !passLineTaken && !dropEmptyPrompt) {
        saveLinkLooks(linkLooksLine, static_cast<int>(buffer.size()) - 1 - linesBelowLinkLooks);
    }
    // The line feed ended this line, so an empty wrapped line left by the
    // spaces it ended on is where the next line starts, not more of this one
    if (!lineBuffer.isEmpty() && lineBuffer.back().isEmpty() && timeBuffer.back() == csmWrappedLineTimeStamp) {
        timeBuffer.back() = csmNoTimeStamp;
    }

    // Skip logging if a trigger deleted the line that was being committed, or it was an empty prompt that
    // adds none; deleteLines() has already adjusted the deferred logging state
    if (mCommitLineIndices.takeLast() >= 0 && !dropEmptyPrompt) {
        log(lineBuffer.size() - 1, lineBuffer.size() - 1);
    } else {
        logTextAppendedBehindPendingLine();
    }

    if (dropEmptyPrompt) {
        if (belowOpenText) {
            buffer.pop_back();
            lineBuffer.pop_back();
            timeBuffer.pop_back();
            promptBuffer.pop_back();
            wrapGapBuffer.pop_back();
            if (mLineIdsKept) {
                lineIdBuffer.pop_back();
            }
            // A cursor still on the removed line is set back to its place from before the prompt; not clamped, as
            // isPrompt() depends on the cursors being past the end for an enclosing trigger whose own line was deleted
            if (Q_LIKELY(mpModel)) {
                const int lastKeptLine = static_cast<int>(lineBuffer.size()) - 1;
                if (mpModel->mUserCursor.y() > lastKeptLine) {
                    mpModel->mUserCursor = userCursorBeforePass;
                }
                if (mpModel->mEngineCursor > lastKeptLine) {
                    mpModel->mEngineCursor = engineCursorBeforePass;
                }
            }
        } else {
            lineBuffer.back().clear();
            buffer.back().clear();
            timeBuffer.back() = openLineTime;
            promptBuffer.back() = false;
        }
        // What is printed next carries on as it would have without the prompt
        if (Q_LIKELY(mpModel)) {
            mpModel->mPassCommittedLines = passCommittedLines;
            if (!printedInPass) {
                mpModel->mPrintedLineEnded = printedLineEnded;
            }
        }
    }

    // Suppress new empty line IFF echoes already created a new empty line
    // i.e. add newline if no added lines or the lastline isn't empty
    if (!dropEmptyPrompt && (addedLines == 0 || !lineBuffer.back().isEmpty())) {
        buffer.emplace_back();
        lineBuffer.push_back(QString());
        timeBuffer.push_back(csmNoTimeStamp);
        promptBuffer << false;
        wrapGapBuffer.append(0);
        markdownBuffer.append(0);
        if (mLineIdsKept) {
            lineIdBuffer.append(mNextLineId++);
        }
    }

    if (static_cast<int>(buffer.size()) > mLinesLimit) {
        // Whilst we also include a call to TConsole::handleLinesOverflowEvent(...)
        // in all other methods where the following is used (because
        // both need to monitor the number of lines of text in the
        // buffer) the event that the former may be required to
        // generate is NOT used for the TMainConsole case whereas this
        // (translateToPlainText(...)) method is ONLY for that one:
        shrinkBuffer();
    }

    if (mPreTriggerPassLineNumber >= 0) {
        if (userCursorOnEnclosingPassLine) {
            mpModel->mUserCursor.setY(mPreTriggerPassLineNumber);
        }
        if (engineCursorOnEnclosingPassLine) {
            mpModel->mEngineCursor = mPreTriggerPassLineNumber;
        }
    }

    // After shrinkBuffer(), whose sysBufferShrinkEvent handlers also run in trigger mode
    if (Q_UNLIKELY(MudletApp::smMirrorToStdOut) && Q_LIKELY(mpModel)) {
        mpModel->flushMirroredTriggerText();
    }

    applyPendingSelectionStyling();
}

// A line whose length is within csmServerWrapSlack characters below the
// configured column could have been broken there by the game's own word wrap
// (which breaks at the last space that fits, so wrapped segments fall up to a
// word short of the column); pendingLineHadRoomForNextWord() settles whether
// it really was once the continuation is in:
bool TBuffer::endsAtServerWrapColumn() const
{
    const qsizetype width = mpHost->mUndoServerWrapWidth;
    const qsizetype len = mMudLine.size();
    return len <= width && len >= width - csmServerWrapSlack;
}

namespace {
// What the end of a sentence looks like, closing quotes and brackets
// included. The two checks below have to agree on it: one takes a wide
// trailing gap after such a mark as a wrap the game kept the break space of,
// the other refuses to hold a segment that ends on one:
constexpr QStringView SENTENCE_FINALS = u".!?'\")";
} // anonymous namespace

// Word-wrapped prose breaks between words, so a wrapped segment ends in a
// word (or a sentence mark that happened to fall on the wrap column) and
// consists mostly of letters. ASCII art, dividers and table borders - which
// also run right up to the screen width - end in and are full of symbols;
// those must not be glued back together:
bool TBuffer::looksLikeWrappedProse(const QString& line) const
{
    // Some games keep the space they broke the line at rather than
    // swallowing it - but only ever the one, except right after the end of
    // a sentence: games that put two spaces after a full stop keep both
    // when the wrap point lands there. Any longer run of trailing
    // whitespace means padding (or a blank line), which word wrap never
    // produces:
    qsizetype end = line.size();
    while (end > 0 && line.at(end - 1).isSpace()) {
        --end;
    }
    if (end == 0) {
        return false;
    }
    static const QString allowedFinals = qsl(".,;:!?'\")");
    const QChar last = line.at(end - 1);
    const qsizetype trailingSpaces = line.size() - end;
    if (trailingSpaces > 2 || (trailingSpaces == 2 && !SENTENCE_FINALS.contains(last))) {
        return false;
    }
    if (!last.isLetterOrNumber() && !allowedFinals.contains(last)) {
        return false;
    }
    qsizetype letters = 0;
    qsizetype nonSpace = 0;
    for (const QChar& c : line) {
        if (c.isSpace()) {
            continue;
        }
        ++nonSpace;
        if (c.isLetterOrNumber()) {
            ++letters;
        }
    }
    return nonSpace > 0 && letters * 10 >= nonSpace * 6;
}

// Where a game swallows the space it breaks at, a segment that finishes a
// sentence right on the wrap column looks exactly like one the game ended
// there itself - and games end lines on sentences all the time: a room
// description, the exits line below it, the object line below that. Joining
// those runs separate lines into one and breaks triggers anchored to their
// starts. A kept break space is the one piece of evidence
// that settles it, so only a sentence with nothing at all after it is
// refused. What that costs is a genuine wrap landing exactly after a sentence
// staying split, which reads as a break at a sentence boundary - far cheaper
// than the joins it prevents; the closing quotes and brackets in the set take
// a mid-sentence one landing on the column with them, at the same cost and in
// the same direction. The hold decision is the only place this belongs:
// continuations legitimately end sentences, so looksLikeWrappedProse() must
// keep accepting them.
bool TBuffer::segmentEndsSettledSentence(const QString& line)
{
    if (line.isEmpty()) {
        return false;
    }
    return SENTENCE_FINALS.contains(line.back());
}

// A list entry reads exactly like wrapped prose: a sentence that can end
// right at the wrap column. Only its marker tells the list apart from a
// paragraph, so every form accepted here has to be one that word wrap would
// not itself produce at the start of a continuation. The ambiguous ones are
// left out on purpose: a spaced dash opens a continuation whenever the wrap
// lands on it, and a parenthesised number is as often an aside as a label,
// so it is capped like a bare one.
bool TBuffer::startsWithListMarker(const QString& line)
{
    qsizetype start = 0;
    while (start < line.size() && line.at(start).isSpace()) {
        ++start;
    }
    if (start >= line.size()) {
        return false;
    }

    static const QString bullets = qsl("*+•·●◦");
    if (bullets.contains(line.at(start))) {
        return start + 1 < line.size() && line.at(start + 1) == QChar::Space;
    }

    static const QString openers = qsl("[(");
    static const QString closers = qsl("])");
    const qsizetype bracket = openers.indexOf(line.at(start));
    const qsizetype numberStart = (bracket < 0) ? start : start + 1;
    qsizetype numberEnd = numberStart;
    while (numberEnd < line.size() && line.at(numberEnd).isDigit()) {
        ++numberEnd;
    }
    const qsizetype digits = numberEnd - numberStart;
    if (!digits || numberEnd >= line.size()) {
        return false;
    }
    const bool numberFitsAList = digits <= csmMaxListNumberDigits || line.at(start) == QChar('[');
    const bool closed = (bracket >= 0) ? line.at(numberEnd) == closers.at(bracket) : (line.at(numberEnd) == QChar('.') || line.at(numberEnd) == QChar(')'));
    return numberFitsAList && closed && numberEnd + 1 < line.size() && line.at(numberEnd + 1) == QChar::Space;
}

// Word wrap breaks a line for one reason only: the next word did not fit. So
// a continuation whose first word would have gone on the game line above it
// is not a continuation at all - the game ended that line itself. Without
// this two sentences that each stop short of the wrap column read exactly
// like one wrapped paragraph. Only clear room counts, see
// csmServerWrapFitTolerance.
bool TBuffer::pendingLineHadRoomForNextWord() const
{
    // Measured against the last game line joined into the held text rather
    // than the held text itself, which by then may be a whole paragraph:
    qsizetype trailingSpaces = 0;
    while (trailingSpaces < mServerWrapPendingLine.size() && mServerWrapPendingLine.at(mServerWrapPendingLine.size() - trailingSpaces - 1).isSpace()) {
        ++trailingSpaces;
    }
    const qsizetype heldEnd = mServerWrapPendingSegmentLength - trailingSpaces;
    qsizetype wordStart = 0;
    while (wordStart < mMudLine.size() && mMudLine.at(wordStart).isSpace()) {
        ++wordStart;
    }
    qsizetype wordEnd = wordStart;
    while (wordEnd < mMudLine.size() && !mMudLine.at(wordEnd).isSpace()) {
        ++wordEnd;
    }
    // The word starts past whatever the join will put between the two: the
    // spaces the game left on either side of the break, or the single one
    // added for it when the game swallowed it:
    const qsizetype separator = std::max<qsizetype>(1, trailingSpaces + wordStart);
    return heldEnd + separator + (wordEnd - wordStart) + csmServerWrapFitTolerance <= mpHost->mUndoServerWrapWidth;
}

// Games that wrap a tell, say or channel message themselves put the whole
// prefix back on every physical line of it ("Anne teilt Dir mit: ..."). Those
// lines break mid-sentence at the wrap column and leave no room for the next
// word, so every other check reads them as one wrapped paragraph and the join
// buries the prefix in the middle of it. The repeated opening is what gives
// them away. Two words of it, because prose starts line after line with the
// same article or pronoun and one proves nothing.
bool TBuffer::continuationRepeatsSegmentOpening() const
{
    const qsizetype comparable = std::min(mServerWrapPendingSegmentStart.size(), mMudLine.size());
    qsizetype i = 0;
    // A held segment can open with the space the game moved the break to
    // rather than swallowing it, and that space begins no word:
    while (i < comparable && mServerWrapPendingSegmentStart.at(i).isSpace()) {
        ++i;
    }
    int repeatedWords = 0;
    for (; i < comparable; ++i) {
        if (mServerWrapPendingSegmentStart.at(i) != mMudLine.at(i)) {
            break;
        }
        // A word is over at the first space after it, so a run of them counts
        // once - two words shared, not one and a wide gap:
        if (mServerWrapPendingSegmentStart.at(i).isSpace() && !mServerWrapPendingSegmentStart.at(i - 1).isSpace()) {
            ++repeatedWords;
        }
    }
    return repeatedWords >= csmServerWrapRepeatedWords;
}

void TBuffer::joinPendingServerWrapOntoCurrent()
{
    if (mServerWrapPendingLine.isEmpty()) {
        return;
    }
    // The game's wrapper swallowed the space it broke the line at:
    if (!mServerWrapPendingLine.endsWith(QChar::Space) && !mMudLine.startsWith(QChar::Space)) {
        mServerWrapPendingLine.append(QChar::Space);
        mServerWrapPendingBuffer.append(1, mServerWrapPendingBuffer.empty() ? TChar(mForeGroundColor, mBackGroundColor, computeCurrentAttributeFlags()) : mServerWrapPendingBuffer.back());
    }
    const int heldLength = static_cast<int>(mServerWrapPendingLine.size());
    if (mHyperlinkActive && mCurrentHyperlinkStartsAfterHeldText) {
        mCurrentHyperlinkStartColumn += heldLength;
        mCurrentHyperlinkStartsAfterHeldText = false;
    }
    mMudLine.prepend(mServerWrapPendingLine);
    if (mServerWrapPendingBuffer.uniform()) {
        mMudBuffer.insert(0, mServerWrapPendingBuffer.size(), mServerWrapPendingBuffer.front());
    } else if (!mServerWrapPendingBuffer.empty()) {
        std::vector<TChar>& chars = mMudBuffer.expand();
        chars.insert(chars.begin(), mServerWrapPendingBuffer.cbegin(), mServerWrapPendingBuffer.cend());
    }
    if (mHeldSpoilerLinkId) {
        maskSpoilerText(mHeldSpoilerLinkId, mMudLine, mMudBuffer, mHeldSpoilerStartColumn, heldLength - mHeldSpoilerStartColumn + mHeldSpoilerContinuationLength);
        mHeldSpoilerLinkId = 0;
    }
    mHeldLinkEndedByClear = 0;
    for (const HeldVisibility& held : std::exchange(mHeldVisibilities, {})) {
        if (held.startsAfterHeldText) {
            registerLinkVisibility(held.linkId, held.startColumn + heldLength, held.continuationLength - held.startColumn, held.styling);
        } else {
            registerLinkVisibility(held.linkId, held.startColumn, heldLength - held.startColumn + held.continuationLength, held.styling);
        }
    }
    mServerWrapPendingLine.clear();
    mServerWrapPendingBuffer.clear();
}

void TBuffer::flushPendingServerWrapJoin(const bool endsHyperlink)
{
    if (mServerWrapPendingLine.isEmpty()) {
        return;
    }
    const int linkEndingWithHeldText = endsHyperlink ? mHeldLinkEndedByClear : 0;
    mHeldLinkEndedByClear = 0;
    if (mHeldSpoilerLinkId) {
        maskSpoilerText(mHeldSpoilerLinkId, mServerWrapPendingLine, mServerWrapPendingBuffer, mHeldSpoilerStartColumn, mServerWrapPendingLine.size() - mHeldSpoilerStartColumn);
        if (mHeldSpoilerLinkId != linkEndingWithHeldText) {
            maskSpoilerText(mHeldSpoilerLinkId, mMudLine, mMudBuffer, 0, mHeldSpoilerContinuationLength);
        }
        mHeldSpoilerLinkId = 0;
    }
    if (linkEndingWithHeldText) {
        for (auto& c : mMudBuffer.expand()) {
            if (c.mLinkIndex == linkEndingWithHeldText) {
                c.mLinkIndex = 0;
            }
        }
    }
    // A link closed after the held text sits whole on the line after it, at the columns it recorded;
    // one that began in the held text now spans two lines, which visibility does not cover, unless
    // clear() ended it, which leaves it on the held line alone.
    const QList<HeldVisibility> heldVisibilities = std::exchange(mHeldVisibilities, {});
    const bool linkStartsAfterHeldText = mHyperlinkActive && mCurrentHyperlinkStartsAfterHeldText;
    if (mHyperlinkActive && !linkStartsAfterHeldText) {
        if (endsHyperlink) {
            // A link that began in the held text ends with it, now that it has
            // turned out to be a whole line - finalised against that line, not
            // the one after, which loses the id its text was stamped with while
            // the join was pending
            const int linkId = mCurrentHyperlinkLinkId;
            QString rest;
            rest.swap(mMudLine);
            mMudLine.swap(mServerWrapPendingLine);
            mMudBuffer.swap(mServerWrapPendingBuffer);
            finaliseActiveHyperlink();
            mServerWrapPendingBuffer.swap(mMudBuffer);
            mServerWrapPendingLine.swap(mMudLine);
            mMudLine.swap(rest);
            for (auto& c : mMudBuffer.expand()) {
                if (c.mLinkIndex == linkId) {
                    c.mLinkIndex = 0;
                }
            }
        } else {
            carryActiveHyperlinkPastFlush(mServerWrapPendingLine, mServerWrapPendingBuffer);
        }
    }
    for (const HeldVisibility& held : heldVisibilities) {
        if (held.linkId == linkEndingWithHeldText && !held.startsAfterHeldText) {
            mMudLine.swap(mServerWrapPendingLine);
            registerLinkVisibility(held.linkId, held.startColumn, static_cast<int>(mMudLine.size()) - held.startColumn, held.styling);
            mMudLine.swap(mServerWrapPendingLine);
            // A script's echo() since the clear may sit on the last line, so let the commit place it
            if (auto* pHyperlinkManager = hyperlinkVisibilityManagerOrNull()) {
                pHyperlinkManager->trackAwaitingTheirLine(pHyperlinkManager->takeLinks({held.linkId}));
            }
        }
    }
    QString line;
    TLineFormat chars;
    line.swap(mServerWrapPendingLine);
    chars.swap(mServerWrapPendingBuffer);
    commitLineData(std::move(line), std::move(chars), '\n');
    if (linkStartsAfterHeldText) {
        mCurrentHyperlinkStartLine = static_cast<int>(lineBuffer.size()) - 1;
        mCurrentHyperlinkStartsAfterHeldText = false;
    }
    for (const HeldVisibility& held : heldVisibilities) {
        if (held.startsAfterHeldText) {
            registerLinkVisibility(held.linkId, held.startColumn, held.continuationLength - held.startColumn, held.styling);
        }
    }
}

// Called before the lines go, so that a pass line among them can be kept for
// color matching to go on reading, as the text patterns go on reading the haystack
void TBuffer::triggerPassLinesRemoved(const int from, const int to)
{
    const int delta = to - from + 1;
    const auto moveLastSegment = [from, to, delta](int& lastSegment) {
        if (lastSegment > to) {
            lastSegment -= delta;
        } else if (lastSegment >= from) {
            lastSegment = from - 1;
        }
    };
    // Read before the last segment moves: the rest of the line starts at from once its first part goes
    const auto moveTail = [from, to, delta](const int passLine, int& tailFrom, const int lastSegment) {
        if (tailFrom > to) {
            tailFrom -= delta;
        } else if (tailFrom >= from || (passLine >= from && passLine <= to)) {
            tailFrom = (lastSegment > to) ? from : -1;
        }
    };
    moveTail(mPreTriggerPassLineNumber, mTriggerPassLineTailFrom, mTriggerPassLineLastSegment);
    moveLastSegment(mTriggerPassLineLastSegment);
    for (EnclosingTriggerPass& enclosing : mEnclosingTriggerPasses) {
        moveTail(enclosing.lineNumber, enclosing.tailFrom, enclosing.lastSegment);
        moveLastSegment(enclosing.lastSegment);
    }
    if (mPreTriggerPassLineNumber > to) {
        mPreTriggerPassLineNumber -= delta;
    } else if (mPreTriggerPassLineNumber >= from) {
        // The snapshot, where taken, holds the colors as they arrived for as much of the line as it covers
        if (mPreTriggerPassSnapshotTaken) {
            std::vector<TChar> detached = std::move(buffer[mPreTriggerPassLineNumber].expand());
            std::copy_n(mPreTriggerPassLine.cbegin(), std::min(mPreTriggerPassLine.size(), detached.size()), detached.begin());
            mPreTriggerPassLine = std::move(detached);
        } else {
            mPreTriggerPassLine = std::move(buffer[mPreTriggerPassLineNumber]);
        }
        mPreTriggerPassSnapshotTaken = true;
        mDetachedTriggerPassLineText = lineBuffer.at(mPreTriggerPassLineNumber);
        mPreTriggerPassLineNumber = csmDetachedTriggerPassLine;
    }
    for (EnclosingTriggerPass& enclosing : mEnclosingTriggerPasses) {
        if (enclosing.lineNumber > to) {
            enclosing.lineNumber -= delta;
        } else if (enclosing.lineNumber >= from) {
            // Its colors were copied out before the nested pass began
            enclosing.detachedText = lineBuffer.at(enclosing.lineNumber);
            enclosing.lineNumber = csmDetachedTriggerPassLine;
        }
    }
}

bool TBuffer::triggerPassRunningOn(const int lineNumber) const
{
    if (lineNumber < 0) {
        return false;
    }
    const auto spans = [lineNumber](const int passLine, const int lastSegment) {
        return passLine >= 0 && lineNumber >= passLine && lineNumber <= std::max(passLine, lastSegment);
    };
    if (spans(triggerPassSpanFirst(mPreTriggerPassLineNumber, mTriggerPassLineTailFrom), mTriggerPassLineLastSegment)) {
        return true;
    }
    return std::any_of(mEnclosingTriggerPasses.cbegin(), mEnclosingTriggerPasses.cend(), [&spans](const EnclosingTriggerPass& enclosing) {
        return spans(triggerPassSpanFirst(enclosing.lineNumber, enclosing.tailFrom), enclosing.lastSegment);
    });
}

// A line fed from inside a pass fills the empty line a wrap left last, which then ends no pass line
void TBuffer::triggerPassSegmentTaken(const int lineNumber)
{
    const auto shorten = [lineNumber](const int passLine, int& lastSegment) {
        if (passLine >= 0 && lineNumber > passLine && lineNumber <= lastSegment) {
            lastSegment = lineNumber - 1;
        }
    };
    shorten(triggerPassSpanFirst(mPreTriggerPassLineNumber, mTriggerPassLineTailFrom), mTriggerPassLineLastSegment);
    for (EnclosingTriggerPass& enclosing : mEnclosingTriggerPasses) {
        shorten(triggerPassSpanFirst(enclosing.lineNumber, enclosing.tailFrom), enclosing.lastSegment);
    }
}

int TBuffer::triggerPassLineNow(int lineNumber) const
{
    return (lineNumber >= 0 && lineNumber == mTriggerPassLineAsCommitted) ? mPreTriggerPassLineNumber : lineNumber;
}

std::pair<int, int> TBuffer::triggerPassSpanNow(int lineNumber, int from, int length) const
{
    if (!triggerPassLineEdited(lineNumber)) {
        return {from, length};
    }
    // Text replacing part of the span counts as part of it; text put in at either end does not
    int start = from;
    int end = from + length;
    for (const TriggerPassLineEdit& edit : mTriggerPassLineEdits) {
        const int delta = edit.inserted - edit.removed;
        if (start >= edit.x + edit.removed) {
            start += delta;
        } else if (start > edit.x) {
            start = edit.x;
        }
        if (end > edit.x + edit.removed) {
            end += delta;
        } else if (end > edit.x) {
            end = edit.x + edit.inserted;
        }
    }
    return {start, std::max(0, end - start)};
}

// replaceInLine() removes and then inserts at the same column, and the two count as
// one replacement, so that a column inside the removed text is not pushed past the
// text put in its place
void TBuffer::appendTriggerPassLineEdit(std::vector<TriggerPassLineEdit>& edits, const int x, const int removed, const int inserted)
{
    if (removed == 0 && !edits.empty() && edits.back().x == x && edits.back().inserted == 0) {
        edits.back().inserted = inserted;
        return;
    }
    edits.push_back({x, removed, inserted});
}

void TBuffer::noteTriggerPassLineEdit(const int y, const int x, const int removed, const int inserted)
{
    if (y < 0 || (removed == 0 && inserted == 0)) {
        return;
    }
    if (y == mPreTriggerPassLineNumber) {
        appendTriggerPassLineEdit(mTriggerPassLineEdits, x, removed, inserted);
    }
    for (EnclosingTriggerPass& enclosing : mEnclosingTriggerPasses) {
        if (enclosing.lineNumber == y) {
            appendTriggerPassLineEdit(enclosing.edits, x, removed, inserted);
        }
    }
}

const TLineFormat* TBuffer::preTriggerPassLine(int lineNumber) const
{
    if (lineNumber >= 0 && lineNumber == mPreTriggerPassLineNumber && mPreTriggerPassSnapshotTaken) {
        return &mPreTriggerPassLine;
    }
    return nullptr;
}

// Both splices need the snapshot materialised before the buffer edit, or color triggers judge an inserted-into
// line by its pre-edit colors (commitLineData() catches this in debug); inserted text and padding keep their colors.
void TBuffer::spliceInsertIntoPreTriggerPassLine(int y, int x, int count, const TChar& format)
{
    if (!mPreTriggerPassSnapshotTaken || y < 0 || y != mPreTriggerPassLineNumber || y >= static_cast<int>(buffer.size())) {
        return;
    }
    std::vector<TChar>& passLine = mPreTriggerPassLine.expand();
    const int known = static_cast<int>(passLine.size());
    const int padEnd = std::min(x, static_cast<int>(buffer[y].size()));
    if (padEnd > known) {
        passLine.insert(passLine.end(), buffer[y].cbegin() + known, buffer[y].cbegin() + padEnd);
    }
    const int at = std::min(x, static_cast<int>(passLine.size()));
    passLine.insert(passLine.begin() + at, static_cast<std::size_t>(count), format);
    mPreTriggerPassLineUniformity = PassLineUniformity::Unknown;
}

void TBuffer::spliceEraseFromPreTriggerPassLine(int y, int x, int xEnd)
{
    if (!mPreTriggerPassSnapshotTaken || y < 0 || y != mPreTriggerPassLineNumber) {
        return;
    }
    const int size = static_cast<int>(mPreTriggerPassLine.size());
    const int from = std::min(x, size);
    const int to = std::min(xEnd, size);
    if (from < to) {
        std::vector<TChar>& passLine = mPreTriggerPassLine.expand();
        passLine.erase(passLine.begin() + from, passLine.begin() + to);
        mPreTriggerPassLineUniformity = PassLineUniformity::Unknown;
    }
}

// wrapLine() leaves only the first segment of the trigger-pass line in its place,
// so the snapshot is cut and indented the same way to stay in step with it.
void TBuffer::wrapPreTriggerPassLine(const WrapInfo& firstSegment, int indentWidth)
{
    const int known = static_cast<int>(mPreTriggerPassLine.size());
    const int from = std::min(firstSegment.firstChar, known);
    const int to = std::min(firstSegment.lastChar, known);
    if (from < to) {
        std::vector<TChar>& passLine = mPreTriggerPassLine.expand();
        const TChar indentColors = passLine[from];
        passLine.erase(passLine.begin() + to, passLine.end());
        passLine.erase(passLine.begin(), passLine.begin() + from);
        if (firstSegment.needsIndent) {
            passLine.insert(passLine.begin(), static_cast<std::size_t>(indentWidth), indentColors);
        }
    } else {
        mPreTriggerPassLine.clear();
    }
    mPreTriggerPassLineUniformity = PassLineUniformity::Unknown;
}

void TBuffer::materialisePreTriggerPassLine(int y)
{
    if (!mPreTriggerPassSnapshotTaken && y >= 0 && y == mPreTriggerPassLineNumber && y < static_cast<int>(buffer.size())) {
        mPreTriggerPassLine = buffer[y];
        mPreTriggerPassSnapshotTaken = true;
    }
}

const TChar* TBuffer::preTriggerPassLineUniformColors(int lineNumber)
{
    if (lineNumber < 0 || lineNumber != mPreTriggerPassLineNumber || lineNumber >= static_cast<int>(buffer.size())) {
        return nullptr;
    }
    // Until a write materialises the snapshot, the line still holds the game's colors - most lines do:
    const TLineFormat& passLine = mPreTriggerPassSnapshotTaken ? mPreTriggerPassLine : buffer[lineNumber];
    if (passLine.empty()) {
        return nullptr;
    }
    const TChar& first = passLine.front();
    if (passLine.uniform()) {
        return &first;
    }
    if (mPreTriggerPassLineUniformity == PassLineUniformity::Unknown) {
        // The first character stands for the rest only while this compares colors as the trigger does.
        const bool uniform = std::all_of(passLine.cbegin() + 1, passLine.cend(), [&first](const TChar& character) {
            return first.foregroundRgba() == character.foregroundRgba() && first.backgroundRgba() == character.backgroundRgba();
        });
        mPreTriggerPassLineUniformity = uniform ? PassLineUniformity::Uniform : PassLineUniformity::Mixed;
    }
    if (mPreTriggerPassLineUniformity == PassLineUniformity::Uniform) {
        return &first;
    }
    return nullptr;
}

void TBuffer::processMxpWatchdogCallback()
{
    if (!mpHost) {
        stopTagWatchdog();
        return;
    }

    TMxpNodeBuilder& tagBuilder = mpHost->mMxpProcessor.getMxpTagBuilder();
    std::string currentTagContent = tagBuilder.getRawTagContent();
    // An empty snapshot would match whatever tag is open by the second phase
    bool isMxpParserFrozen = !mWatchdogTagSnapshot.empty() && currentTagContent.starts_with(mWatchdogTagSnapshot) && tagBuilder.isInsideTag();

    if (mWatchdogPhase == WatchdogPhase::Phase1_Snapshot) {
        if (!tagBuilder.isInsideTag() || currentTagContent.empty()) {
            stopTagWatchdog();
            return;
        }
        mWatchdogTagSnapshot = currentTagContent;
        mWatchdogPhase = WatchdogPhase::Phase2_Unfreeze;
        mTagWatchdog->start(MAX_TAG_TIMEOUT_MS);
    } else if (mWatchdogPhase == WatchdogPhase::Phase2_Unfreeze) {
        // The continuation commits into this buffer and finalizes the main
        // console's view, so it needs this to be its buffer, and that view
        // unless there is no main window to have made one:
        if (isMxpParserFrozen && (mpHost->hasConsoleView() || !TAppFrontend::hasView()) && mpModel == &mpHost->mainConsoleModel()) {
            mpHost->mMxpProcessor.setLastEntityValue(QString::fromStdString('<' + currentTagContent));
            QPointer<Host> hostGuard = mpHost;
            // The continuation writes into this buffer through the captured
            // 'this', so what has to cancel it is this buffer going away - not
            // the console going away, which is a different and longer life. The
            // watchdog timer is owned by the buffer, so naming it as the context
            // object ties the two together: destroying the buffer destroys the
            // timer, and that drops any continuation still queued against it.
            QTimer::singleShot(0ms, mTagWatchdog.get(), [this, currentTagContent, hostGuard]() {
                // commitLine() and finalize() below both reach the main console
                // through the host, and that pointer empties on its own when the
                // profile's console goes:
                if (!hostGuard || (!hostGuard->hasConsoleView() && TAppFrontend::hasView())) {
                    return;
                }
                // Game text read before this ran may have finished the tag, or moved it on
                const TMxpNodeBuilder& tagBuilder = hostGuard->mMxpProcessor.getMxpTagBuilder();
                if (!tagBuilder.isInsideTag()) {
                    return;
                }
                if (tagBuilder.getRawTagContent() != currentTagContent) {
                    mWatchdogPhase = WatchdogPhase::Phase1_Snapshot;
                    mTagWatchdog->start(MAX_TAG_TIMEOUT_MS);
                    return;
                }
                size_t unusedBufferPosition = 0;

                // Closed before the commit, as triggers on the line may feed more text through the parser
                appendMxpText(hostGuard->mMxpProcessor.abortCurrentTag());
                // In trigger context, as for every other line the game sends
                const bool wasInTriggerEngineMode = mpModel->mTriggerEngineMode;
                mpModel->mTriggerEngineMode = true;
                commitLine('\r', unusedBufferPosition);
                mpModel->mTriggerEngineMode = wasInTriggerEngineMode;
                hostGuard->finalizeMainConsole();
            });
        }
        mWatchdogPhase = WatchdogPhase::None;
        mWatchdogTagSnapshot.clear();
    }
}

// Stops the tag watchdog once its tag is closed or written out - left armed, it
// would fire on whichever tag is open when it runs out - and arms it for the next.
void TBuffer::watchMxpTag(const bool tagWrittenOut)
{
    const TMxpNodeBuilder& tagBuilder = mpHost->mMxpProcessor.getMxpTagBuilder();
    const bool insideTag = tagBuilder.isInsideTag();
    // A nested '<' writes the tag out and opens a new one in the same step
    if (mWatchdogPhase != WatchdogPhase::None && (!insideTag || tagWrittenOut)) {
        stopTagWatchdog();
    }
    if (insideTag && !mTagWatchdog->isActive() && !tagBuilder.getRawTagContent().empty()) {
        mWatchdogPhase = WatchdogPhase::Phase1_Snapshot;
        mTagWatchdog->start(MAX_TAG_TIMEOUT_MS);
    }
}

void TBuffer::stopTagWatchdog()
{
    mTagWatchdog->stop();
    mWatchdogPhase = WatchdogPhase::None;
    mWatchdogTagSnapshot.clear();
}

TChar::AttributeFlags TBuffer::computeCurrentAttributeFlags() const
{
    return ((mIsDefaultColor ? mBold || mxpClientBold() : false) ? TChar::Bold : TChar::None) | (mItalics || mxpClientItalic() ? TChar::Italic : TChar::None)
           | (mOverline ? TChar::Overline : TChar::None) | (mReverse ? TChar::Reverse : TChar::None) | (mStrikeOut || mxpClientStrikeOut() ? TChar::StrikeOut : TChar::None)
           | (mUnderline || mxpClientUnderline() ? TChar::Underline : TChar::None) | (mUnderlineWavy ? TChar::UnderlineWavy : TChar::None) | (mUnderlineDotted ? TChar::UnderlineDotted : TChar::None)
           | (mUnderlineDashed ? TChar::UnderlineDashed : TChar::None) | (mFastBlink ? TChar::FastBlink : (mBlink ? TChar::Blink : TChar::None)) | (TChar::alternateFontFlag(mAltFont))
           | (mConcealed ? TChar::Concealed : TChar::None) | (mBoldAsked || mxpClientBold() ? TChar::BoldAsked : TChar::None);
}

const QColor& TBuffer::ansiColor(const int index) const
{
    switch (index) {
    case 0:
        return mBlack;
    case 1:
        return mRed;
    case 2:
        return mGreen;
    case 3:
        return mYellow;
    case 4:
        return mBlue;
    case 5:
        return mMagenta;
    case 6:
        return mCyan;
    case 7:
        return mWhite;
    case 8:
        return mLightBlack;
    case 9:
        return mLightRed;
    case 10:
        return mLightGreen;
    case 11:
        return mLightYellow;
    case 12:
        return mLightBlue;
    case 13:
        return mLightMagenta;
    case 14:
        return mLightCyan;
    default:
        return mLightWhite;
    }
}

// An index of 0 to 7 also keeps its bright partner, which bold draws in
void TBuffer::setAnsiForeground(const int index)
{
    mForeGroundAnsiIndex = static_cast<qint8>(index);
    mForeGroundColor = ansiColor(index);
    mForeGroundColorLight = ansiColor(index < 8 ? index + 8 : index);
}

void TBuffer::setAnsiBackground(const int index)
{
    mBackGroundAnsiIndex = static_cast<qint8>(index);
    mBackGroundColor = ansiColor(index);
}

void TBuffer::decodeSGR38(const SgrParameters& parameters, bool isColonSeparated)
{
#if defined(DEBUG_SGR_PROCESSING)
    qDebug() << "    TBuffer::decodeSGR38(" << parameters << "," << isColonSeparated << ") INFO - called";
#endif
    if (parameters.at(1) == QLatin1String("5")) {
        int tag = 0;
        if (parameters.count() > 2) {
            bool isOk = false;
            tag = parameters.at(2).toInt(&isOk);
            if (!isOk || tag < 0 || tag > 255) {
#if defined(DEBUG_SGR_PROCESSING)
                if (isColonSeparated) {
                    qDebug().noquote().nospace() << "TBuffer::decodeSGR38(...) ERROR - failed to parse color index parameter element (the third part) in a SGR...;38:5:" << parameters.at(2)
                                                 << ":...;...m sequence, or it is out of range, leaving the colour as it was!";
                } else {
                    qDebug().noquote().nospace() << "TBuffer::decodeSGR38(...) ERROR - failed to parse color index parameter string (the third part) in a SGR...;38;5;" << parameters.at(2)
                                                 << ";...m sequence, or it is out of range, leaving the colour as it was!";
                }
#endif
                // An index we cannot read is not a request for colour zero, and
                // xterm ignores any index past the end of the 256-colour palette:
                return;
            }
        } else {
            // Missing last parameter - so it is treated as a zero
#if defined(DEBUG_SGR_PROCESSING)
            if (isColonSeparated) {
                qDebug().noquote().nospace() << "TBuffer::decodeSGR38(...) ERROR - missing color index parameter element (the third part) in a SGR...;38:5;...m sequence treating it as a zero!";
            } else {
                qDebug().noquote().nospace() << "TBuffer::decodeSGR38(...) ERROR - missing color index parameter string (the third part) in a SGR...;38;5;;m sequence treating it as a zero!";
            }
#endif
        }

        if (tag < 16) {
            if (tag >= 8) {
                tag -= 8;
                mBold = true;
            } else {
                mBold = false;
            }
            mIsDefaultColor = false;
            setAnsiForeground(tag);

        } else if (tag < 232) {
            // because color 1-15 behave like normal ANSI colors
            tag -= 16;
            // 6x6x6 RGB color space
            quint8 const r = tag / 36;
            quint8 const g = (tag - (r * 36)) / 6;
            quint8 const b = (tag - (r * 36)) - (g * 6);
            // Adjusted from previously linear gradient for the blocks.
            // To match the common terminal palettes, the values are
            // scaled as follows:
            // 0: 0, 1: 95, 2:135, 3:175, 4:215, 5:255
            mForeGroundColor = QColor(r == 0 ? 0 : (r - 1) * 40 + 95, g == 0 ? 0 : (g - 1) * 40 + 95, b == 0 ? 0 : (b - 1) * 40 + 95);
            mForeGroundColorLight = mForeGroundColor;
            mForeGroundAnsiIndex = csmDirectColorIndex;

        } else {
            const int value = (tag - 232) * 10 + 8;
            mForeGroundColor = QColor(value, value, value);
            mForeGroundColorLight = mForeGroundColor;
            mForeGroundAnsiIndex = csmDirectColorIndex;
        }

    } else if (parameters.at(1) == QLatin1String("2")) {
        if (parameters.count() >= 6) {
            // Have enough for all three colour
            // components
            mForeGroundColor = QColor(qBound(0, parameters.at(3).toInt(), 255), qBound(0, parameters.at(4).toInt(), 255), qBound(0, parameters.at(5).toInt(), 255));
        } else if (parameters.count() >= 5) {
            // Have enough for two colour
            // components, but blue component is
            // zero
            mForeGroundColor = QColor(qBound(0, parameters.at(3).toInt(), 255), qBound(0, parameters.at(4).toInt(), 255), 0);
        } else if (parameters.count() >= 4) {
            // Have enough for one colour component,
            // but green and blue components are
            // zero
            mForeGroundColor = QColor(qBound(0, parameters.at(3).toInt(), 255), 0, 0);
        } else {
            // No codes left for any colour
            // components so colour must be black,
            // as all of red, green and blue
            // components are zero
            mForeGroundColor = Qt::black;
        }
        mForeGroundAnsiIndex = csmDirectColorIndex;

        if (parameters.count() >= 3 && !parameters.at(2).isEmpty()) {
            if (speculationStops()) {
                return;
            }
            if (!isColonSeparated) {
#if !defined(DEBUG_SGR_PROCESSING)
                qDebug() << "Unhandled color space identifier in a SGR...;38;2;" << parameters.at(2)
                         << ";...m sequence - if 16M colors items are missing blue elements you may have checked the \"Expect Color Space Id in SGR...(3|4)8;2;....m codes\" option on the "
                            "Compatibility card of the Connection settings when it is not needed!";
#else
                qDebug().noquote().nospace() << "TBuffer::decodeSGR38(...) WARNING - unhandled color space identifier in a SGR...;38;2;" << parameters.at(2)
                                             << ";...m sequence treating it as the default (empty) case!";
            } else {
                qDebug().noquote().nospace() << "TBuffer::decodeSGR38(...) WARNING - unhandled color space identifier in a SGR...;38:2:" << parameters.at(2)
                                             << ":...;...m sequence treating it as the default (empty) case!";
#endif
            }
        }
        mForeGroundColorLight = mForeGroundColor;

    } else if (parameters.at(1) == QLatin1String("4") || parameters.at(1) == QLatin1String("3") || parameters.at(1) == QLatin1String("1") || parameters.at(1) == QLatin1String("0")) {
#if defined(DEBUG_SGR_PROCESSING)
        if (isColonSeparated) {
            qDebug().noquote().nospace() << "TBuffer::decodeSGR38(...) WARNING - unhandled SGR code: SGR...;38:" << parameters.at(1) << ":...;...m ignoring sequence!";
        } else {
            qDebug().noquote().nospace() << "TBuffer::decodeSGR38(...) WARNING - unhandled SGR code: SGR...;38;" << parameters.at(1) << ";...m ignoring sequence!";
        }
#endif

    } else {
#if defined(DEBUG_SGR_PROCESSING)
        if (isColonSeparated) {
            qDebug().noquote().nospace() << "TBuffer::decodeSGR38(...) WARNING - unexpected SGR code: SGR...;38:" << parameters.at(1) << ":...;...m ignoring sequence!";
        } else {
            qDebug().noquote().nospace() << "TBuffer::decodeSGR38(...) WARNING - unexpected SGR code: SGR...;38;" << parameters.at(1) << ";...m ignoring sequence!";
        }
#endif
    }
}

void TBuffer::decodeSGR48(const SgrParameters& parameters, bool isColonSeparated)
{
#if defined(DEBUG_SGR_PROCESSING)
    qDebug() << "    TBuffer::decodeSGR48(" << parameters << "," << isColonSeparated << ") INFO - called";
#endif
    if (parameters.at(1) == QLatin1String("5")) {
        int tag = 0;
        if (parameters.count() > 2) {
            bool isOk = false;
            tag = parameters.at(2).toInt(&isOk);
            if (!isOk || tag < 0 || tag > 255) {
#if defined(DEBUG_SGR_PROCESSING)
                if (isColonSeparated) {
                    qDebug().noquote().nospace() << "TBuffer::decodeSGR48(...) ERROR - failed to parse color index parameter element (the third part) in a SGR...;48:5:" << parameters.at(2)
                                                 << ":...;...m sequence, or it is out of range, leaving the colour as it was!";
                } else {
                    qDebug().noquote().nospace() << "TBuffer::decodeSGR48(...) ERROR - failed to parse color index parameter string (the third part) in a SGR...;48;5;" << parameters.at(2)
                                                 << ";...m sequence, or it is out of range, leaving the colour as it was!";
                }
#endif
                // An index we cannot read is not a request for colour zero, and
                // xterm ignores any index past the end of the 256-colour palette:
                return;
            }
        } else {
            // Missing last parameter - so it is treated as a zero
#if defined(DEBUG_SGR_PROCESSING)
            if (isColonSeparated) {
                qDebug().noquote().nospace() << "TBuffer::decodeSGR48(...) ERROR - missing color index parameter element (the third part) in a SGR...;48:5;...m sequence treating it as a zero!";
            } else {
                qDebug().noquote().nospace() << "TBuffer::decodeSGR48(...) ERROR - missing color index parameter string (the third part) in a SGR...;48;5;;m sequence treating it as a zero!";
            }
#endif
        }

        if (tag < 16) {
            mIsDefaultColor = false;
            setAnsiBackground(tag);

        } else if (tag < 232) {
            // because color 1-15 behave like normal ANSI colors
            tag -= 16;
            // 6x6x6 RGB color space
            quint8 const r = tag / 36;
            quint8 const g = (tag - (r * 36)) / 6;
            quint8 const b = (tag - (r * 36)) - (g * 6);
            // Adjusted from previously linear gradient for the blocks.
            // To match the common terminal palettes, the values are
            // scaled as follows:
            // 0: 0, 1: 95, 2:135, 3:175, 4:215, 5:255
            mBackGroundColor = QColor(r == 0 ? 0 : (r - 1) * 40 + 95, g == 0 ? 0 : (g - 1) * 40 + 95, b == 0 ? 0 : (b - 1) * 40 + 95);
            mBackGroundAnsiIndex = csmDirectColorIndex;

        } else {
            const int value = (tag - 232) * 10 + 8;
            mBackGroundColor = QColor(value, value, value);
            mBackGroundAnsiIndex = csmDirectColorIndex;
        }

    } else if (parameters.at(1) == QLatin1String("2")) {
        if (parameters.count() >= 6) {
            // Have enough for all three colour
            // components
            mBackGroundColor = QColor(qBound(0, parameters.at(3).toInt(), 255), qBound(0, parameters.at(4).toInt(), 255), qBound(0, parameters.at(5).toInt(), 255));

        } else if (parameters.count() >= 5) {
            // Have enough for two colour
            // components, but blue component is
            // zero
            mBackGroundColor = QColor(qBound(0, parameters.at(3).toInt(), 255), qBound(0, parameters.at(4).toInt(), 255), 0);

        } else if (parameters.count() >= 4) {
            // Have enough for one colour component,
            // but green and blue components are
            // zero
            mBackGroundColor = QColor(qBound(0, parameters.at(3).toInt(), 255), 0, 0);

        } else {
            // No codes left for any colour
            // components so colour must be black,
            // as all of red, green and blue
            // components are zero
            mBackGroundColor = Qt::black;
        }
        mBackGroundAnsiIndex = csmDirectColorIndex;

        if (parameters.count() >= 3 && !parameters.at(2).isEmpty()) {
            if (speculationStops()) {
                return;
            }
            if (!isColonSeparated) {
#if !defined(DEBUG_SGR_PROCESSING)
                qDebug() << "Unhandled color space identifier in a SGR...;48;2;" << parameters.at(2)
                         << ";...m sequence - if 16M colors items are missing blue elements you may have checked the \"Expect Color Space Id in SGR...(3|4)8;2;....m codes\" option on the "
                            "Compatibility card of the Connection settings when it is not needed!";
#else
                qDebug().noquote().nospace() << "TBuffer::decodeSGR48(...) WARNING - unhandled color space identifier in a SGR...;48;2;" << parameters.at(2)
                                             << ";...m sequence treating it as the default (empty) case!";
            } else {
                qDebug().noquote().nospace() << "TBuffer::decodeSGR48(...) WARNING - unhandled color space identifier in a SGR...;48:2:" << parameters.at(2)
                                             << ":...;...m sequence treating it as the default (empty) case!";
#endif
            }
        }

    } else if (parameters.at(1) == QLatin1String("4") || parameters.at(1) == QLatin1String("3") || parameters.at(1) == QLatin1String("1") || parameters.at(1) == QLatin1String("0")) {
#if defined(DEBUG_SGR_PROCESSING)
        if (isColonSeparated) {
            qDebug().noquote().nospace() << "TBuffer::decodeSGR48(...) WARNING - unhandled SGR code: SGR...;48:" << parameters.at(1) << ":...;...m ignoring sequence!";
        } else {
            qDebug().noquote().nospace() << "TBuffer::decodeSGR48(...) WARNING - unhandled SGR code: SGR...;48;" << parameters.at(1) << ";...m ignoring sequence!";
        }
#endif

    } else {
#if defined(DEBUG_SGR_PROCESSING)
        if (isColonSeparated) {
            qDebug().noquote().nospace() << "TBuffer::decodeSGR48(...) WARNING - unexpected SGR code: SGR...;48:" << parameters.at(1) << ":...;...m ignoring sequence!";
        } else {
            qDebug().noquote().nospace() << "TBuffer::decodeSGR48(...) WARNING - unexpected SGR code: SGR...;48;" << parameters.at(1) << ";...m ignoring sequence!";
        }
#endif
    }
}

void TBuffer::decodeSGR(const QStringView sequence)
{
    if (!mpParseConfig && !mpHost) {
        qWarning() << "TBuffer::decodeSGR(...) ERROR - Called when mpHost pointer is nullptr";
        return;
    }

    const bool haveColorSpaceId = hostHaveColorSpaceId();

    SgrParameters parameterStrings;
    for (const QStringView parameter : sequence.tokenize(u';')) {
        parameterStrings.append(parameter);
    }
    for (int paraIndex = 0, total = parameterStrings.count(); paraIndex < total; ++paraIndex) {
        const QStringView allParameterElements = parameterStrings.at(paraIndex);
        if (allParameterElements.contains(u':')) {
            /******************************************************************
             * Parameter string with colon separated Parameter (sub) elements *
             ******************************************************************/
            // We have colon separated parameter elements, so we must have at least 2 members
            SgrParameters parameterElements;
            for (const QStringView element : allParameterElements.tokenize(u':')) {
                parameterElements.append(element);
            }
            if (parameterElements.at(0) == QLatin1String("38")) {
                if (parameterElements.count() >= 2) {
                    decodeSGR38(parameterElements, true);

                } else {
                    // We only have a single element in this parameterString,
                    // so we will need to steal the needed number from the
                    // remainder - this is falling back to using a semicolon
                    // separated list rather than a colon separated one
                    if (paraIndex + 1 >= total) {
                        // Oh dear we are out of parameters to examine, so bail
                        // out:
                        return;
                    }

                    // Okay we have one more parameter at least - so examine it
                    // and grab the needed number of arguments:
                    SgrParameters madeElements;
                    madeElements << parameterStrings.at(paraIndex);     // "38"
                    madeElements << parameterStrings.at(paraIndex + 1); // "2" or "5" hopefully
                    // An empty or unreadable type reads as 0, which default: steps over
                    const int sgr38_type = madeElements.at(1).toInt();

                    switch (sgr38_type) {
                    case 5: // Needs just one more number
                        if (paraIndex + 2 < total) {
                            // We have the parameter needed
                            madeElements << parameterStrings.at(paraIndex + 2);
                        }
                        decodeSGR38(madeElements, false);
                        // Move the index to consume the used values
                        paraIndex += 2;
                        break;
                    case 4: // Not handled but we still should skip its arguments
                        // Uses four or five depending on whether there is
                        // the colour space id first
                        // Move the index to consume the used values
                        paraIndex += (haveColorSpaceId ? 6 : 5);
                        break;
                    case 3: // Not handled but we still should skip its arguments
                        // Move the index to consume the used values
                        paraIndex += (haveColorSpaceId ? 5 : 4);
                        break;
                    case 2: // Need three or four depending on whether there is
                        // the colour space id first
                        if (haveColorSpaceId) {
                            if (paraIndex + 2 < total) {
                                // We have the color space id
                                madeElements << parameterStrings.at(paraIndex + 2);
                            }
                            if (paraIndex + 3 < total) {
                                // We have the red component
                                madeElements << parameterStrings.at(paraIndex + 3);
                            }
                            if (paraIndex + 4 < total) {
                                // We have the green component
                                madeElements << parameterStrings.at(paraIndex + 4);
                            }
                            if (paraIndex + 5 < total) {
                                // We have the blue component
                                madeElements << parameterStrings.at(paraIndex + 5);
                            }
                        } else {
                            // Fake an empty colour space id
                            madeElements << QStringView();
                            if (paraIndex + 2 < total) {
                                // We have the red component
                                madeElements << parameterStrings.at(paraIndex + 2);
                            }
                            if (paraIndex + 3 < total) {
                                // We have the green component
                                madeElements << parameterStrings.at(paraIndex + 3);
                            }
                            if (paraIndex + 4 < total) {
                                // We have the blue component
                                madeElements << parameterStrings.at(paraIndex + 4);
                            }
                        }

                        decodeSGR38(madeElements, false);
                        // Move the index to consume the used values
                        paraIndex += (haveColorSpaceId ? 5 : 4);
                        break;
                    case 1: // This uses no extra arguments and, as it means
                        // transparent, is no use to us
                        [[fallthrough]];
                    default:
#if defined(DEBUG_SGR_PROCESSING)
                        qDebug().noquote().nospace() << "TBuffer::decodeSGR(...) WARNING - unhandled SGR code: SGR...;38;" << madeElements.at(1) << ";...m ignoring this colour!";
#endif
                        // Step over the type, or it is read as an SGR code of its own
                        ++paraIndex;
                        break;
                    }
                }
                // End of if (parameterElements.at(0) == QLatin1String("38"))
            } else if (parameterElements.at(0) == QLatin1String("48")) {
                if (parameterElements.count() >= 2) {
                    decodeSGR48(parameterElements, true);

                } else {
                    // We only have a single element in this parameterString,
                    // so we will need to steal the needed number from the
                    // remainder - this is falling back to using a semicolon
                    // separated list rather than a colon separated one
                    if (paraIndex + 1 >= total) {
                        // Oh dear we are out of parameters to examine, so bail
                        // out:
                        return;
                    }

                    // Okay we have one more parameter at least - so examine it
                    // and grab the needed number of arguments:
                    SgrParameters madeElements;
                    madeElements << parameterStrings.at(paraIndex);
                    madeElements << parameterStrings.at(paraIndex + 1);
                    // An empty or unreadable type reads as 0, which default: steps over
                    const int sgr48_type = madeElements.at(1).toInt();

                    switch (sgr48_type) {
                    case 5: // Needs one more number
                        if (paraIndex + 2 < total) {
                            // We have the parameter needed
                            madeElements << parameterStrings.at(paraIndex + 2);
                        }
                        // Move the index to consume the used values
                        decodeSGR48(madeElements, false);
                        paraIndex += 2;
                        break;
                    case 4: // Not handled but we still should skip its arguments
                        // Uses four or five depending on whether there is
                        // the colour space id first
                        // Move the index to consume the used values
                        paraIndex += (haveColorSpaceId ? 6 : 5);
                        break;
                    case 3: // Not handled but we still should skip its arguments
                        // Move the index to consume the used values
                        paraIndex += (haveColorSpaceId ? 5 : 4);
                        break;
                    case 2: // Need three or four depending on whether there is
                        // the colour space id first
                        if (haveColorSpaceId) {
                            if (paraIndex + 2 < total) {
                                // We have the color space id
                                madeElements << parameterStrings.at(paraIndex + 2);
                            }
                            if (paraIndex + 3 < total) {
                                // We have the red component
                                madeElements << parameterStrings.at(paraIndex + 3);
                            }
                            if (paraIndex + 4 < total) {
                                // We have the green component
                                madeElements << parameterStrings.at(paraIndex + 4);
                            }
                            if (paraIndex + 5 < total) {
                                // We have the blue component
                                madeElements << parameterStrings.at(paraIndex + 5);
                            }
                        } else {
                            // Fake an empty colour space id
                            madeElements << QStringView();
                            if (paraIndex + 2 < total) {
                                // We have the red component
                                madeElements << parameterStrings.at(paraIndex + 2);
                            }
                            if (paraIndex + 3 < total) {
                                // We have the green component
                                madeElements << parameterStrings.at(paraIndex + 3);
                            }
                            if (paraIndex + 4 < total) {
                                // We have the blue component
                                madeElements << parameterStrings.at(paraIndex + 4);
                            }
                        }

                        // Move the index to consume the used values
                        decodeSGR48(madeElements, false);
                        paraIndex += (haveColorSpaceId ? 5 : 4);
                        break;
                    case 1: // This uses no extra arguments and, as it means
                        // transparent, is no use to us
                        [[fallthrough]];
                    default:
#if defined(DEBUG_SGR_PROCESSING)
                        qDebug().noquote().nospace() << "TBuffer::decodeSGR(...) WARNING - unhandled SGR code: SGR...;48;" << madeElements.at(1) << ";...m ignoring this colour!";
#endif
                        // Step over the type, or it is read as an SGR code of its own
                        ++paraIndex;
                        break;
                    }
                }
                // End of if (parameterElements.at(0) == QLatin1String("48"))
            } else if (parameterElements.at(0) == QLatin1String("4")) {
                // New way of controlling underline
                bool isOk = false;
                const int value = parameterElements.at(1).toInt(&isOk);
                if (!isOk) {
                    // missing value
                    if (speculationStops()) {
                        return;
                    }
                    qDebug().noquote().nospace() << "TBuffer::decodeSGR(\"" << sequence
                                                 << "\") ERROR - failed to detect underline parameter element (the second part) in a SGR...;4:?;..m sequence assuming it is a zero!";
                }
                // Sub-parameter values follow the widely-adopted kitty/VTE
                // convention: 0 none, 1 single, 2 double, 3 curly, 4 dotted,
                // 5 dashed. Mudlet has no distinct double-underline style so
                // 2 is shown as a plain single underline.
                switch (value) {
                case 0: // Underline off
                    mUnderline = false;
                    mUnderlineWavy = false;
                    mUnderlineDotted = false;
                    mUnderlineDashed = false;
                    break;
                case 1: // Single (straight) underline
                    mUnderline = true;
                    mUnderlineWavy = false;
                    mUnderlineDotted = false;
                    mUnderlineDashed = false;
                    break;
                case 2: // Double underline - unsupported, show as single
                    mUnderline = true;
                    mUnderlineWavy = false;
                    mUnderlineDotted = false;
                    mUnderlineDashed = false;
                    break;
                case 3: // Curly (wavy) underline
                    mUnderline = true;
                    mUnderlineWavy = true;
                    mUnderlineDotted = false;
                    mUnderlineDashed = false;
                    break;
                case 4: // Dotted underline
                    mUnderline = true;
                    mUnderlineWavy = false;
                    mUnderlineDotted = true;
                    mUnderlineDashed = false;
                    break;
                case 5: // Dashed underline
                    mUnderline = true;
                    mUnderlineWavy = false;
                    mUnderlineDotted = false;
                    mUnderlineDashed = true;
                    break;
                default: // Something unexpected
                    if (speculationStops()) {
                        return;
                    }
                    qDebug().noquote().nospace() << "TBuffer::decodeSGR(\"" << sequence
                                                 << "\") ERROR - unexpected underline parameter element (the second part) in a SGR...;4:" << parameterElements.at(1)
                                                 << ";../m sequence treating it as a zero!";
                    mUnderline = false;
                    mUnderlineWavy = false;
                    mUnderlineDotted = false;
                    mUnderlineDashed = false;
                    break;
                }
            } else if (parameterElements.at(0) == QLatin1String("3")) {
                // New way of controlling italics
                bool isOk = false;
                const int value = parameterElements.at(1).toInt(&isOk);
                if (!isOk) {
                    // missing value
                    if (speculationStops()) {
                        return;
                    }
                    qDebug().noquote().nospace() << "TBuffer::decodeSGR(\"" << sequence
                                                 << "\") ERROR - failed to detect italic parameter element (the second part) in a SGR...;3:?;../m sequence assuming it is a zero!";
                }
                switch (value) {
                case 0: // Italics/Slant off
                    mItalics = false;
                    break;
                case 1: // Italics on
                    mItalics = true;
                    break;
                case 2: // Slant on - not supported, treat as italics
                    if (speculationStops()) {
                        return;
                    }
                    qDebug().noquote().nospace() << "TBuffer::decodeSGR(\"" << sequence
                                                 << "\") ERROR - unsupported italic parameter element (the second part) in a SGR...;3:" << parameterElements.at(1)
                                                 << ";../m sequence treating it as a one!";
                    mItalics = true;
                    break;
                default: // Something unexpected
                    if (speculationStops()) {
                        return;
                    }
                    qDebug().noquote().nospace() << "TBuffer::decodeSGR(\"" << sequence << "\") ERROR - unexpected italic parameter element (the second part) in a SGR...;3:" << parameterElements.at(1)
                                                 << ";../m sequence treating it as a zero!";
                    mItalics = false;
                    break;
                }
            } else {
                if (speculationStops()) {
                    return;
                }
                qDebug().noquote().nospace() << "TBuffer::decodeSGR(\"" << sequence << "\") ERROR - parameter string with an unexpected initial parameter element in a SGR...;"
                                             << parameterElements.at(0) << ":" << parameterElements.at(1) << "...;.../m sequence, ignoring it!";
            }
        } else {
            /******************************************************************
             *             Parameter string with no sub-elements              *
             ******************************************************************/
            // We do not have a colon separated string so we must just have a
            // number:
            bool isOk = false;
            int tag = 0;
            if (allParameterElements.isEmpty()) {
                // Allow for an empty parameter to be treated as valid and equal to 0:
                isOk = true;
            } else if (sgrDigits(allParameterElements, tag)) {
                isOk = true;
            } else {
                tag = allParameterElements.toInt(&isOk);
            }
            if (isOk) {
                switch (tag) {
                case 0:
                    mIsDefaultColor = true;
                    mForeGroundColor = hostForeground();
                    mForeGroundColorLight = mForeGroundColor;
                    mBackGroundColor = hostBackground();
                    mForeGroundAnsiIndex = csmHostColorIndex;
                    mBackGroundAnsiIndex = csmHostColorIndex;
                    mBold = false;
                    mBoldAsked = false;
                    mItalics = false;
                    mOverline = false;
                    mReverse = false;
                    mStrikeOut = false;
                    mUnderline = false;
                    mUnderlineWavy = false;
                    mUnderlineDotted = false;
                    mUnderlineDashed = false;
                    mBlink = false;
                    mFastBlink = false;
                    mConcealed = false;
                    mAltFont = 0;
                    break;
                case 1:
                    mBold = true;
                    mBoldAsked = true;
                    break;
                case 2:
                    // Technically this should be faint (i.e. decreased
                    // intensity compared to normal and 22 should be
                    // the reset to "normal" intensity):
                    mBold = false;
                    mBoldAsked = false;
                    break;
                case 3:
                    // There is a proposal by the "VTE" terminal
                    // emulator to use a (sub)parameter entry to
                    // distinguish between italics and slanted text by
                    // using ESC[...;3:1;...m and ESC[...;3:2;...m
                    // respectively - that is handled above in the colon
                    // sub-string separated part:
                    mItalics = true;
                    break;
                case 4:
                    // There is a implementation by some terminal
                    // emulators ("Kitty" and "VTE") to use a
                    // (sub)parameter entry of 3 for a wavy underline
                    // {presumably 2 would be a double underline and 1
                    // the normal single underline) by sending e.g.:
                    // ESC[...;4:3;...m - that is handled above in the colon
                    // sub-string separated part. Plain 4 is that convention's
                    // single underline, so it has to drop any style already set:
                    mUnderline = true;
                    mUnderlineWavy = false;
                    mUnderlineDotted = false;
                    mUnderlineDashed = false;
                    break;
                case 5:
                    mBlink = true;
                    mFastBlink = false;
                    break; //slow-blinking, display as italics instead for the moment
                case 6:
                    mBlink = false;
                    mFastBlink = true;
                    break; //fast blinking, display as italics instead for the moment
                case 7:
                    mReverse = true;
                    break;
                case 8: // Concealed characters (set foreground to be the same as background?)
                    mConcealed = true;
                    break;
                case 9:
                    mStrikeOut = true;
                    break;
                case 10: //default font
                    mAltFont = 0;
                    break;
                case 11: // 11 to 19 are alternate fonts, what and where those
                         // are set is not so well specified
                    mAltFont = 1;
                    break;
                case 12:
                    mAltFont = 2;
                    break;
                case 13:
                    mAltFont = 3;
                    break;
                case 14:
                    mAltFont = 4;
                    break;
                case 15:
                    mAltFont = 5;
                    break;
                case 16:
                    mAltFont = 6;
                    break;
                case 17:
                    mAltFont = 7;
                    break;
                case 18:
                    mAltFont = 8;
                    break;
                case 19:
                    mAltFont = 9;
                    break;
                // case 21: // Double underline according to specs
                //    break;
                case 22:
                    mBold = false;
                    mBoldAsked = false;
                    break;
                case 23:
                    mItalics = false;
                    break;
                case 24:
                    mUnderline = false;
                    mUnderlineWavy = false;
                    mUnderlineDotted = false;
                    mUnderlineDashed = false;
                    break;
                case 25:
                    mBlink = false;
                    mFastBlink = false;
                    break; // blink off
                case 27:
                    mReverse = false;
                    break;
                case 28: // Revealed characters (undoes the effect of "8")
                    mConcealed = false;
                    break;
                case 29:
                    mStrikeOut = false;
                    break;
                case 30:
                case 31:
                case 32:
                case 33:
                case 34:
                case 35:
                case 36:
                case 37:
                    setAnsiForeground(tag - 30);
                    mIsDefaultColor = false;
                    break;
                case 38: {
                    // We only have single elements so we will need to steal the
                    // needed number from the remainder:
                    if (paraIndex + 1 >= total) {
                        // Oh dear we are out of parameters to examine, so bail
                        // out:
                        return;
                    }

                    // Okay we have one more parameter at least - so examine it
                    // and grab the needed number of arguments:
                    SgrParameters madeElements;
                    madeElements << parameterStrings.at(paraIndex);
                    madeElements << parameterStrings.at(paraIndex + 1);
                    // An empty or unreadable type reads as 0, which default: steps over
                    const int sgr38_type = madeElements.at(1).toInt();

                    switch (sgr38_type) {
                    case 5: // Needs one more number
                        if (paraIndex + 2 < total) {
                            // We have the parameter needed
                            madeElements << parameterStrings.at(paraIndex + 2);
                        }
                        // Move the index to consume the used values
                        decodeSGR38(madeElements, false);
                        paraIndex += 2;
                        break;
                    case 4: // Not handled but we still should skip its arguments
                        // Uses four or five depending on whether there is
                        // the colour space id first
                        // Move the index to consume the used values
                        paraIndex += (haveColorSpaceId ? 6 : 5);
                        break;
                    case 3: // Not handled but we still should skip its arguments
                        // Move the index to consume the used values
                        paraIndex += (haveColorSpaceId ? 5 : 4);
                        break;
                    case 2: // Need three or four depending on whether there is
                        // the colour space id first
                        if (haveColorSpaceId) {
                            if (paraIndex + 2 < total) {
                                // We have the color space id
                                madeElements << parameterStrings.at(paraIndex + 2);
                            }
                            if (paraIndex + 3 < total) {
                                // We have the red component
                                madeElements << parameterStrings.at(paraIndex + 3);
                            }
                            if (paraIndex + 4 < total) {
                                // We have the green component
                                madeElements << parameterStrings.at(paraIndex + 4);
                            }
                            if (paraIndex + 5 < total) {
                                // We have the blue component
                                madeElements << parameterStrings.at(paraIndex + 5);
                            }
                        } else {
                            // Fake an empty colour space id
                            madeElements << QStringView();
                            if (paraIndex + 2 < total) {
                                // We have the red component
                                madeElements << parameterStrings.at(paraIndex + 2);
                            }
                            if (paraIndex + 3 < total) {
                                // We have the green component
                                madeElements << parameterStrings.at(paraIndex + 3);
                            }
                            if (paraIndex + 4 < total) {
                                // We have the blue component
                                madeElements << parameterStrings.at(paraIndex + 4);
                            }
                        }

                        // Move the index to consume the used values LESS
                        // the one that the for loop will handle - even if it
                        // goes past end
                        decodeSGR38(madeElements, false);
                        paraIndex += (haveColorSpaceId ? 5 : 4);
                        break;
                    case 1: // This uses no extra arguments and, as it means
                        // transparent, is no use to us
                        [[fallthrough]];
                    default:
#if defined(DEBUG_SGR_PROCESSING)
                        qDebug().noquote().nospace() << "TBuffer::decodeSGR(...) WARNING - unhandled SGR code: SGR...;38;" << madeElements.at(1) << ";...m ignoring this colour!";
#endif
                        // Step over the type, or it is read as an SGR code of its own
                        ++paraIndex;
                        break;
                    }
                } break;
                case 39: //default foreground color
                    mIsDefaultColor = true;
                    mForeGroundColor = hostForeground();
                    mForeGroundColorLight = hostForeground();
                    mForeGroundAnsiIndex = csmHostColorIndex;
                    break;
                case 40:
                case 41:
                case 42:
                case 43:
                case 44:
                case 45:
                case 46:
                case 47:
                    setAnsiBackground(tag - 40);
                    break;
                case 48: {
                    // We only have single elements so we will need to steal the
                    // needed number from the remainder:
                    if (paraIndex + 1 >= total) {
                        // Oh dear we are out of parameters to examine, so bail
                        // out:
                        return;
                    }

                    // Okay we have one more parameter at least - so examine it
                    // and grab the needed number of arguments:
                    SgrParameters madeElements;
                    madeElements << parameterStrings.at(paraIndex);
                    madeElements << parameterStrings.at(paraIndex + 1);
                    // An empty or unreadable type reads as 0, which default: steps over
                    const int sgr48_type = madeElements.at(1).toInt();

                    switch (sgr48_type) {
                    case 5: // Needs one more number
                        if (paraIndex + 2 < total) {
                            // We have the parameter needed
                            madeElements << parameterStrings.at(paraIndex + 2);
                        }
                        // Move the index to consume the used values
                        decodeSGR48(madeElements, false);
                        paraIndex += 2;
                        break;
                    case 4: // Not handled but we still should skip its arguments
                        // Uses four or five depending on whether there is
                        // the colour space id first
                        // Move the index to consume the used values
                        paraIndex += (haveColorSpaceId ? 6 : 5);
                        break;
                    case 3: // Not handled but we still should skip its arguments
                        // Move the index to consume the used values
                        paraIndex += (haveColorSpaceId ? 5 : 4);
                        break;
                    case 2: // Need three or four depending on whether there is
                        // the colour space id first
                        if (haveColorSpaceId) {
                            if (paraIndex + 2 < total) {
                                // We have the color space id
                                madeElements << parameterStrings.at(paraIndex + 2);
                            }
                            if (paraIndex + 3 < total) {
                                // We have the red component
                                madeElements << parameterStrings.at(paraIndex + 3);
                            }
                            if (paraIndex + 4 < total) {
                                // We have the green component
                                madeElements << parameterStrings.at(paraIndex + 4);
                            }
                            if (paraIndex + 5 < total) {
                                // We have the blue component
                                madeElements << parameterStrings.at(paraIndex + 5);
                            }
                        } else {
                            // Fake an empty colour space id
                            madeElements << QStringView();
                            if (paraIndex + 2 < total) {
                                // We have the red component
                                madeElements << parameterStrings.at(paraIndex + 2);
                            }
                            if (paraIndex + 3 < total) {
                                // We have the green component
                                madeElements << parameterStrings.at(paraIndex + 3);
                            }
                            if (paraIndex + 4 < total) {
                                // We have the blue component
                                madeElements << parameterStrings.at(paraIndex + 4);
                            }
                        }

                        // Move the index to consume the used values
                        decodeSGR48(madeElements, false);
                        paraIndex += (haveColorSpaceId ? 5 : 4);
                        break;
                    case 1: // This uses no extra arguments and, as it means
                        // transparent, is no use to us
                        [[fallthrough]];
                    default:
#if defined(DEBUG_SGR_PROCESSING)
                        qDebug().noquote().nospace() << "TBuffer::decodeSGR(...) WARNING - unhandled SGR code: SGR...;48;" << madeElements.at(1) << ";...m ignoring this colour!";
#endif
                        // Step over the type, or it is read as an SGR code of its own
                        ++paraIndex;
                        break;
                    }
                } break;
                case 49: // default background color
                    mBackGroundColor = hostBackground();
                    mBackGroundAnsiIndex = csmHostColorIndex;
                    break;
                // case 51: // Framed
                //    break;
                // case 52: // Encircled
                //    break;
                case 53:
                    mOverline = true;
                    break;
                // case 54: // Not framed, not encircled
                //    break;
                case 55:
                    mOverline = false;
                    break;
                // 56 and 57 reserved for future standardization
                case 58: // Underline colour: not drawn, but its arguments must be stepped over or they read as codes of their own
                    if (paraIndex + 1 < total) {
                        switch (parameterStrings.at(paraIndex + 1).toInt()) {
                        case 5:
                            paraIndex += 2;
                            break;
                        case 2:
                        case 3:
                            paraIndex += (haveColorSpaceId ? 5 : 4);
                            break;
                        case 4:
                            paraIndex += (haveColorSpaceId ? 6 : 5);
                            break;
                        default:
                            ++paraIndex;
                            break;
                        }
                    }
                    break;
                case 59: // Default underline colour
                    break;
                // case 60: // ideogram underline or right side line
                //    break;
                // case 61: // ideogram double underline or double right side line
                //    break;
                // case 62: // ideogram overline or left side line
                //    break;
                // case 63: // ideogram double overline or double left side line
                //    break;
                // case 64: // ideogram stress marking
                //    break;
                // case 65: // cancels the effects of 60 to 64
                //    break;
                case 90:
                case 91:
                case 92:
                case 93:
                case 94:
                case 95:
                case 96:
                case 97:
                    setAnsiForeground(tag - 90 + 8);
                    mIsDefaultColor = false;
                    break;
                case 100:
                case 101:
                case 102:
                case 103:
                case 104:
                case 105:
                case 106:
                case 107:
                    setAnsiBackground(tag - 100 + 8);
                    break;
                default:
                    if (speculationStops()) {
                        return;
                    }
                    qDebug().noquote().nospace() << "TBuffer::translateToPlainText(...) INFO - Unhandled single SGR code sequence CSI " << tag << " m received, Mudlet will ignore it.";
                }
            }
        }
    }
}

void TBuffer::decodeOSC(const QString& sequence)
{
    if (sequence.isEmpty()) {
        qWarning() << "TBuffer::decodeOSC(...) WARNING - Received empty OSC sequence, ignoring.";
        return;
    }

    Host* pHost = mpHost;
    if (!pHost) {
        qWarning() << "TBuffer::decodeOSC(...) ERROR - Called when mpHost pointer is nullptr";
        return;
    }

    // The whole number decides, as 66 and 68 are other standards' and 6 is xterm's
    if (sequence.startsWith(qsl("67;")) || sequence == qsl("67")) {
        decodeMarkdownOSC(QStringView(sequence).mid(2));
        return;
    }

    const bool serverMayRedefineDefaultColors = pHost->getMayRedefineColors();
#if defined(DEBUG_OSC_PROCESSING)
    // Only log sequences that aren't just OSC 8 terminators to reduce noise
    if (!(sequence.startsWith("8;;") && sequence.length() == 3)) {
        qDebug().nospace().noquote() << "    Consider the OSC sequence: \"" << sequence << "\"";
    }
#endif
    const uint16_t character = sequence.at(0).unicode();
    switch (character) {
    case static_cast<quint8>('P'):
        if (serverMayRedefineDefaultColors) {
            if (sequence.size() == 8) {
                // Should be a 8 byte Hex number in form PIRRGGBB - including the 'P'
                bool isOk = false;
                // Uses mid(...) rather than at(...) because we want the return to
                // be a (single character) QString and not a QChar so we can use
                // QString::toUInt(...):
                quint8 const colorNumber = sequence.mid(1, 1).toUInt(&isOk, 16);
                quint8 rr = 0;
                if (isOk) {
                    rr = sequence.mid(2, 2).toUInt(&isOk, 16);
                }
                quint8 gg = 0;
                if (isOk) {
                    gg = sequence.mid(4, 2).toUInt(&isOk, 16);
                }
                quint8 bb = 0;
                if (isOk) {
                    bb = sequence.mid(6, 2).toUInt(&isOk, 16);
                }
                if (isOk) {
                    bool isValid = true;
                    switch (colorNumber) {
                    case 0: // Black
                        pHost->mBlack = QColor(rr, gg, bb);
                        break;
                    case 1: // Red
                        pHost->mRed = QColor(rr, gg, bb);
                        break;
                    case 2: // Green
                        pHost->mGreen = QColor(rr, gg, bb);
                        break;
                    case 3: // Yellow
                        pHost->mYellow = QColor(rr, gg, bb);
                        break;
                    case 4: // Blue
                        pHost->mBlue = QColor(rr, gg, bb);
                        break;
                    case 5: // Magenta
                        pHost->mMagenta = QColor(rr, gg, bb);
                        break;
                    case 6: // Cyan
                        pHost->mCyan = QColor(rr, gg, bb);
                        break;
                    case 7: // Light gray
                        pHost->mWhite = QColor(rr, gg, bb);
                        break;
                    case 8: // Dark gray
                        pHost->mLightBlack = QColor(rr, gg, bb);
                        break;
                    case 9: // Light Red
                        pHost->mLightRed = QColor(rr, gg, bb);
                        break;
                    case 10: // Light Green
                        pHost->mLightGreen = QColor(rr, gg, bb);
                        break;
                    case 11: // Light Yellow
                        pHost->mLightYellow = QColor(rr, gg, bb);
                        break;
                    case 12: // Light Blue
                        pHost->mLightBlue = QColor(rr, gg, bb);
                        break;
                    case 13: // Light Magenta
                        pHost->mLightMagenta = QColor(rr, gg, bb);
                        break;
                    case 14: // Light Cyan
                        pHost->mLightCyan = QColor(rr, gg, bb);
                        break;
                    case 15: // Light gray
                        pHost->mLightWhite = QColor(rr, gg, bb);
                        break;
                    default:
                        isValid = false;
                    }
                    if (isValid) {
                        // This will refresh the "main" console as it is only this
                        // class instance associated with that one that is to be
                        // changed by this method:
                        pHost->applyMainConsoleColors();
                        // Also need to update the Lua sub-system's "color_table"
                        pHost->updateAnsi16ColorsInTable();
                    }

                } else {
#if defined(DEBUG_OSC_PROCESSING)
                    qDebug().noquote().nospace() << "TBuffer::decodeOSC(\"" << sequence
                                                 << "\") ERROR - Unable to parse this as a <OSC>P<I><RR><GG><BB><ST> string to redefined one of the 16 ANSI colors.";
#endif
                }
            } else {
#if defined(DEBUG_OSC_PROCESSING)
                qDebug().noquote().nospace() << "TBuffer::decodeOSC(\"" << sequence
                                             << "\") ERROR - Wrong length of string, unable to decode this as a <OSC>P<I><RR><GG><BB><ST> string to redefined one of the 16 ANSI colors.";
#endif
            }
        }
        break;
    case static_cast<quint8>('R'):
        if (serverMayRedefineDefaultColors) {
            resetColors();
        }
        break;
    case static_cast<quint8>('8'): {
        QStringView rest = QStringView(sequence).mid(1); // skip selector "8"
        int firstSemi = rest.indexOf(';');

        if (firstSemi == -1) {
            qWarning() << "OSC 8: Missing first semicolon";
            return;
        }

        int secondSemi = rest.indexOf(';', firstSemi + 1);

        if (secondSemi == -1) {
            qWarning() << "OSC 8: Missing second semicolon";
            return;
        }

        QString param = rest.left(firstSemi).toString();

        // Parameters are available but not used by Mudlet currently
#if defined(DEBUG_OSC_PROCESSING)
        if (!param.isEmpty()) {
            qDebug().noquote().nospace() << "[OSC 8] Params provided (not used by Mudlet but shown for debugging): \"" << param << "\"";
        }
#endif
        QString rawUrl = rest.mid(secondSemi + 1).toString();

#if defined(DEBUG_OSC_PROCESSING)
        if (!rawUrl.isEmpty()) {
            qDebug().noquote().nospace() << "[OSC] Received OSC 8 sequence with URL (length=" << rawUrl.length() << "): " << (rawUrl.length() > 80 ? rawUrl.left(80) + "..." : rawUrl);
        }
#endif

        // OSC 8 ;; closes the hyperlink
        if ((param.isEmpty() && rawUrl.isEmpty())) {
#if defined(DEBUG_OSC_PROCESSING)
            qDebug().noquote() << "[OSC] Hyperlink terminator - closing active hyperlink";
#endif

            finaliseActiveHyperlink();
            break;
        }

        // Deliberately below the terminator branch above: the close is the only
        // thing that clears mHyperlinkActive, so refusing it would leave a link
        // open forever and mark the rest of the session clickable. Turning the
        // preference off mid-link must still let that link finish.
        if (!mpHost->mEnableOSC8Hyperlinks) {
            return;
        }

        if (!rawUrl.isEmpty()) {
            // Per the OSC 8 spec a new link ends the open one, even if rejected below: else the text after
            // it joins the open link, which then closes with the rejected link's config. preset: only
            // registers a style and opens no link, so it leaves the open link alone.
            if (mHyperlinkActive && !rawUrl.startsWith(qsl("preset:"))) {
                finaliseActiveHyperlink();
            }

            if (rawUrl.startsWith(qsl("preset:"))) {
#if defined(DEBUG_OSC_PROCESSING)
                qDebug() << "[OSC] Detected preset: URL:" << rawUrl;
#endif
                // Extract preset name (between "preset:" and "?")
                int queryStart = rawUrl.indexOf('?');
                QString presetName = (queryStart > 7) ? rawUrl.mid(7, queryStart - 7) : rawUrl.mid(7);

                // Extract config parameter manually to avoid QUrl parsing issues with custom schemes
                QString configParam;
                if (queryStart != -1) {
                    QString queryString = rawUrl.mid(queryStart + 1);
                    QUrlQuery query(queryString);
                    configParam = query.queryItemValue(qsl("config"), QUrl::FullyDecoded);
                }
#if defined(DEBUG_OSC_PROCESSING)
                qDebug() << "[OSC] Preset name extracted:" << presetName;
                qDebug() << "[OSC] Config param length:" << configParam.length();
                qDebug() << "[OSC] Config param preview:" << (configParam.length() > 100 ? configParam.left(100) + "..." : configParam);
#endif

                if (!presetName.isEmpty() && !configParam.isEmpty() && mpModel) {
                    // Parse the JSON configuration
                    QJsonParseError parseError;
                    QJsonDocument doc = QJsonDocument::fromJson(configParam.toUtf8(), &parseError);

                    if (parseError.error == QJsonParseError::NoError && doc.isObject()) {
                        mpModel->mHyperlinkCompactManager.registerPreset(presetName, doc.object());
#if defined(DEBUG_OSC_PROCESSING)
                        qDebug() << "[OSC] Successfully registered preset:" << presetName;
#endif
                    } else {
                        qWarning().noquote().nospace() << "TBuffer::decodeOSC(...) - Failed to parse preset JSON for \"" << presetName << "\": " << parseError.errorString();
#if defined(DEBUG_OSC_PROCESSING)
                        qDebug() << "[OSC] Failed JSON:" << configParam;
#endif
                    }
                } else {
#if defined(DEBUG_OSC_PROCESSING)
                    qDebug() << "[OSC] Preset registration skipped - presetName empty:" << presetName.isEmpty() << "configParam empty:" << configParam.isEmpty() << "mpModel:" << (mpModel != nullptr);
#endif
                }
                // Preset definitions don't create visible hyperlinks
                return;
            }

            QStringList command;
            QStringList hint;
            if (!hyperlinkActionsForUri(rawUrl, command, hint)) {
                return;
            }

            mCurrentHyperlinkCommand = command;
            mCurrentHyperlinkHint = hint;
            mCurrentHyperlinkLinkId = addLinkToStore(command, hint);
            // An id handed out again must not take the looks a link that had it left waiting
            mMarkdownLinkLooks.remove(mCurrentHyperlinkLinkId);
            // Kept before Markdown's first on sequence too, which can come while this link is open
            mHyperlinkUris.insert(mCurrentHyperlinkLinkId, rawUrl);

            // Store the styling for this link so it can be retrieved later
            mLinkStore.setStyling(mCurrentHyperlinkLinkId, mCurrentHyperlinkStyling);

            // Store the original background color for this link so we can restore it later
            // when the link styling doesn't specify a background
            mLinkOriginalBackgrounds[mCurrentHyperlinkLinkId] = mBackGroundColor;

            // Initialize selection state if this link has selection settings
            if (mCurrentHyperlinkStyling.selection.hasSelectionSettings && mpModel) {
                const QString& group = mCurrentHyperlinkStyling.selection.group;
                const QString& value = mCurrentHyperlinkStyling.selection.value;

                // Configure group exclusivity mode
                mpModel->mHyperlinkSelectionManager.setGroupExclusive(group, mCurrentHyperlinkStyling.selection.exclusive);

                // Register the link with the selection manager
                mpModel->mHyperlinkSelectionManager.setSelected(group, value, mCurrentHyperlinkStyling.selection.selected);

                // Update link selection state (visual styling will be applied when link closes)
                setLinkSelected(mCurrentHyperlinkLinkId, mCurrentHyperlinkStyling.selection.selected);
                if (mCurrentHyperlinkStyling.selection.selected) {
                    setLinkState(mCurrentHyperlinkLinkId, Mudlet::HyperlinkStyling::StateSelected);
                }
#if defined(DEBUG_OSC_PROCESSING)
                qDebug() << "[OSC] Link" << mCurrentHyperlinkLinkId << "initialized with selection state:" << "group=" << group << "value=" << value
                         << "selected=" << mCurrentHyperlinkStyling.selection.selected << "disabled=" << mCurrentHyperlinkStyling.selection.disabled;
#endif
            }

            // Here and not when it closes: its characters take this state as they are built, and outrank being selected
            if (mCurrentHyperlinkStyling.selection.disabled) {
                setLinkState(mCurrentHyperlinkLinkId, Mudlet::HyperlinkStyling::StateDisabled);
            }

#if defined(DEBUG_OSC_PROCESSING)
            qDebug().noquote() << "[OSC] Hyperlink activated:" << rawUrl.left(50) + (rawUrl.length() > 50 ? "..." : "");
#endif
            mHyperlinkActive = true;
            mHyperlinkEnclosingMxpLinkId = (!mpParseConfig && mpHost->mMxpClient.isInLinkMode()) ? mpHost->mMxpClient.linkId() : 0;

            // Record start position for visibility manager registration
            // Use mMudLine.length() since that's where link text will be added
            // (mMudLine is the current line being built, lineBuffer contains completed lines)
            mCurrentHyperlinkStartLine = static_cast<int>(lineBuffer.size()) - 1;
            mCurrentHyperlinkStartColumn = mMudLine.length();
            mCurrentHyperlinkStartsAfterHeldText = !mServerWrapPendingLine.isEmpty();
            mCurrentHyperlinkText.clear();

#if defined(DEBUG_OSC_PROCESSING)
            qDebug() << "[OSC] Hyperlink start position: line" << mCurrentHyperlinkStartLine << "column" << mCurrentHyperlinkStartColumn;
#endif
        }
        break;
    }
    default:
        qDebug().noquote().nospace() << "TBuffer::decodeOSC(\"" << sequence << "\") ERROR - Unhandled <OSC>?...<ST> code, Mudlet will ignore it.";
    }
}

QString TBuffer::appendQueryParameters(const QString& uri, const QMap<QString, QString>& parameters)
{
    if (parameters.isEmpty()) {
        return uri;
    }

    QString result = uri;
    bool hasExistingParams = uri.contains(qsl("?"));
    QString separator = hasExistingParams ? qsl("&") : qsl("?");

    QStringList paramStrings;
    for (auto it = parameters.constBegin(); it != parameters.constEnd(); ++it) {
        QString key = QUrl::toPercentEncoding(it.key());
        QString value = QUrl::toPercentEncoding(it.value());
        paramStrings.append(qsl("%1=%2").arg(key, value));
    }

    if (!paramStrings.isEmpty()) {
        result += separator + paramStrings.join(qsl("&"));
    }

    return result;
}

bool TBuffer::parseUriQueryParameters(const QString& uri, Mudlet::HyperlinkStyling& styling, QMap<QString, QString>& parameters)
{
    parameters.clear();

#if defined(DEBUG_OSC_PROCESSING)
    qDebug() << "[OSC] parseUriQueryParameters called with uri:" << uri;
#endif

    // Find the query string part after '?'
    int queryStart = uri.indexOf('?');
    if (queryStart == -1) {
#if defined(DEBUG_OSC_PROCESSING)
        qDebug() << "[OSC] No query parameters found in URI";
#endif
        return true; // No query parameters is not an error
    }

    QString queryString = uri.mid(queryStart + 1);
#if defined(DEBUG_OSC_PROCESSING)
    qDebug() << "[OSC] Query string:" << queryString;
#endif

    // Extract config= and preset= from the query string. The split leaves the query undecoded
    // and only the values taken from it are decoded (RFC 3986 2.4): decoding the whole query
    // first would turn an escaped name - %63%6F%6E%66%69%67, the escape servers are told to use
    // for a literal "config" in a web URL - back into "config" and consume it as styling. So a
    // key counts as reserved only when it is raw and literal, which is the same key decodeOSC()
    // compares when deciding what to strip out of the URL it opens.
    QString configJson;
    QString presetName;

    for (const auto& parameter : splitOscQueryParameters(queryString)) {
        if (!parameter.hasSeparator) {
            continue;
        }
        if (parameter.key == qsl("config")) {
            // Only an object counts, which is the same thing the split brace-scans for. Without
            // this a second "config" carrying anything else - an empty value, or a word - would
            // overwrite a valid one earlier in the query and take its styling with it
            const QString value = QUrl::fromPercentEncoding(parameter.value.toUtf8());
            if (value.trimmed().startsWith('{')) {
                configJson = value;
            }
        } else if (parameter.key == qsl("preset")) {
            presetName = QUrl::fromPercentEncoding(parameter.value.toUtf8());
        }
    }

#if defined(DEBUG_OSC_PROCESSING)
    if (!configJson.isEmpty()) {
        qDebug() << "[OSC] Extracted config JSON:" << configJson;
    }
    if (!presetName.isEmpty()) {
        qDebug() << "[OSC] Found preset:" << presetName;
    }
#endif

    if (!presetName.isEmpty() || !configJson.isEmpty()) {
        QJsonObject baseConfig;

        if (!presetName.isEmpty() && mpModel) {
            baseConfig = mpModel->mHyperlinkCompactManager.getPreset(presetName);
#if defined(DEBUG_OSC_PROCESSING)
            if (!baseConfig.isEmpty()) {
                qDebug() << "[OSC] Resolved preset" << presetName;
            } else {
                qDebug() << "[OSC] Preset" << presetName << "not found or empty";
            }
#endif
        } else {
#if defined(DEBUG_OSC_PROCESSING)
            if (!presetName.isEmpty()) {
                qDebug() << "[OSC] Cannot resolve preset - no console model";
            }
#endif
        }

        // Merge with override config if present
        if (!configJson.isEmpty()) {
            QJsonParseError parseError;
            QJsonDocument overrideDoc = QJsonDocument::fromJson(configJson.toUtf8(), &parseError);

            if (parseError.error == QJsonParseError::NoError && overrideDoc.isObject()) {
                QJsonObject overrideConfig = overrideDoc.object();

                if (!baseConfig.isEmpty() && mpModel) {
                    // Deep merge: override takes precedence
                    baseConfig = mpModel->mHyperlinkCompactManager.mergeConfigs(baseConfig, overrideConfig);
#if defined(DEBUG_OSC_PROCESSING)
                    qDebug() << "[OSC] Merged preset with override config";
#endif
                } else {
                    baseConfig = overrideConfig;
                }
            }
        }

        // Parse the final merged config
        if (!baseConfig.isEmpty()) {
            QJsonDocument finalDoc(baseConfig);
            QString finalJson = QString::fromUtf8(finalDoc.toJson(QJsonDocument::Compact));
            return parseJsonHyperlinkConfig(finalJson, parameters, styling);
        }
    }

#if defined(DEBUG_OSC_PROCESSING)
    qDebug() << "[OSC] Parsed JSON parameters:" << parameters;
#endif

    return true;
}

QJsonObject TBuffer::expandJsonShorthands(const QJsonObject& obj)
{
    if (!mpModel) {
        return obj; // No manager available, return unchanged
    }

    QJsonObject result;

    for (auto it = obj.begin(); it != obj.end(); ++it) {
        QString originalKey = it.key();
        QJsonValue value = it.value();

        QMap<QString, QString> singleKeyMap;
        singleKeyMap.insert(originalKey, qsl("placeholder")); // Value doesn't matter for key expansion
        QMap<QString, QString> expandedMap = mpModel->mHyperlinkCompactManager.expandShorthand(singleKeyMap);

        // Guard against empty or multi-key expanded maps to prevent assertion/UB
        QString resultKey;
        if (expandedMap.isEmpty()) {
            // No expansion occurred - use original key
            resultKey = originalKey;
        } else if (expandedMap.size() == 1) {
            // Normal case - single expanded key
            resultKey = expandedMap.firstKey();
        } else {
            // Unexpected: multiple keys from single input - use first deterministically and log
            resultKey = expandedMap.firstKey();
#if defined(DEBUG_OSC_PROCESSING)
            qWarning() << "[OSC] expandShorthand returned multiple keys for single input:" << originalKey << "-> expanded to:" << expandedMap.keys() << "using first key:" << resultKey;
#endif
        }

        // Recursively expand nested objects
        QJsonValue resultValue = value.isObject() ? expandJsonShorthands(value.toObject()) : value;

        // Handle duplicate keys by merging objects (e.g., both "style" and "s" -> "style")
        if (result.contains(resultKey) && result[resultKey].isObject() && resultValue.isObject()) {
            // Merge the objects using the compact manager's deep merge functionality
            QJsonObject existing = result[resultKey].toObject();
            QJsonObject toAdd = resultValue.toObject();

            // When both shorthand and full names exist, shorthand takes precedence
            result[resultKey] = mpModel->mHyperlinkCompactManager.mergeConfigs(toAdd, existing);
        } else {
            result[resultKey] = resultValue;
        }
    }

    return result;
}

bool TBuffer::parseJsonHyperlinkConfig(const QString& jsonString, QMap<QString, QString>& parameters, Mudlet::HyperlinkStyling& styling, QString* errorDetails)
{
#if defined(DEBUG_OSC_PROCESSING)
    qDebug() << "[OSC] parseJsonHyperlinkConfig called with jsonString:" << jsonString;
#endif

    QJsonParseError parseError;
    QJsonDocument doc = QJsonDocument::fromJson(jsonString.toUtf8(), &parseError);

    if (parseError.error != QJsonParseError::NoError) {
#if defined(DEBUG_OSC_PROCESSING)
        qDebug() << "[OSC] JSON parse error:" << parseError.errorString();
#endif
        return false;
    }

    if (!doc.isObject()) {
#if defined(DEBUG_OSC_PROCESSING)
        qDebug() << "[OSC] JSON root is not an object";
#endif
        return false;
    }

    QJsonObject root = doc.object();

    // Expand shorthands in the JSON object (recursive)
    root = expandJsonShorthands(root);

#if defined(DEBUG_OSC_PROCESSING)
    qDebug() << "[OSC] After expansion, root contains:" << root.keys();
    qDebug() << "[OSC] Has 'menu':" << root.contains(qsl("menu"));
    qDebug() << "[OSC] Has 'tooltip':" << root.contains(qsl("tooltip"));
#endif

    if (root.contains(qsl("style")) && root[qsl("style")].isObject()) {
        QJsonObject styleObj = root[qsl("style")].toObject();
        parseJsonStyleToHyperlinkStyling(styleObj, styling);
#if defined(DEBUG_OSC_PROCESSING)
        qDebug() << "[OSC] Style parsed directly from JSON";
#endif
    }

    if (root.contains(qsl("menu")) && root[qsl("menu")].isArray()) {
        QJsonArray menuArray = root[qsl("menu")].toArray();
        mCurrentHyperlinkMenu = jsonMenuArrayToList(menuArray);
        if (!mCurrentHyperlinkMenu.isEmpty()) {
            // Enable custom styling for links with menus
            styling.hasCustomStyling = true;
#if defined(DEBUG_OSC_PROCESSING)
            qDebug() << "[OSC] Menu items:" << mCurrentHyperlinkMenu;
#endif
        }
    }

    if (root.contains(qsl("tooltip")) && root[qsl("tooltip")].isString()) {
        parameters.insert(qsl("tooltip"), root[qsl("tooltip")].toString());
        // Enable custom styling for links with tooltips
        styling.hasCustomStyling = true;
#if defined(DEBUG_OSC_PROCESSING)
        qDebug() << "[OSC] Tooltip parameter added:" << root[qsl("tooltip")].toString();
#endif
    }

    if (root.contains(qsl("title"))) {
        QJsonValue titleValue = root[qsl("title")];
        if (titleValue.isString()) {
            styling.menuTitle = UntrustedText::forAuthoredText(titleValue.toString());
#if defined(DEBUG_OSC_PROCESSING)
            qDebug() << "[OSC] Title parameter added:" << titleValue.toString();
#endif
        } else if (titleValue.isObject()) {
            QJsonObject titleObj = titleValue.toObject();
            if (titleObj.contains(qsl("text")) && titleObj[qsl("text")].isString()) {
                styling.menuTitle = UntrustedText::forAuthoredText(titleObj[qsl("text")].toString());
            }
            if (titleObj.contains(qsl("style")) && titleObj[qsl("style")].isObject()) {
                parseJsonStateStyle(titleObj[qsl("style")].toObject(), styling.menuTitleStyle);
            }
#if defined(DEBUG_OSC_PROCESSING)
            qDebug() << "[OSC] Title object parsed - text:" << styling.menuTitle << "hasColor:" << styling.menuTitleStyle.hasForegroundColor;
#endif
        }
    }

    if (root.contains(qsl("selection")) && root[qsl("selection")].isObject()) {
        QJsonObject selectionObj = root[qsl("selection")].toObject();
        parseJsonSelectionConfig(selectionObj, styling.selection);
#if defined(DEBUG_OSC_PROCESSING)
        qDebug() << "[OSC] Selection config parsed from JSON";
#endif
    }

    if (root.contains(qsl("visibility")) && root[qsl("visibility")].isObject()) {
        QJsonObject visibilityObj = root[qsl("visibility")].toObject();
        if (!parseVisibilityFromJson(visibilityObj, styling.visibility)) {
            qWarning() << "TBuffer::parseJsonHyperlinkConfig: Failed to parse visibility settings (continuing with other config)";
            // Non-fatal: visibility settings ignored but other config parts still apply
        }
#if defined(DEBUG_OSC_PROCESSING)
        qDebug() << "[OSC] Visibility config parsed from JSON";
#endif
    }

    if (root.contains(qsl("spoiler"))) {
        styling.isSpoiler = jsonBoolValue(root[qsl("spoiler")]).value_or(styling.isSpoiler);
        if (styling.isSpoiler) {
            styling.hasCustomStyling = true;

            if (!styling.hasBackgroundColor) {
                QColor spoilerBackground = mBackGroundColor;

                qreal luminance = 0.2126 * spoilerBackground.redF() + 0.7152 * spoilerBackground.greenF() + 0.0722 * spoilerBackground.blueF();

                QColor originalBackground = spoilerBackground;

                if (luminance < 0.5) {
                    if (luminance < 0.1) {
                        spoilerBackground = QColor(40, 40, 40);
                    } else {
                        spoilerBackground = spoilerBackground.lighter(140);
                    }
                } else {
                    spoilerBackground = spoilerBackground.darker(140);
                }

                styling.backgroundColor = spoilerBackground;
                styling.hasBackgroundColor = true;

#if defined(DEBUG_OSC_PROCESSING)
                qDebug() << "[OSC] EARLY SPOILER BACKGROUND: Generated" << spoilerBackground.name() << "from original" << originalBackground.name() << "luminance:" << luminance;
#endif
            }
        }
#if defined(DEBUG_OSC_PROCESSING)
        qDebug() << "[OSC] Spoiler config parsed from JSON:" << styling.isSpoiler;
#endif
    }

    if (root.contains(qsl("disabled"))) {
        styling.selection.disabled = styling.selection.disabled || jsonBoolValue(root[qsl("disabled")]).value_or(false);
#if defined(DEBUG_OSC_PROCESSING)
        qDebug() << "[OSC] Disabled config parsed from JSON:" << styling.selection.disabled;
#endif
    }
    if (styling.selection.disabled) {
        styling.hasCustomStyling = true;
    }

    if (styling.isSpoiler) {
        if (!parameters.contains(qsl("tooltip"))) {
            parameters.insert(qsl("tooltip"), QObject::tr("Click to reveal"));
            styling.hasCustomStyling = true;
#if defined(DEBUG_OSC_PROCESSING)
            qDebug() << "[OSC] Auto-generated spoiler tooltip: Click to reveal for link - disabled:" << styling.selection.disabled;
#endif
        }
#if defined(DEBUG_OSC_PROCESSING)
        // NOLINTNEXTLINE(readability/braces) - else is conditional on DEBUG_OSC_PROCESSING
        else {
            qDebug() << "[OSC] Spoiler link has explicit tooltip:" << parameters.value(qsl("tooltip"));
        }
#endif
    }

#if defined(DEBUG_OSC_PROCESSING)
    qDebug() << "[OSC] JSON converted to parameters:" << parameters;
#endif

    return true;
}

QStringList TBuffer::jsonMenuArrayToList(const QJsonArray& menuArray)
{
    QStringList menuItems;

    for (const QJsonValue& item : menuArray) {
        if (item.isString() && item.toString() == qsl("-")) {
            // Separator
            menuItems << qsl("Separator") << qsl("-");
        } else if (item.isObject()) {
            QJsonObject menuObj = item.toObject();
            // Each menu object should have one key-value pair: label -> command
            for (auto it = menuObj.begin(); it != menuObj.end(); ++it) {
                // An empty command would send a blank line, which a server writes as send:
                if (it.value().isString() && !it.value().toString().isEmpty()) {
                    menuItems << it.key() << it.value().toString();
                }
            }
        }
    }

    return menuItems;
}

void TBuffer::parseJsonStateStyle(const QJsonObject& stateObj, Mudlet::HyperlinkStyling::StateStyle& stateStyle)
{
    bool hasAnyCustomStyling = false;

    if (stateObj.contains(qsl("color")) && stateObj[qsl("color")].isString()) {
        QColor color = parseColorValue(stateObj[qsl("color")].toString());
        if (color.isValid()) {
            stateStyle.foregroundColor = color;
            stateStyle.hasForegroundColor = true;
            hasAnyCustomStyling = true;
        }
    }

    if (stateObj.contains(qsl("bg")) && stateObj[qsl("bg")].isString()) {
        QColor color = parseColorValue(stateObj[qsl("bg")].toString());
        if (color.isValid()) {
            stateStyle.backgroundColor = color;
            stateStyle.hasBackgroundColor = true;
            hasAnyCustomStyling = true;
        }
    }

    // Also support full CSS property name
    if (stateObj.contains(qsl("background-color")) && stateObj[qsl("background-color")].isString()) {
        QColor color = parseColorValue(stateObj[qsl("background-color")].toString());
        if (color.isValid()) {
            stateStyle.backgroundColor = color;
            stateStyle.hasBackgroundColor = true;
            hasAnyCustomStyling = true;
        }
    }

    if (const auto bold = jsonBoolValue(stateObj[qsl("bold")])) {
        stateStyle.isBold = *bold;
        stateStyle.namesBold = true;
        hasAnyCustomStyling = true;
    }

    if (const auto italic = jsonBoolValue(stateObj[qsl("italic")])) {
        stateStyle.isItalic = *italic;
        stateStyle.namesItalic = true;
        hasAnyCustomStyling = true;
    }

    if (stateObj.contains(qsl("underline"))) {
        QJsonValue underlineVal = stateObj[qsl("underline")];
        if (const auto underlined = jsonBoolValue(underlineVal)) {
            stateStyle.isUnderlined = *underlined;
            stateStyle.namesUnderline = true;
            if (stateStyle.isUnderlined) {
                stateStyle.underlineStyle = Mudlet::HyperlinkStyling::UnderlineSolid;
            }
            hasAnyCustomStyling = true;
        } else if (underlineVal.isString()) {
            stateStyle.isUnderlined = true;
            stateStyle.namesUnderline = true;
            QString style = underlineVal.toString().toLower();
            if (style == qsl("wavy")) {
                stateStyle.underlineStyle = Mudlet::HyperlinkStyling::UnderlineWavy;
            } else if (style == qsl("dotted")) {
                stateStyle.underlineStyle = Mudlet::HyperlinkStyling::UnderlineDotted;
            } else if (style == qsl("dashed")) {
                stateStyle.underlineStyle = Mudlet::HyperlinkStyling::UnderlineDashed;
            } else {
                stateStyle.underlineStyle = Mudlet::HyperlinkStyling::UnderlineSolid;
            }
            hasAnyCustomStyling = true;
        }
    }

    if (stateObj.contains(qsl("overline"))) {
        QJsonValue overlineVal = stateObj[qsl("overline")];
        if (const auto overlined = jsonBoolValue(overlineVal)) {
            stateStyle.isOverlined = *overlined;
            stateStyle.namesOverline = true;
            hasAnyCustomStyling = true;
        } else if (overlineVal.isString()) {
            stateStyle.isOverlined = true;
            stateStyle.namesOverline = true;
            hasAnyCustomStyling = true;
        }
    }

    if (stateObj.contains(qsl("strikethrough"))) {
        QJsonValue strikeVal = stateObj[qsl("strikethrough")];
        if (const auto struckOut = jsonBoolValue(strikeVal)) {
            stateStyle.isStrikeOut = *struckOut;
            stateStyle.namesStrikeOut = true;
            hasAnyCustomStyling = true;
        } else if (strikeVal.isString()) {
            stateStyle.isStrikeOut = true;
            stateStyle.namesStrikeOut = true;
            hasAnyCustomStyling = true;
        }
    }

    if (stateObj.contains(qsl("text-decoration-color")) && stateObj[qsl("text-decoration-color")].isString()) {
        QColor decorationColor = parseColorValue(stateObj[qsl("text-decoration-color")].toString());
        if (decorationColor.isValid()) {
            stateStyle.underlineColor = decorationColor;
            stateStyle.hasUnderlineColor = true;
            stateStyle.overlineColor = decorationColor;
            stateStyle.hasOverlineColor = true;
            stateStyle.strikeoutColor = decorationColor;
            stateStyle.hasStrikeoutColor = true;
            hasAnyCustomStyling = true;
        }
    }

    stateStyle.hasCustomStyling = hasAnyCustomStyling;
}

void TBuffer::parseJsonSelectionConfig(const QJsonObject& selectionObj, Mudlet::HyperlinkStyling::SelectionSettings& settings)
{
    if (selectionObj.contains(qsl("group")) && selectionObj[qsl("group")].isString()) {
        settings.group = selectionObj[qsl("group")].toString();
        settings.hasSelectionSettings = true;
    }

    if (selectionObj.contains(qsl("value")) && selectionObj[qsl("value")].isString()) {
        settings.value = selectionObj[qsl("value")].toString();
    }

    if (selectionObj.contains(qsl("toggle"))) {
        settings.toggle = jsonBoolValue(selectionObj[qsl("toggle")]).value_or(settings.toggle);
    }

    if (selectionObj.contains(qsl("selected"))) {
        settings.selected = jsonBoolValue(selectionObj[qsl("selected")]).value_or(settings.selected);
    }

    if (selectionObj.contains(qsl("exclusive"))) {
        settings.exclusive = jsonBoolValue(selectionObj[qsl("exclusive")]).value_or(settings.exclusive);
    }

    if (selectionObj.contains(qsl("disabled"))) {
        settings.disabled = jsonBoolValue(selectionObj[qsl("disabled")]).value_or(settings.disabled);
    }
}

bool TBuffer::parseVisibilityFromJson(const QJsonObject& visibilityObj, Mudlet::HyperlinkStyling::VisibilitySettings& settings)
{
    if (!visibilityObj.contains(qsl("action"))) {
        return true; // No action specified = no visibility settings
    }

    // Parse action field (can be string or array of strings)
    QJsonValue actionValue = visibilityObj[qsl("action")];
#if defined(DEBUG_OSC_PROCESSING)
    qWarning() << "[OSC] Visibility action value:" << actionValue << "isString:" << actionValue.isString();
#endif
    if (actionValue.isString()) {
        QString actionStr = actionValue.toString().toLower();
#if defined(DEBUG_OSC_PROCESSING)
        qWarning() << "[OSC] Action string:" << actionStr;
#endif
        if (actionStr == qsl("conceal")) {
            settings.action = Mudlet::HyperlinkStyling::VisibilitySettings::Action::Conceal;
            settings.isConcealed = false; // Start visible, will be concealed later
        } else if (actionStr == qsl("reveal")) {
#if defined(DEBUG_OSC_PROCESSING)
            qWarning() << "[OSC] FOUND REVEAL ACTION - setting isConcealed=true";
#endif
            settings.action = Mudlet::HyperlinkStyling::VisibilitySettings::Action::Reveal;
            settings.isConcealed = true; // Start concealed, will be revealed later
#if defined(DEBUG_OSC_PROCESSING)
            qWarning() << "[OSC] Setting reveal action: isConcealed=true, action=Reveal";
#endif
        } else if (actionStr == qsl("revealthenconceal") || actionStr == qsl("reveal-then-conceal")) {
            settings.action = Mudlet::HyperlinkStyling::VisibilitySettings::Action::RevealThenConceal;
            settings.isConcealed = true; // Start concealed, reveal after delay, then conceal on click
        } else {
            qWarning() << "TBuffer::parseVisibilityFromJson: Invalid action string:" << actionStr << "(ignoring visibility settings)";
            settings.hasVisibilitySettings = false;
            return true; // Non-fatal: allow other config parts to apply
        }
    } else if (actionValue.isArray()) {
        QJsonArray actionArray = actionValue.toArray();
        if (actionArray.size() == 2 && actionArray[0].isString() && actionArray[0].toString().toLower() == qsl("reveal") && actionArray[1].isString()
            && actionArray[1].toString().toLower() == qsl("conceal")) {
            settings.action = Mudlet::HyperlinkStyling::VisibilitySettings::Action::RevealThenConceal;
            settings.isConcealed = true; // Start concealed, reveal after delay, then conceal on click
        } else {
            qWarning() << "TBuffer::parseVisibilityFromJson: Invalid action array (expected [\"reveal\", \"conceal\"]) (ignoring visibility settings)";
            settings.hasVisibilitySettings = false;
            return true; // Non-fatal: allow other config parts to apply
        }
    } else {
        qWarning() << "TBuffer::parseVisibilityFromJson: Action must be string or array (ignoring visibility settings)";
        settings.hasVisibilitySettings = false;
        return true; // Non-fatal: allow other config parts to apply
    }

    settings.hasVisibilitySettings = true;

    // Parse delay (optional)
    if (visibilityObj.contains(qsl("delay"))) {
        QJsonValue delayValue = visibilityObj[qsl("delay")];
        if (delayValue.isDouble()) {
            double delayDouble = delayValue.toDouble();
            if (delayDouble < 0) {
                qWarning() << "TBuffer::parseVisibilityFromJson: Delay cannot be negative:" << delayDouble << "(using 0)";
                settings.delayMs = 0;
            } else if (delayDouble > Mudlet::HyperlinkStyling::VisibilitySettings::MaxDelayMs) {
                qWarning() << "TBuffer::parseVisibilityFromJson: Delay exceeds maximum (" << Mudlet::HyperlinkStyling::VisibilitySettings::MaxDelayMs << "ms):" << delayDouble
                           << "(clamping to maximum)";
                settings.delayMs = Mudlet::HyperlinkStyling::VisibilitySettings::MaxDelayMs;
            } else {
                settings.delayMs = static_cast<quint32>(delayDouble);
            }
        }
    }

    // Parse wholeline (optional)
    if (visibilityObj.contains(qsl("wholeline"))) {
        settings.deletesEntireLine = jsonBoolValue(visibilityObj[qsl("wholeline")]).value_or(settings.deletesEntireLine);
    }

    // Parse expire triggers (optional)
    if (visibilityObj.contains(qsl("expire")) && visibilityObj[qsl("expire")].isObject()) {
        QJsonObject expireObj = visibilityObj[qsl("expire")].toObject();

        if (expireObj.contains(qsl("input"))) {
            settings.expireOnInput = jsonBoolValue(expireObj[qsl("input")]).value_or(settings.expireOnInput);
        }

        if (expireObj.contains(qsl("prompt"))) {
            settings.expireOnPrompt = jsonBoolValue(expireObj[qsl("prompt")]).value_or(settings.expireOnPrompt);
        }

        if (expireObj.contains(qsl("output"))) {
            settings.expireOnOutput = jsonBoolValue(expireObj[qsl("output")]).value_or(settings.expireOnOutput);
        }

        if (expireObj.contains(qsl("outputDelay"))) {
            QJsonValue outputDelayValue = expireObj[qsl("outputDelay")];
            if (outputDelayValue.isDouble()) {
                double delayDouble = outputDelayValue.toDouble();
                if (delayDouble < 0) {
                    qWarning() << "TBuffer::parseVisibilityFromJson: outputDelay cannot be negative:" << delayDouble << "(using 0)";
                    settings.outputDelayMs = 0;
                } else if (delayDouble > Mudlet::HyperlinkStyling::VisibilitySettings::MaxDelayMs) {
                    qWarning() << "TBuffer::parseVisibilityFromJson: outputDelay exceeds maximum (" << Mudlet::HyperlinkStyling::VisibilitySettings::MaxDelayMs << "ms):" << delayDouble
                               << "(clamping to maximum)";
                    settings.outputDelayMs = Mudlet::HyperlinkStyling::VisibilitySettings::MaxDelayMs;
                } else {
                    settings.outputDelayMs = static_cast<quint32>(delayDouble);
                }
            }
        }
    }

    return true;
}

bool TBuffer::parseVisibilitySettings(const QString& jsonString, Mudlet::HyperlinkStyling::VisibilitySettings& settings, QString* errorDetails)
{
    QJsonParseError parseError;
    QJsonDocument doc = QJsonDocument::fromJson(jsonString.toUtf8(), &parseError);

    if (parseError.error != QJsonParseError::NoError) {
        if (errorDetails) {
            *errorDetails = qsl("JSON parse error: %1").arg(parseError.errorString());
        }
        return false;
    }

    if (!doc.isObject()) {
        if (errorDetails) {
            *errorDetails = qsl("Root must be a JSON object");
        }
        return false;
    }

    QJsonObject root = doc.object();
    if (!root.contains(qsl("visibility"))) {
        // No visibility settings = success
        return true;
    }

    if (!root[qsl("visibility")].isObject()) {
        if (errorDetails) {
            *errorDetails = qsl("'visibility' field must be an object");
        }
        return false;
    }

    bool success = parseVisibilityFromJson(root[qsl("visibility")].toObject(), settings);
    if (!success) {
        if (errorDetails) {
            if (errorDetails->isEmpty()) {
                *errorDetails = qsl("Failed to parse visibility settings (non-fatal)");
            }
            // When errorDetails is provided, treat as warning only
            return true;
        }
    }

    return success;
}

void TBuffer::clearLinkIndices(int lineNumber, int startColumn, int length)
{
    if (lineNumber < 0 || lineNumber >= static_cast<int>(buffer.size())) {
#if defined(DEBUG_OSC_PROCESSING)
        qDebug() << "[OSC] clearLinkIndices: invalid line number" << lineNumber << "buffer size:" << buffer.size();
#endif
        return;
    }

    if (length <= 0) {
#if defined(DEBUG_OSC_PROCESSING)
        qDebug() << "[OSC] clearLinkIndices: non-positive length" << length << "- returning early";
#endif
        return;
    }

    // Blanked, the text would keep the look of a pointer, press or caret on it, which no redraw reaches until it is shown
    QSet<int> heldLinks;
    for (int col = std::max(0, startColumn), end = std::min(static_cast<int>(buffer[lineNumber].size()), startColumn + length); col < end; ++col) {
        if (const int id = std::as_const(buffer[lineNumber])[col].linkIndex(); id && getLinkState(id) != restingState(id)) {
            heldLinks.insert(id);
        }
    }
    for (const int id : std::as_const(heldLinks)) {
        drawLinkCharacters(id, drawingFor(id, restingState(id)), lineNumber);
    }

    materialisePreTriggerPassLine(lineNumber);
    std::vector<TChar>& line = buffer[lineNumber].expand();

    // Extra safety: ensure we don't go out of bounds
    if (line.empty()) {
#if defined(DEBUG_OSC_PROCESSING)
        qDebug() << "[OSC] clearLinkIndices: line" << lineNumber << "is empty";
#endif
        return;
    }

    startColumn = std::max(0, std::min(startColumn, static_cast<int>(line.size())));

    int endColumn = std::min(static_cast<int>(line.size()), startColumn + std::max(0, length));

#if defined(DEBUG_OSC_PROCESSING)
    qDebug() << "[OSC] clearLinkIndices: line" << lineNumber << "startCol" << startColumn << "length" << length << "endCol" << endColumn << "lineSize" << line.size();
#endif

    for (int col = startColumn; col < endColumn; ++col) {
        // Additional bounds check inside the loop
        if (col >= static_cast<int>(line.size())) {
            break;
        }
        int oldLinkIndex = line[col].mLinkIndex;
        line[col].mLinkIndex = 0;
#if defined(DEBUG_OSC_PROCESSING)
        if (oldLinkIndex != 0) {
            qDebug() << "[OSC] clearLinkIndices: cleared column" << col << "from linkIndex" << oldLinkIndex << "to 0";
        }
#endif
    }
}

void TBuffer::restoreLinkIndices(int lineNumber, int startColumn, int length, int linkId)
{
    if (lineNumber < 0 || lineNumber >= static_cast<int>(buffer.size())) {
        return;
    }

    if (length <= 0) {
#if defined(DEBUG_OSC_PROCESSING)
        qDebug() << "[OSC] restoreLinkIndices: non-positive length" << length << "- returning early";
#endif
        return;
    }

    materialisePreTriggerPassLine(lineNumber);
    std::vector<TChar>& line = buffer[lineNumber].expand();

    // Extra safety: ensure we don't go out of bounds
    if (line.empty()) {
#if defined(DEBUG_OSC_PROCESSING)
        qDebug() << "[OSC] restoreLinkIndices: line" << lineNumber << "is empty";
#endif
        return;
    }

    startColumn = std::max(0, std::min(startColumn, static_cast<int>(line.size())));

    int endColumn = std::min(static_cast<int>(line.size()), startColumn + std::max(0, length));

    for (int col = startColumn; col < endColumn; ++col) {
        // Additional bounds check inside the loop
        if (col >= static_cast<int>(line.size())) {
            break;
        }
        line[col].mLinkIndex = linkId;
    }

#if defined(DEBUG_OSC_PROCESSING)
    qDebug() << "[OSC] Link" << linkId << "restored";
#endif
}

void TBuffer::parseJsonStyleToHyperlinkStyling(const QJsonObject& styleObj, Mudlet::HyperlinkStyling& styling)
{
#if defined(DEBUG_OSC_PROCESSING)
    qDebug() << "[OSC] parseJsonStyleToHyperlinkStyling called with JSON object";
#endif

    // Parse base style properties directly into the default state
    Mudlet::HyperlinkStyling::StateStyle baseStyle;
    parseJsonStateStyle(styleObj, baseStyle);

    // Apply base style to the main styling object
    if (baseStyle.hasForegroundColor) {
        styling.foregroundColor = baseStyle.foregroundColor;
        styling.hasForegroundColor = true;
    }

    if (baseStyle.hasBackgroundColor) {
        styling.backgroundColor = baseStyle.backgroundColor;
        styling.hasBackgroundColor = true;
    }

    styling.isBold = baseStyle.isBold;
    styling.isItalic = baseStyle.isItalic;
    styling.isUnderlined = baseStyle.isUnderlined;
    styling.underlineStyle = baseStyle.underlineStyle;
    styling.isOverlined = baseStyle.isOverlined;
    styling.namesBold = baseStyle.namesBold;
    styling.namesItalic = baseStyle.namesItalic;
    styling.namesUnderline = baseStyle.namesUnderline;
    styling.namesStrikeOut = baseStyle.namesStrikeOut;
    styling.namesOverline = baseStyle.namesOverline;

    // CRITICAL: Set custom styling flags if any base properties were found
    if (baseStyle.hasCustomStyling) {
        styling.hasCustomStyling = true;
        styling.hasBaseCustomStyling = true;
    }
    styling.isStrikeOut = baseStyle.isStrikeOut;

    if (baseStyle.hasUnderlineColor) {
        styling.underlineColor = baseStyle.underlineColor;
        styling.hasUnderlineColor = true;
    }

    if (baseStyle.hasOverlineColor) {
        styling.overlineColor = baseStyle.overlineColor;
        styling.hasOverlineColor = true;
    }

    if (baseStyle.hasStrikeoutColor) {
        styling.strikeoutColor = baseStyle.strikeoutColor;
        styling.hasStrikeoutColor = true;
    }

    // Parse pseudo-class states
    if (styleObj.contains(qsl("link")) && styleObj[qsl("link")].isObject()) {
        parseJsonStateStyle(styleObj[qsl("link")].toObject(), styling.linkStyle);
    }

    if (styleObj.contains(qsl("visited")) && styleObj[qsl("visited")].isObject()) {
        parseJsonStateStyle(styleObj[qsl("visited")].toObject(), styling.visitedStyle);
    }

    if (styleObj.contains(qsl("hover")) && styleObj[qsl("hover")].isObject()) {
        parseJsonStateStyle(styleObj[qsl("hover")].toObject(), styling.hoverStyle);
    }

    if (styleObj.contains(qsl("active")) && styleObj[qsl("active")].isObject()) {
        parseJsonStateStyle(styleObj[qsl("active")].toObject(), styling.activeStyle);
    }

    if (styleObj.contains(qsl("focus")) && styleObj[qsl("focus")].isObject()) {
        parseJsonStateStyle(styleObj[qsl("focus")].toObject(), styling.focusStyle);
    }

    if (styleObj.contains(qsl("focus-visible")) && styleObj[qsl("focus-visible")].isObject()) {
        parseJsonStateStyle(styleObj[qsl("focus-visible")].toObject(), styling.focusVisibleStyle);
    }

    if (styleObj.contains(qsl("any-link")) && styleObj[qsl("any-link")].isObject()) {
        parseJsonStateStyle(styleObj[qsl("any-link")].toObject(), styling.anyLinkStyle);
    }

    if (styleObj.contains(qsl("selected")) && styleObj[qsl("selected")].isObject()) {
        parseJsonStateStyle(styleObj[qsl("selected")].toObject(), styling.selectedStyle);
    }

    if (styleObj.contains(qsl("disabled")) && styleObj[qsl("disabled")].isObject()) {
        parseJsonStateStyle(styleObj[qsl("disabled")].toObject(), styling.disabledStyle);
    }

    // Update hasCustomStyling flag if any pseudo-class states have custom styling
    if (styling.linkStyle.hasCustomStyling || styling.visitedStyle.hasCustomStyling || styling.hoverStyle.hasCustomStyling || styling.activeStyle.hasCustomStyling
        || styling.focusStyle.hasCustomStyling || styling.focusVisibleStyle.hasCustomStyling || styling.anyLinkStyle.hasCustomStyling || styling.selectedStyle.hasCustomStyling
        || styling.disabledStyle.hasCustomStyling) {
        styling.hasCustomStyling = true;
    }
}

QColor TBuffer::parseColorValue(const QString& value)
{
    QString cleanValue = value.trimmed().toLower();

    // Handle hex colors: #rrggbb (6-digit) or #rgb (3-digit shorthand)
    // Qt's QColor constructor automatically expands 3-digit format (e.g., #f00 -> #ff0000)
    if (cleanValue.startsWith('#')) {
        QColor color(cleanValue);

        if (color.isValid()) {
            return color;
        }
    }

    // Handle named colors
    QColor namedColor(cleanValue);

    if (namedColor.isValid()) {
        return namedColor;
    }

    // Handle rgb() format: rgb(255, 0, 0) or rgb(100%, 0%, 0%)
    // Supports both integer (0-255) and percentage (0%-100%) values
    // Spaces after commas are optional: rgb(255,0,0) works too
    if (cleanValue.startsWith("rgb(") && cleanValue.endsWith(')')) {
        QString rgbContent = cleanValue.mid(4, cleanValue.length() - 5);
        QStringList components = rgbContent.split(',');

        if (components.size() == 3) {
            auto parseComponent = [](const QString& comp, bool& ok) -> int {
                QString trimmed = comp.trimmed();

                if (trimmed.endsWith('%')) {
                    // Percentage value: convert 0-100% to 0-255
                    trimmed.chop(1); // Remove '%'
                    double percent = trimmed.toDouble(&ok);

                    if (ok && percent >= 0.0 && percent <= 100.0) {
                        return qRound(percent * 2.55);
                    }

                    return -1;
                }
                // Integer value: 0-255
                int value = trimmed.toInt(&ok);

                if (ok && value >= 0 && value <= 255) {
                    return value;
                }
                return -1;
            };

            bool ok1, ok2, ok3;
            int r = parseComponent(components[0], ok1);
            int g = parseComponent(components[1], ok2);
            int b = parseComponent(components[2], ok3);

            if (ok1 && ok2 && ok3 && r >= 0 && g >= 0 && b >= 0) {
                return QColor(r, g, b);
            }
        }
    }

    return QColor(); // Invalid color
}

void TBuffer::resetColors()
{
    Host* pHost = mpHost;
    if (!pHost) {
        qWarning() << "TBuffer::resetColors(...) ERROR - Called when mpHost pointer is nullptr";
        return;
    }

    // These should match the corresponding settings in
    // dlgProfilePreferences::slot_resetColors() :
    pHost->mBlack = Qt::black;
    pHost->mLightBlack = Qt::darkGray;
    pHost->mRed = Qt::darkRed;
    pHost->mLightRed = Qt::red;
    pHost->mGreen = Qt::darkGreen;
    pHost->mLightGreen = Qt::green;
    pHost->mBlue = Qt::darkBlue;
    pHost->mLightBlue = Qt::blue;
    pHost->mYellow = Qt::darkYellow;
    pHost->mLightYellow = Qt::yellow;
    pHost->mCyan = Qt::darkCyan;
    pHost->mLightCyan = Qt::cyan;
    pHost->mMagenta = Qt::darkMagenta;
    pHost->mLightMagenta = Qt::magenta;
    pHost->mWhite = Qt::lightGray;
    pHost->mLightWhite = Qt::white;

    // This will refresh the "main" console as it is only this class instance
    // associated with that one that will call this method from the
    // decodeOSC(...) method:
    pHost->applyMainConsoleColors();

    // Also need to update the Lua sub-system's "color_table"
    pHost->updateAnsi16ColorsInTable();
}

void TBuffer::append(const QString& text, int sub_start, int sub_end, const TChar& format, int linkID)
{
    append(text, sub_start, sub_end, format.foreground(), format.background(), format.mFlags, linkID);
}

// A link index only means anything to the store that issued it, so an index from
// another buffer is registered here and swapped for one of ours. The caller owns
// remappedLinkIds, so one source index maps to one of ours for the whole of the
// text being brought over, however many separate runs of it that text has.
int TBuffer::remapLinkId(const TLinkStore& sourceLinkStore, const int sourceLinkId, QHash<int, int>& remappedLinkIds, const int line)
{
    if (sourceLinkId <= 0) {
        return 0;
    }

    int destLinkId = remappedLinkIds.value(sourceLinkId);
    if (destLinkId > 0) {
        return destLinkId;
    }

    // a reference of this store's own, so freeing either store's leaves the other link working
    QVector<int> luaReference;
    for (const int sourceReference : sourceLinkStore.getReference(sourceLinkId)) {
        luaReference.append(mpHost && sourceReference > 0 ? mpHost->mLuaInterpreter.duplicateLuaRegistryIndex(sourceReference) : 0);
    }

    destLinkId = addLinkToStore(sourceLinkStore.getLinksConst(sourceLinkId), sourceLinkStore.getHintsConst(sourceLinkId), luaReference, sourceLinkStore.getExpireName(sourceLinkId), line);
    if (sourceLinkStore.hasStyling(sourceLinkId)) {
        mLinkStore.setStyling(destLinkId, sourceLinkStore.getStyling(sourceLinkId));
    }
    return remappedLinkIds.insert(sourceLinkId, destLinkId).value();
}

void TBuffer::appendFormatted(const QString& text, const std::vector<TChar>& formatting, const TLinkStore& sourceLinkStore)
{
    if (text.isEmpty()) {
        return;
    }

    // Ensure we have a line to append to BEFORE computing line indices
    if (buffer.empty()) {
        appendEmptyLine();
    }

    // Check for text/formatting size mismatch - this is a programming error
    if (text.size() != static_cast<qsizetype>(formatting.size())) {
        qWarning() << "TBuffer::appendFormatted: text size" << text.size() << "differs from formatting size" << formatting.size()
                   << "- missing entries get default formatting and extra ones are ignored";
    }

    const int lastLineBeforeWrap = buffer.size() - 1;
    const int lastLineLength = lineBuffer.at(lastLineBeforeWrap).size();

    materialisePreTriggerPassLine(lastLineBeforeWrap);

    bool firstChar = lineBuffer.back().isEmpty();
    // Only into an empty line: reserving exactly ahead of a line that keeps
    // being added to would regrow it on every call rather than geometrically
    if (firstChar) {
        lineBuffer.back().reserve(text.size());
        buffer.back().expand().reserve(text.size());
    }
    QHash<int, int> remappedLinkIds;
    const qsizetype formatted = std::min(text.size(), static_cast<qsizetype>(formatting.size()));
    const TChar defaultChar;
    // Each stretch between line feeds is copied whole, as copying it a
    // character at a time cost more than everything else here put together
    qsizetype runStart = 0;
    while (true) {
        qsizetype runEnd = text.indexOf(QChar::LineFeed, runStart);
        if (runEnd < 0) {
            runEnd = text.size();
        }
        while (firstChar && runStart < runEnd && dropSpaceAtWrap(text.at(runStart))) {
            ++runStart;
        }
        if (const qsizetype runLength = runEnd - runStart; runLength > 0) {
            markdownLineEdited(static_cast<int>(lineBuffer.size()) - 1, static_cast<int>(lineBuffer.back().size()), 0, static_cast<int>(runLength));
            lineBuffer.back().append(QStringView(text).sliced(runStart, runLength));
            std::vector<TChar>& chars = buffer.back().expand();
            const size_t first = chars.size();
            if (const qsizetype copied = std::clamp<qsizetype>(formatted - runStart, 0, runLength); copied > 0) {
                const auto from = formatting.begin() + runStart;
                chars.insert(chars.end(), from, from + copied);
                for (TChar& ch : std::span(chars).subspan(first)) {
                    if (ch.mLinkIndex) {
                        ch.mLinkIndex = remapLinkId(sourceLinkStore, ch.mLinkIndex, remappedLinkIds);
                    }
                }
            }
            chars.resize(first + runLength, defaultChar);
            if (firstChar) {
                // an empty wrapped line is the rest of the line above it
                if (timeBuffer.back() != TBuffer::csmWrappedLineTimeStamp) {
                    timeBuffer.back() = lineArrivalTime();
                }
                firstChar = false;
            }
        }
        if (runEnd == text.size()) {
            break;
        }
        firstChar = true;
        appendEmptyLine();
        runStart = runEnd + 1;
    }

    appendEmptyLine();

    if (lastLineLength == lineBuffer.at(lastLineBeforeWrap).size()) {
        log(lastLineBeforeWrap, lastLineBeforeWrap);
        wrapLine(lastLineBeforeWrap + 1, mWrapAt, mWrapIndent, mWrapHangingIndent);
    } else {
        wrapLine(lastLineBeforeWrap, mWrapAt, mWrapIndent, mWrapHangingIndent);
    }

    if (static_cast<int>(buffer.size()) > mLinesLimit) {
        shrinkBuffer();
    }

    if (mpModel) {
        emit mpModel->mNotifier.linesAppended(lineBuffer.size());
    }
}

void TBuffer::append(const QString& text, int sub_start, int sub_end, const QColor& fgColor, const QColor& bgColor, TChar::AttributeFlags flags, int linkID, const qint64 timeStampOverride)
{
    if (buffer.empty()) {
        appendEmptyLine();
    }
    const int lastLineBeforeWrap = buffer.size() - 1;
    const int lastLineLength = lineBuffer.at(lastLineBeforeWrap).size();
    appendLine(text, sub_start, sub_end, fgColor, bgColor, flags, linkID, timeStampOverride);
    if (text.isEmpty()) {
        return;
    }
    // optimization: if the lastLine length hasn't changed,
    // skip it and wrap subsequent lines
    if (lastLineLength == lineBuffer.at(lastLineBeforeWrap).size()) {
        log(lastLineBeforeWrap, lastLineBeforeWrap);
        wrapLine(lastLineBeforeWrap + 1, mWrapAt, mWrapIndent, mWrapHangingIndent);
    } else {
        wrapLine(lastLineBeforeWrap, mWrapAt, mWrapIndent, mWrapHangingIndent);
    }
    if (static_cast<int>(buffer.size()) > mLinesLimit) {
        shrinkBuffer();
    }
    // Whilst shrinkBuffer() is used when the buffer exceeds a user defined
    // limit to prevent it growing beyond a "reasonable" size we also
    // want to check - for TConsoles that have been set to be "non-scrollable"
    // - that the content has not exceeded the number of lines that can be
    // shown in the upper pane and to raise an event if it has
    if (mpModel) {
        emit mpModel->mNotifier.linesAppended(lineBuffer.size());
    }
}

void TBuffer::appendLine(
        const QString& text, const int sub_start, const int sub_end, const QColor& fgColor, const QColor& bgColor, const TChar::AttributeFlags flags, const int linkID, const qint64 timeStampOverride)
{
    if (sub_end < 0) {
        return;
    }

    // Use a 1-second debounce to prevent duplicate injection from echo + server response
    if (text.contains("!osc8-docs")) {
        if (mpHost.isNull()) {
            return; // Still don't display the trigger phrase itself
        }
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        // The examples always go to the main console. Ask the model for it
        // rather than the view: the injection is pure buffer work, so it still
        // works when the profile has no main console widget.
        TBuffer& mainBuffer = mpHost->mainConsoleModel().buffer;

        if (now - mainBuffer.mLastOSC8DocsInjectionTime > 1000) {
#if defined(DEBUG_OSC_PROCESSING)
            qDebug() << "[OSC] Documentation examples trigger phrase detected";
#endif
            mainBuffer.mLastOSC8DocsInjectionTime = now;
            mainBuffer.injectOSC8DocumentationExamples();
        }
        return; // Don't display the trigger phrase itself
    }

    int lastLine = buffer.size() - 1;
    materialisePreTriggerPassLine(lastLine);

    if (Q_UNLIKELY(lastLine < 0)) {
        // There are NO lines in the buffer - so initialize with a new empty line
        appendEmptyLine();
        lastLine = 0;
        // The ternary operator is used here to set/reset only the TChar::Echo bit in the flags:
        const TChar styling(fgColor, bgColor, (mEchoingText ? (TChar::Echo | (flags & TChar::TestMask)) : (flags & TChar::TestMask)));
        buffer.back().append(1, styling);
    }

    if (text.isEmpty()) {
        return;
    }

    bool firstChar = lineBuffer.back().isEmpty();
    const int length = std::min(static_cast<int>(text.size()), MAX_CHARACTERS_PER_ECHO);
    const qsizetype end = std::min(static_cast<qsizetype>(sub_start) + std::min(sub_end, length - 1) + 1, text.size());
    const QStringView chunk = QStringView(text).first(end);
    const TChar styling(fgColor, bgColor, (mEchoingText ? (TChar::Echo | flags) : flags), linkID);
    qsizetype runStart = sub_start;
    while (true) {
        qsizetype runEnd = chunk.indexOf(QChar::LineFeed, runStart);
        if (runEnd < 0) {
            runEnd = end;
        }
        while (firstChar && runStart < runEnd && dropSpaceAtWrap(chunk.at(runStart))) {
            ++runStart;
        }
        if (const qsizetype runLength = runEnd - runStart; runLength > 0) {
            markdownLineEdited(static_cast<int>(lineBuffer.size()) - 1, static_cast<int>(lineBuffer.back().size()), 0, static_cast<int>(runLength));
            lineBuffer.back().append(chunk.sliced(runStart, runLength));
            buffer.back().append(static_cast<std::size_t>(runLength), styling);
            if (firstChar) {
                // Replayed held-back content supplies its arrival time, and an
                // empty wrapped line is the rest of the line above it:
                if (timeBuffer.back() != TBuffer::csmWrappedLineTimeStamp) {
                    timeBuffer.back() = timeStampOverride == csmNoTimeStamp ? lineArrivalTime() : timeStampOverride;
                }
                firstChar = false;
            }
        }
        if (runEnd >= end) {
            break;
        }
        firstChar = true;
        appendEmptyLine();
        runStart = runEnd + 1;
    }
}

void TBuffer::keepLineIds()
{
    if (mLineIdsKept) {
        return;
    }
    mLineIdsKept = true;
    lineIdBuffer.reserve(lineBuffer.size());
    for (qsizetype i = 0; i < lineBuffer.size(); ++i) {
        lineIdBuffer.append(mNextLineId++);
    }
}

void TBuffer::dropLineIds()
{
    mLineIdsKept = false;
    lineIdBuffer = QList<qint64>();
}

void TBuffer::appendEmptyLine()
{
    buffer.emplace_back();
    lineBuffer.push_back(QString());
    timeBuffer << lineArrivalTime();
    promptBuffer << false;
    wrapGapBuffer.append(0);
    markdownBuffer.append(0);
    if (mLineIdsKept) {
        lineIdBuffer.append(mNextLineId++);
    }
}

// This was called "insert" but that is commonly used for built in methods and
// it makes it harder to pick out usages of this specific method:
bool TBuffer::insertInLine(QPoint& P, const QString& text, const TChar& format)
{
    if (text.isEmpty()) {
        return false;
    }
    // Bound a single insert to the same limit the echo/append path uses
    // (see appendLine()), so an oversized insertText() cannot consume unbounded
    // memory or processing time.
    const QString insertedText = (text.size() > MAX_CHARACTERS_PER_ECHO) ? text.left(MAX_CHARACTERS_PER_ECHO) : text;
    const int x = P.x();
    const int y = P.y();
    if ((y >= 0) && (y < static_cast<int>(buffer.size()))) {
        if (x < 0) {
            return false;
        }
        materialisePreTriggerPassLine(y);
        // Before the text changes, as the indent wrapping put in front of the row is counted from it; an insert past
        // the row's end puts the spaces that reach it in too
        const int rowEnd = static_cast<int>(buffer.at(y).size());
        markdownLineEdited(y, std::min(x, rowEnd), 0, std::max(0, x - rowEnd) + static_cast<int>(insertedText.size()));
        if (x >= static_cast<int>(buffer.at(y).size())) {
            TChar c = currentFormat();
            expandLine(y, x - buffer.at(y).size(), c);
        }
        // Insert the whole run in one operation. Inserting one character at a
        // time into the middle of the QString/std::vector is O(n) per character,
        // which is quadratic for large inserts.
        lineBuffer[y].insert(x, insertedText);
        buffer[y].insert(x, static_cast<std::size_t>(insertedText.size()), format);
        spliceInsertIntoPreTriggerPassLine(y, x, static_cast<int>(insertedText.size()), format);
        noteTriggerPassLineEdit(y, x, 0, static_cast<int>(insertedText.size()));
    } else {
        appendLine(insertedText, 0, insertedText.size(), format.foreground(), format.background(), format.mFlags);
    }
    return true;
}

// P2 is exclusive: P2.x() is one past the last character copied, matching every
// other consumer of a P_begin/P_end pair. Still poorly designed in that no
// consideration is given to P2.y() != P1.y(), i.e. a copy of more than one line.
// slice is cleared and refilled rather than built afresh: constructing a TBuffer
// costs more than copying a line into one, and the clipboard is copied into a lot.
void TBuffer::copyInto(const QPoint& P1, const QPoint& P2, TBuffer& slice) const
{
    slice.clear();
    const int y = P1.y();
    int x = P1.x();
    if (y < 0 || y >= static_cast<int>(buffer.size())) {
        return;
    }

    // Ensure x starts within the valid range, and adjust P2.x() if it's out of bounds
    if (x < 0 || x >= static_cast<int>(buffer.at(y).size())) {
        x = 0; // Reset x to start of line if out of bounds
    }
    int P2x_corrected = std::min(P2.x(), static_cast<int>(buffer.at(y).size())); // Correct P2.x() to prevent out-of-bounds

    if (x < P2x_corrected) {
        std::vector<TChar> formatting(buffer.at(y).cbegin() + x, buffer.at(y).cbegin() + P2x_corrected);
        QHash<int, LinkCopy> linksCopied;
        for (size_t i = 0; i < formatting.size(); ++i) {
            TChar& character = formatting[i];
            // A search mark belongs to the console that was searched, the only one that will ever clear it
            character.mFlags &= ~TChar::AttributeFlag::Found;
            // The copy is a link of its own, which neither the pointer nor the caret is on
            if (character.linkIndex() > 0) {
                character = restingCharacter(character, y, x + static_cast<int>(i), linksCopied);
            }
        }
        slice.appendFormatted(lineBuffer.at(y).mid(x, P2x_corrected - x), formatting, mLinkStore);
    }
}

// This is constrained to P1.y() == P2.y()....
void TBuffer::cutInto(QPoint& P1, QPoint& P2, TBuffer& slice)
{
    copyInto(P1, P2, slice);
    TChar format = currentFormat();
    replaceInLine(P1, P2, QString(), format);
}

// Only the first line of chunk is pasted, and it goes in at P:
void TBuffer::paste(QPoint& P, const TBuffer& chunk)
{
    const int x = P.x();
    if (chunk.buffer.empty() || x < 0) {
        return;
    }
    int y = P.y();
    if (y < 0 || y > getLastLineNumber()) {
        y = getLastLineNumber();
    }

    // Copying a link index across verbatim would resolve it against whatever
    // this store holds at that id, which is a different link or none at all
    QHash<int, int> remappedLinkIds;
    for (int cx = 0, total = static_cast<int>(chunk.buffer.at(0).size()); cx < total; ++cx) {
        // Character at a time because insertInLine() applies a single TChar to
        // the whole run it is given, and every character here can differ
        QPoint P_current(x + cx, y);
        TChar format(chunk.buffer.at(0).at(cx));
        format.mLinkIndex = remapLinkId(chunk.mLinkStore, format.linkIndex(), remappedLinkIds, y);
        insertInLine(P_current, QString(chunk.lineBuffer.at(0).at(cx)), format);
    }
}

// This only appends the FIRST line of chunk:
void TBuffer::appendBuffer(const TBuffer& chunk)
{
    if (chunk.buffer.empty()) {
        return;
    }
    if (chunk.lineBuffer.at(0).isEmpty()) {
        // appendFormatted() ignores empty text, but a chunk holding one empty
        // line still has to terminate the destination's current line
        append(QString(QChar::LineFeed), 0, 1, Qt::black, Qt::black, TChar::None);
        return;
    }
    appendFormatted(chunk.lineBuffer.at(0), chunk.buffer.at(0).toVector(), chunk.mLinkStore);
}

int TBuffer::calculateWrapPosition(int lineNumber, int begin, int end)
{
    const QString lineBreaks = qsl("- \n");
    if (lineBuffer.size() < lineNumber) {
        return 0;
    }
    const int lineSize = static_cast<int>(lineBuffer[lineNumber].size()) - 1;
    if (lineSize < end) {
        end = lineSize;
    }
    const auto line = lineBuffer[lineNumber];
    for (int i = end; i >= begin; --i) {
        if (lineBreaks.indexOf(line.at(i)) > -1) {
            return i;
        }
    }

    return lineSize;
}

int TBuffer::skipSpacesAtBeginOfLine(const int row, const int column)
{
    int offset = 0;
    int position = column;
    const int endOfLinePosition = lineBuffer.at(row).size();
    while (position < endOfLinePosition) {
        if (buffer.at(row).at(position).mFlags & TChar::Echo) {
            break;
        }
        if (lineBuffer.at(row).at(position) == QChar::Space) {
            ++offset;
        } else {
            break;
        }
        position++;
    }
    return offset;
}

// find lindbreaks and indents (if not necessary, return empty list)
// startsIndented: the line already carries the wrap indent, from an earlier wrap; only read when isNewline
inline QList<WrapInfo> TBuffer::getWrapInfo(const QString& lineText, bool isNewline, bool startsIndented, const int maxWidth, const int indent, const int hangingIndent)
{
    QList<WrapInfo> output;
    if (lineText.isEmpty()) {
        return output;
    }

    // Safety check: during destruction, mpHost might be null
    if (!mpHost) {
        // Return a simple wrap info without character width calculations
        output.append(WrapInfo(isNewline, false, 0, lineText.length()));
        return output;
    }

    const bool indentToCome = isNewline && !startsIndented;
    const qsizetype widthAvailable = std::min<qsizetype>(indentToCome ? maxWidth - indent : maxWidth, mWrapAt);
    if (fitsUnwrapped(lineText, widthAvailable, mpHost)) {
        return output;
    }
    const bool plainAscii = lineBreakInfo::printableAscii(lineText);

    // Each finder runs its own analysis over the whole line. A plain-ASCII
    // line's grapheme clusters are its characters, each one column wide, so
    // it needs no grapheme finder, and lineBreakInfo::asciiLineBreaks() gives
    // it the line-break finder's answers without building one.
    std::optional<QTextBoundaryFinder> graphemeFinder;
    std::optional<QTextBoundaryFinder> lineBreakFinder;
    lineBreakInfo::Breaks asciiBreaks;
    if (plainAscii) {
        asciiBreaks = lineBreakInfo::asciiLineBreaks(lineText);
    } else {
        graphemeFinder.emplace(QTextBoundaryFinder::Grapheme, lineText);
        lineBreakFinder.emplace(QTextBoundaryFinder::Line, lineText);
    }
    const auto setGraphemePosition = [&graphemeFinder](const int position) {
        if (graphemeFinder) {
            graphemeFinder->setPosition(position);
        }
    };
    // The position itself when the line may break before it, otherwise the
    // last position before it that the line may break at (0 when there is
    // none): what QTextBoundaryFinder::isAtBoundary() and then
    // toPreviousBoundary() answer, on both paths.
    const auto lineBreakAtOrBefore = [&](const int position) -> int {
        if (lineBreakFinder) {
            lineBreakFinder->setPosition(position);
            if (lineBreakFinder->isAtBoundary()) {
                return position;
            }
            return lineBreakFinder->toPreviousBoundary();
        }
        if (position == 0 || asciiBreaks[position]) {
            return position;
        }
        int previous = position - 1;
        while (previous > 0 && !asciiBreaks[previous]) {
            --previous;
        }
        return previous;
    };
    int xPos = 0;
    int firstChar = 0;
    bool needsIndent = indentToCome;
    bool hasNewline = false;

    // find all the appropriate wrap points assuming (hanging-)indentation prepended to each line
    for (int indexOfChar = 0, total = lineText.size(); indexOfChar < total && indexOfChar >= 0;) {
        const QChar c = lineText.at(indexOfChar);
        // skip leading spaces for any wrapped lines
        if (xPos == 0 && !isNewline && !output.isEmpty() && c == QChar::Space) {
            indexOfChar++;
            firstChar = indexOfChar;
            setGraphemePosition(indexOfChar);
            continue;
        }
        // handle embedded linefeed
        if (c == QChar::LineFeed) {
            hasNewline = true;
            output.append(WrapInfo(isNewline, needsIndent, firstChar, indexOfChar));
            indexOfChar++;
            setGraphemePosition(indexOfChar);
            firstChar = indexOfChar;
            isNewline = true;
            startsIndented = false;
            needsIndent = false;
            xPos = 0;
            continue;
        }
        int nextBoundary = indexOfChar + 1;
        int charWidth = 1;
        if (!plainAscii) {
            nextBoundary = graphemeFinder->toNextBoundary();
            // Safety check: during destruction, mpHost might be null
            charWidth = graphemeInfo::getGraphemeWidth(QStringView(lineText).mid(indexOfChar, nextBoundary - indexOfChar), mpHost ? mpHost->wideAmbiguousEAsianGlyphs() : false);
        }
        const int indentationHere = isNewline ? indent : hangingIndent;
        if (xPos + charWidth > maxWidth - (needsIndent ? indentationHere : 0)) {
            if (isNewline && !startsIndented) {
                needsIndent = true;
            }
            // we check c == QChar::Space since we are happy to break at -any- space,
            // unlike the indirect-linebreak permission of QTextBoundaryFinder::Line
            // (see: https://www.unicode.org/reports/tr14/#LD9) which will only break at
            // at the first char after 1+ space(s)
            const int firstNonIndentChar = firstChar + (needsIndent ? 0 : indentationHere);
            if (c != QChar::Space) {
                const int wrapPoint = lineBreakAtOrBefore(indexOfChar);
                if (wrapPoint > firstNonIndentChar) {
                    indexOfChar = wrapPoint;
                }
            }
            setGraphemePosition(indexOfChar);
            if (indexOfChar <= firstChar) {
                // no room for even one grapheme - either the wrap width is too
                // narrow (or zero) or the indentation eats all of it. Breaking
                // here would produce an empty segment and leave indexOfChar
                // where it was, looping forever, so keep one grapheme on the
                // line to guarantee the scan moves on
                indexOfChar = (nextBoundary > firstChar) ? nextBoundary : firstChar + 1;
                setGraphemePosition(indexOfChar);
            }
            output.append(WrapInfo(isNewline, needsIndent, firstChar, indexOfChar));
            isNewline = false;
            needsIndent = true;
            xPos = 0;
            firstChar = indexOfChar;
            continue;
        }
        xPos += charWidth;
        indexOfChar = nextBoundary;
        if (plainAscii) {
            // Plain ASCII has no line feeds and skips spaces only at a segment's first column, so every
            // character until the segment is full takes one column with nothing else to check
            const int run = std::min(maxWidth - (needsIndent ? indentationHere : 0) - xPos, total - indexOfChar);
            if (run > 0) {
                xPos += run;
                indexOfChar += run;
            }
        }
    }
    // A line that already fits is not broken to make room for the indent, so one read back out of the
    // buffer, indent and all, echoes back unchanged. Trailing spaces don't count: a break drops them.
    if (!hasNewline && !output.isEmpty()) {
        qsizetype textEnd = lineText.size();
        while (textEnd > 0 && lineText.at(textEnd - 1) == QChar::Space) {
            --textEnd;
        }
        int width = 0;
        if (plainAscii) {
            width = static_cast<int>(textEnd);
        } else {
            graphemeFinder->toStart();
            const bool wideAmbiguous = mpHost->wideAmbiguousEAsianGlyphs();
            for (int position = 0; position < textEnd && width <= mWrapAt;) {
                const int next = graphemeFinder->toNextBoundary();
                width += graphemeInfo::getGraphemeWidth(QStringView(lineText).mid(position, next - position), wideAmbiguous);
                position = next;
            }
        }
        if (width <= mWrapAt) {
            output.clear();
            return output;
        }
    }
    // if the line has been wrapped, append last remaining bit
    if (!output.isEmpty()) {
        output.append(WrapInfo(isNewline, !isNewline, firstChar, lineText.size()));
    }
    return output;
}

// This only works on the Main Console for a profile
void TBuffer::log(int fromLine, int toLine)
{
    // The log file, its stream and the on/off flag are core model state, so
    // this needs a Host but no view - which is what lets a profile with no main
    // console widget write a log at all.
    // See TBuffer::clear() on why the model is reached through the
    // null-tolerant accessor.
    TConsoleModel* pModel = mpHost.isNull() ? nullptr : mpHost->mainConsoleModelOrNull();
    if (!pModel || this != &pModel->buffer || !pModel->mLogToLogFile) {
        return;
    }

    if (fromLine >= size() || fromLine < 0) {
        return;
    }
    if (toLine >= size()) {
        toLine = size() - 1;
    }
    if (toLine < 0) {
        return;
    }

    // if we've been called to log the same line - which can happen when the user
    // enters a command after in-game text - then skip recording the last line
    if (fromLine != lastLoggedFromLine && toLine != lastloggedToLine) {
        pModel->mLogStream << lastTextToLog << mTextAppendedToLog;
        mTextAppendedToLog.clear();
        pModel->scheduleLogFlush();
    }

    // record the last log call into a temporary buffer - we'll actually log
    // on the next iteration after duplication detection has run
    lastTextToLog = assembleLog(fromLine, toLine);
    lastLoggedFromLine = fromLine;
    lastloggedToLine = toLine;
}

QString TBuffer::assembleLog(int fromLine, int toLine)
{
    const bool html = mpHost->mIsCurrentLogFileInHtmlFormat;
    const bool timestamps = mpHost->mIsLoggingTimestamps;
    if (html && fromLine == toLine) {
        return bufferToHtml(timestamps, fromLine);
    }

    QString text;
    if (!html && fromLine == toLine) {
        text.reserve(TBuffer::smTimeStampFormat.length() + lineBuffer.at(fromLine).size() + 1);
    }
    for (int i = fromLine; i <= toLine; ++i) {
        if (html) {
            text.append(bufferToHtml(timestamps, i));
            continue;
        }
        if (timestamps) {
            const QString timeStamp = timeStampText(i);
            text.append(QStringView(timeStamp).left(TBuffer::smTimeStampFormat.length()));
        }
        text.append(lineBuffer.at(i));
        text.append(QChar::LineFeed);
    }
    return text;
}

// logs the remaining output when logging gets stopped, without duplication checks
void TBuffer::logRemainingOutput()
{
    // Reset the deferred logging state up front, before any bail-out: it is
    // buffer state and needs no view, and leaving it behind would let a
    // successor view replay this pending line and let the stale line indexes
    // suppress a real flush in log()
    const QString pendingText = lastTextToLog + mTextAppendedToLog;
    lastTextToLog.clear();
    mTextAppendedToLog.clear();
    lastLoggedFromLine = -1;
    lastloggedToLine = -1;

    // No mLogToLogFile test on purpose: every caller has already decided the
    // pending line must be flushed - closeLogFile() once the flag is down or
    // about to be, clear() while it is still set. The file being open is tested
    // instead, because a QTextStream written to after its device closed latches
    // WriteFailed and then silently keeps every later write in its own buffer,
    // to be replayed into the next log file the moment setDevice() rearms it.
    TConsoleModel* pModel = mpHost.isNull() ? nullptr : mpHost->mainConsoleModelOrNull();
    if (!pModel || this != &pModel->buffer || !pModel->mLogFile.isOpen()) {
        return;
    }

    pModel->mLogStream << pendingText;
    pModel->mLogStream.flush();
}

// A gagged line never reaches log(), so without this a run of them would hold
// their appendLog() text in memory until a line that is not gagged arrives.
// Once the gagged line is gone the pending one is last again, so a prompt there
// is held: the command echo still lands on it and logs it again.
void TBuffer::logTextAppendedBehindPendingLine()
{
    if (mTextAppendedToLog.isEmpty()) {
        return;
    }
    if (lastloggedToLine >= 0 && lastloggedToLine < promptBuffer.size() && promptBuffer.at(lastloggedToLine)) {
        return;
    }
    TConsoleModel* pModel = mpHost.isNull() ? nullptr : mpHost->mainConsoleModelOrNull();
    if (!pModel || this != &pModel->buffer || !pModel->mLogToLogFile) {
        return;
    }

    pModel->mLogStream << lastTextToLog << mTextAppendedToLog;
    lastTextToLog.clear();
    mTextAppendedToLog.clear();
    lastLoggedFromLine = -1;
    lastloggedToLine = -1;
    pModel->scheduleLogFlush();
}

// logs a string directly to the log file
void TBuffer::appendLog(const QString& text)
{
    // See TBuffer::log() on why the model is reached this way:
    TConsoleModel* pModel = mpHost.isNull() ? nullptr : mpHost->mainConsoleModelOrNull();
    if (!pModel || this != &pModel->buffer || !pModel->mLogToLogFile) {
        return;
    }

    // Held behind the line log() is still deferring, which arrived first
    if (!lastTextToLog.isEmpty() || !mTextAppendedToLog.isEmpty()) {
        mTextAppendedToLog.append(text);
        return;
    }
    pModel->mLogStream << text;
}

// Rewraps everything from startLine to the end of the buffer, and answers where
// the last line of the result sits relative to startLine: 0 for a single line
// that needed no wrapping, 2 for one split into three, and for a range of
// several lines its length less one whether any of them were split or not.
// TConsoleModel::insertLink() and TConsole::printCommand() add it to startLine to
// place the cursor and the repaint range.
int TBuffer::wrapLine(int startLine, int maxWidth, int indentSize, int hangingIndentSize)
{
    if (static_cast<int>(buffer.size()) < startLine || startLine < 0) {
        return 0;
    }

    // The Lua wrapLine() reaches here from inside a trigger pass, and rebuilding
    // the line replaces the characters the pass is matching against:
    if (mPreTriggerPassLineNumber == startLine) {
        materialisePreTriggerPassLine(startLine);
    }

    const int indent = clampedWrapIndent(indentSize, maxWidth);
    const int hangingIndent = clampedWrapIndent(hangingIndentSize, maxWidth);
    const int total = static_cast<int>(buffer.size());
    // A line a trigger pass is still running on is wrapped once its pass ends, so a wrap from above
    // leaves it, and what follows it, whole: split now, color triggers and highlights would see only its first part
    int wrapUpTo = total;
    if (mPreTriggerPassLineNumber > startLine) {
        wrapUpTo = mPreTriggerPassLineNumber;
    }
    for (const EnclosingTriggerPass& enclosing : std::as_const(mEnclosingTriggerPasses)) {
        if (enclosing.lineNumber > startLine) {
            wrapUpTo = std::min(wrapUpTo, enclosing.lineNumber);
        }
    }

    // Leading spaces alone can't tell padding from text, so this needs the record an earlier wrap left, and the
    // spaces too in case an edit has since removed them. Safe mid-loop: the old lines stay in the buffer until it is done.
    const auto carriesIndent = [this, indent](const int lineNumber) {
        return indent > 0 && wrapGapBuffer.at(lineNumber) >= indent && wrapIndentWidth(lineNumber) >= indent;
    };

    // Leading lines that getWrapInfo() finds no break points in stay where they
    // are. The loop below reproduces such a line unchanged, but only after
    // moving it out of the buffer and back again. A line with no TChars or no
    // text is not left alone: the loop turns that one into appendEmptyLine(),
    // which drops its TChars, restamps it and clears its prompt flag.
    int firstRewrappedLine = startLine;
    QList<WrapInfo> lineBreaks;
    while (firstRewrappedLine < wrapUpTo) {
        if (buffer[firstRewrappedLine].empty() || lineBuffer.at(firstRewrappedLine).isEmpty()) {
            break;
        }
        const bool isNewline = timeBuffer.at(firstRewrappedLine) != TBuffer::csmWrappedLineTimeStamp;
        lineBreaks = getWrapInfo(lineBuffer.at(firstRewrappedLine), isNewline, isNewline && carriesIndent(firstRewrappedLine), maxWidth, indent, hangingIndent);
        if (!lineBreaks.isEmpty()) {
            break;
        }
        ++firstRewrappedLine;
    }
    const int keptLines = firstRewrappedLine - startLine;
    if (firstRewrappedLine >= total) {
        const int lastLineOffset = keptLines - 1;
        if (lastLineOffset > 0) {
            // log all lines but the last one (in case further text is appended later)
            log(startLine, startLine + lastLineOffset - 1);
            return lastLineOffset;
        }
        return 0;
    }

    // Each trigger pass line rewrapped here moves down to where its first part lands.
    // Matched against the indices they started at, as a line moved onto a later
    // line's old index must not be moved again
    struct MovingPassLine
    {
        int* pLineNumber;
        int from;
    };
    QVarLengthArray<MovingPassLine, 2> passLines;
    if (mPreTriggerPassLineNumber >= firstRewrappedLine) {
        passLines.append({&mPreTriggerPassLineNumber, mPreTriggerPassLineNumber});
    }
    if (mTriggerPassLineTailFrom >= firstRewrappedLine) {
        passLines.append({&mTriggerPassLineTailFrom, mTriggerPassLineTailFrom});
    }
    for (EnclosingTriggerPass& enclosing : mEnclosingTriggerPasses) {
        if (enclosing.lineNumber >= firstRewrappedLine) {
            passLines.append({&enclosing.lineNumber, enclosing.lineNumber});
        }
        if (enclosing.tailFrom >= firstRewrappedLine) {
            passLines.append({&enclosing.tailFrom, enclosing.tailFrom});
        }
    }
    // and its last segment to where the last part of the line it was lands, so a pass line split here keeps its parts
    QVarLengthArray<MovingPassLine, 2> lastSegments;
    if (mTriggerPassLineLastSegment >= firstRewrappedLine) {
        lastSegments.append({&mTriggerPassLineLastSegment, mTriggerPassLineLastSegment});
    }
    for (EnclosingTriggerPass& enclosing : mEnclosingTriggerPasses) {
        if (enclosing.lastSegment >= firstRewrappedLine) {
            lastSegments.append({&enclosing.lastSegment, enclosing.lastSegment});
        }
    }
    const auto moveLastSegmentsOf = [&lastSegments, firstRewrappedLine](const int sourceLine, const int rewrappedSoFar) {
        for (const MovingPassLine& lastSegment : std::as_const(lastSegments)) {
            if (lastSegment.from == sourceLine) {
                *lastSegment.pLineNumber = firstRewrappedLine + rewrappedSoFar - 1;
            }
        }
    };

    struct RewrappedLine
    {
        TLineFormat chars;
        QString text;
        qint64 time;
        quint16 wrapGap;
        bool prompt;
        quint32 markdown;
        // 0 for a line split off the source line, which is given an id of its own
        qint64 id;
    };
    // Most calls rewrap a single incoming line into a few, which fit in this array's own inline storage
    QVarLengthArray<RewrappedLine, 8> rewrapped;
    // A line feed a script put into a Markdown line makes lines of it that the paragraph's offsets no longer fit
    const auto dropSplitMarkdownTag = [this, &rewrapped](const int sourceLine) {
        int head = sourceLine;
        while (head > 0 && markdownBuffer.at(head) == 0 && wrapsFromPreviousLine(head)) {
            --head;
        }
        const quint32 id = markdownBuffer.at(head);
        if (!id) {
            return;
        }
        mpMarkdown->forget(id);
        markdownBuffer[head] = 0;
        for (RewrappedLine& line : rewrapped) {
            if (line.markdown == id) {
                line.markdown = 0;
            }
        }
    };
    const bool movesHeld = mpModel && mpModel->holdsForLineShown();
    QList<TConsoleModel::RewrappedSpan> heldSpans;
    const auto keepWholeForHeld = [movesHeld, &heldSpans, &rewrapped, firstRewrappedLine](const int sourceLine) {
        if (movesHeld) {
            heldSpans.append({sourceLine, 0, std::numeric_limits<int>::max(), firstRewrappedLine + static_cast<int>(rewrapped.size()), 0});
        }
    };
    int lineCount = 0;
    for (int i = firstRewrappedLine; i < total; ++i) {
        lineCount++;
        moveLastSegmentsOf(i - 1, static_cast<int>(rewrapped.size()));
        for (const MovingPassLine& passLine : std::as_const(passLines)) {
            if (passLine.from == i) {
                *passLine.pLineNumber = firstRewrappedLine + static_cast<int>(rewrapped.size());
            }
        }
        std::vector<TChar> newBufferLine;
        QString newLineText;
        const qint64 time = timeBuffer[i];
        // trivial case
        if (buffer[i].empty()) {
            keepWholeForHeld(i);
            rewrapped.append({std::move(newBufferLine), newLineText, time, wrapGapBuffer.at(i), false, markdownBuffer.at(i), mLineIdsKept ? lineIdBuffer.at(i) : 0});
            continue;
        }

        // consider wrapping line
        int newBufferCharPosition = 0;
        const bool isPrompt = promptBuffer[i];
        const QString lineText = lineBuffer[i];
        const bool isNewline = (time != TBuffer::csmWrappedLineTimeStamp);
        // The scan above computed this for the line it stopped on. It can also
        // stop before computing anything, but only on a line with no TChars
        // (which never reaches here) or with no text, and getWrapInfo() answers
        // an empty list for empty text too - so the stale value is the right
        // one either way.
        if (i >= wrapUpTo) {
            lineBreaks.clear();
        } else if (i != firstRewrappedLine) {
            lineBreaks = getWrapInfo(lineText, isNewline, isNewline && carriesIndent(i), maxWidth, indent, hangingIndent);
        }
        if (lineBreaks.isEmpty()) {
            keepWholeForHeld(i);
            rewrapped.append({std::move(buffer[i]), lineText, time, wrapGapBuffer.at(i), isPrompt, markdownBuffer.at(i), mLineIdsKept ? lineIdBuffer.at(i) : 0});
            continue;
        }
        if (i == mPreTriggerPassLineNumber) {
            // Only a wrap starting on the pass line splits it, so its first segment stays in its place
            materialisePreTriggerPassLine(i);
            wrapPreTriggerPassLine(lineBreaks.first(), lineBreaks.first().isNewline ? indent : hangingIndent);
        }
        // The source line is read through a cursor rather than consumed from
        // its front, which a vector cannot do without shuffling every
        // remaining TChar down one place per character. It is therefore left
        // fully populated here; the loop below this one pops the whole range
        // off the back of the buffer, which is what discards it.
        const TLineFormat& sourceChars = buffer[i];
        const int sourceSize = static_cast<int>(sourceChars.size());
        int previousSegmentEnd = -1;
        for (const WrapInfo w : std::as_const(lineBreaks)) {
            // skip TChars as needed
            if (newBufferCharPosition < w.firstChar) {
                newBufferCharPosition = std::min(w.firstChar, sourceSize);
            }
            const bool addsIndent = w.needsIndent && newBufferCharPosition < sourceSize;
            if (addsIndent) {
                // indentation takes the styling of the character it precedes, so
                // that it reads as part of the same run of text
                const TChar& indentSpace = sourceChars[newBufferCharPosition];
                const int indentWidth = w.isNewline ? indent : hangingIndent;
                newBufferLine.insert(newBufferLine.end(), indentWidth, indentSpace);
                newLineText.resize(newLineText.size() + indentWidth, QChar::Space);
            }
            // append TChars of the wrapped lineText to TChar buffer
            const int copyEnd = std::min(w.lastChar, sourceSize);
            if (newBufferCharPosition < copyEnd) {
                newBufferLine.insert(newBufferLine.end(), sourceChars.cbegin() + newBufferCharPosition, sourceChars.cbegin() + copyEnd);
                newBufferCharPosition = copyEnd;
            }
            // everything else
            newLineText.append(QStringView(lineText).mid(w.firstChar, w.lastChar - w.firstChar));
            qint64 segmentTime = TBuffer::csmWrappedLineTimeStamp;
            if (w.isNewline && previousSegmentEnd >= 0 && time == TBuffer::csmWrappedLineTimeStamp) {
                // A line feed inserted into a wrapped line starts a line of its
                // own, which csmWrappedLineTimeStamp would join back onto the last
                segmentTime = lineArrivalTime();
            } else if (w.isNewline) {
                segmentTime = time;
            }
            // getWrapInfo() only ever skips spaces between the segments of a
            // line, and the first segment carries over the source line's own gap
            // (or, starting a paragraph, its own indent)
            int wrapGap = 0;
            if (!w.isNewline) {
                wrapGap = (previousSegmentEnd < 0) ? wrapGapBuffer.at(i) : w.firstChar - previousSegmentEnd;
            } else if (addsIndent) {
                wrapGap = indent;
            } else if (previousSegmentEnd < 0) {
                wrapGap = wrapGapBuffer.at(i);
            }
            if (movesHeld) {
                heldSpans.append({i, w.firstChar, w.lastChar, firstRewrappedLine + static_cast<int>(rewrapped.size()), addsIndent ? (w.isNewline ? indent : hangingIndent) : 0});
            }
            if (w.isNewline && previousSegmentEnd >= 0) {
                dropSplitMarkdownTag(i);
            }
            rewrapped.append({std::move(newBufferLine),
                              std::move(newLineText),
                              segmentTime,
                              static_cast<quint16>(std::min<int>(wrapGap, std::numeric_limits<quint16>::max())),
                              isPrompt,
                              previousSegmentEnd < 0 ? markdownBuffer.at(i) : 0,
                              previousSegmentEnd < 0 && mLineIdsKept ? lineIdBuffer.at(i) : 0});
            previousSegmentEnd = w.lastChar;
            newBufferLine.clear();
            newLineText = QString();
        }
    }
    moveLastSegmentsOf(total - 1, static_cast<int>(rewrapped.size()));
    for (int i = 0; i < lineCount; ++i) {
        buffer.pop_back();
        lineBuffer.pop_back();
        timeBuffer.pop_back();
        promptBuffer.pop_back();
        wrapGapBuffer.pop_back();
        markdownBuffer.pop_back();
        if (mLineIdsKept) {
            lineIdBuffer.pop_back();
        }
    }

    const int rewrappedLines = static_cast<int>(rewrapped.size());
    for (RewrappedLine& line : rewrapped) {
        if (line.text.isEmpty()) {
            appendEmptyLine();
            // A break that leaves only dropped spaces for the last line keeps
            // it wrapped, for whatever is echoed next to carry on from them
            if (line.time == TBuffer::csmWrappedLineTimeStamp) {
                timeBuffer.back() = TBuffer::csmWrappedLineTimeStamp;
                wrapGapBuffer.back() = line.wrapGap;
            }
            markdownBuffer.back() = line.markdown;
            if (line.id) {
                lineIdBuffer.back() = line.id;
            }
        } else {
            buffer.push_back(std::move(line.chars));
            lineBuffer.append(std::move(line.text));
            timeBuffer.append(line.time);
            promptBuffer.push_back(line.prompt);
            wrapGapBuffer.append(line.wrapGap);
            markdownBuffer.append(line.markdown);
            if (mLineIdsKept) {
                lineIdBuffer.append(line.id ? line.id : mNextLineId++);
            }
        }
    }

    if (movesHeld) {
        mpModel->heldForLineShownRewrapped(firstRewrappedLine, heldSpans);
    }

    // A rewrapped line only ever lands at or below where it was
    if (mLastFoundLine >= firstRewrappedLine) {
        mLastFoundLine = getLastLineNumber();
    }

    const int lastLineOffset = keptLines + rewrappedLines - 1;
    if (lastLineOffset > 0) {
        // log all lines but the last one (in case further text is appended later)
        log(startLine, startLine + lastLineOffset - 1);
        return lastLineOffset;
    }
    return 0;
}

// A column past the end of the line is accepted, as insertInLine() pads the gap when text lands there,
// but only as far as one echo may write: a column near INT_MAX would pad until memory runs out.
bool TBuffer::moveCursor(QPoint& where)
{
    const int y = where.y();
    if (y < 0 || y >= static_cast<int>(buffer.size())) {
        return false;
    }
    return where.x() <= static_cast<int>(buffer[y].size()) + MAX_CHARACTERS_PER_ECHO;
}

// line() returns a reference, so a line number outside the buffer needs a string that outlives the call
QString badLineError = qsl("ERROR: invalid line number");

// Wrapping drops the spaces a wrapped line would start with, so the ones that
// text echoed onto an empty wrapped line starts with are dropped the same way,
// and counted for a copy to put back
bool TBuffer::dropSpaceAtWrap(const QChar c)
{
    if (c != QChar::Space || !lineBuffer.back().isEmpty() || timeBuffer.back() != TBuffer::csmWrappedLineTimeStamp) {
        return false;
    }
    if (wrapGapBuffer.back() < std::numeric_limits<quint16>::max()) {
        ++wrapGapBuffer.back();
    }
    return true;
}

bool TBuffer::wrapsFromPreviousLine(const int lineNumber) const
{
    return lineNumber > 0 && lineNumber < timeBuffer.size() && timeBuffer.at(lineNumber) == TBuffer::csmWrappedLineTimeStamp;
}

// How many spaces word wrapping dropped at the break before this line - only
// meaningful when wrapsFromPreviousLine() is true
int TBuffer::wrapGapBefore(const int lineNumber) const
{
    Q_ASSERT_X(wrapGapBuffer.size() == lineBuffer.size(), "TBuffer::wrapGapBefore", "wrapGapBuffer is out of step with lineBuffer");
    return wrapGapBuffer.value(lineNumber);
}

// How many columns at the start of a wrapped line are padding rather than text.
// getWrapInfo() skips the spaces a wrapped segment would otherwise start with,
// so every space leading one is hanging indent.
int TBuffer::wrapIndentWidth(const int lineNumber) const
{
    if (lineNumber < 0 || lineNumber >= lineBuffer.size()) {
        return 0;
    }
    const QString& text = lineBuffer.at(lineNumber);
    int width = 0;
    while (width < text.size() && text.at(width) == QChar::Space) {
        ++width;
    }
    return width;
}

QString& TBuffer::line(int lineNumber)
{
    if ((lineNumber < 0) || (lineNumber >= lineBuffer.size())) {
        return badLineError;
    }
    return lineBuffer[lineNumber];
}

bool TBuffer::silenceLine(const int lineNumber)
{
    if (lineNumber < 0 || lineNumber >= static_cast<int>(buffer.size())) {
        return false;
    }

    const int lineLength = static_cast<int>(lineBuffer.at(lineNumber).size());
    if (lineLength <= 0) {
        return false;
    }

    return applyAttribute(QPoint(0, lineNumber), QPoint(lineLength, lineNumber), TChar::Silenced, true);
}

bool TBuffer::silenceCurrentTriggerLine()
{
    if (!triggerPassUnderWay() || mTriggerPassLineTaken) {
        return false;
    }

    const int first = triggerPassSpanFirst(mPreTriggerPassLineNumber, mTriggerPassLineTailFrom);
    if (first < 0) {
        return false;
    }

    bool silenced = false;
    for (int line = first, last = std::max(first, mTriggerPassLineLastSegment); line <= last; ++line) {
        silenced = silenceLine(line) || silenced;
    }
    return silenced;
}

void TBuffer::silenceText(const int lineNumber, const QString& text)
{
    if (text.isEmpty() || lineNumber < 0 || lineNumber >= static_cast<int>(buffer.size())) {
        return;
    }

    const QString& lineText = lineBuffer.at(lineNumber);
    qsizetype from = 0;
    while ((from = lineText.indexOf(text, from, Qt::CaseSensitive)) >= 0) {
        applyAttribute(QPoint(static_cast<int>(from), lineNumber), QPoint(static_cast<int>(from + text.size()), lineNumber), TChar::Silenced, true);
        ++from;
    }
}

void TBuffer::silenceTextInCurrentTriggerLine(const QString& text)
{
    if (!triggerPassUnderWay() || mTriggerPassLineTaken || text.isEmpty()) {
        return;
    }

    const int first = triggerPassSpanFirst(mPreTriggerPassLineNumber, mTriggerPassLineTailFrom);
    if (first < 0) {
        return;
    }

    for (int line = first, last = std::max(first, mTriggerPassLineLastSegment); line <= last; ++line) {
        silenceText(line, text);
    }
}

bool TBuffer::isCharacterSilenced(const int lineNumber, const int column) const
{
    if (lineNumber < 0 || lineNumber >= static_cast<int>(buffer.size()) || column < 0 || column >= static_cast<int>(buffer.at(lineNumber).size())) {
        return false;
    }
    return buffer.at(lineNumber).at(column).isSilenced();
}

int TBuffer::find(int line, const QString& what, int pos = 0)
{
    if (lineBuffer[line].size() >= pos) {
        return -1;
    }
    if (pos < 0) {
        return -1;
    }
    if ((line >= static_cast<int>(buffer.size())) || (line < 0)) {
        return -1;
    }
    return lineBuffer[line].indexOf(what, pos);
}

QStringList TBuffer::split(int line, const QString& splitter)
{
    if ((line >= static_cast<int>(buffer.size())) || (line < 0)) {
        return QStringList();
    }
    return lineBuffer[line].split(splitter);
}

QStringList TBuffer::split(int line, const QRegularExpression& splitter)
{
    if ((line >= static_cast<int>(buffer.size())) || (line < 0)) {
        return QStringList();
    }
    return lineBuffer[line].split(splitter);
}

void TBuffer::expandLine(int y, int count, TChar& pC)
{
    materialisePreTriggerPassLine(y);
    const int size = buffer[y].size() - 1;
    for (int i = size, total = size + count; i < total; ++i) {
        buffer[y].append(1, pC);
        lineBuffer[y].append(QChar::Space);
    }
}

bool TBuffer::replaceInLine(QPoint& P_begin, QPoint& P_end, const QString& with, TChar& format)
{
    const int x1 = P_begin.x();
    const int x2 = P_end.x();
    const int y1 = P_begin.y();
    const int y2 = P_end.y();
    if ((y1 >= static_cast<int>(buffer.size())) || (y2 >= static_cast<int>(buffer.size()))) {
        return false;
    }
    if ((x2 > static_cast<int>(buffer[y2].size())) || (x1 > static_cast<int>(buffer[y1].size()))) {
        return false;
    }
    if (x1 < 0 || x2 < 0) {
        return false;
    }
    // the erase() below corrupts the line when the start is past the end:
    // a range of negative length
    if (y1 > y2 || (y1 == y2 && x1 > x2)) {
        return false;
    }

    for (int y = y1; y <= y2; y++) {
        int x = 0;
        if (y == y1) {
            x = x1;
        }
        int x_end = buffer[y].size() - 1;
        if (y == y2) {
            x_end = x2;
        }
        // the guard above orders the range as a whole, but a line inside a
        // multi-line one can still start past its own end: an empty line has
        // an x_end of -1, and a first line selected from its very last column
        // leaves x at buffer[y].size(). Either way there is nothing on the line
        // to remove, and erase() over that range is the same reversed range.
        if (x > x_end) {
            continue;
        }
        noteRemovedLinks(buffer[y], mLinesRemovedTotal + y, x, x_end);
        forgetLooksOfRemovedCharacters(y, x, x_end);
        materialisePreTriggerPassLine(y);
        // Before the text changes, as the indent wrapping put in front of the row is counted from it
        markdownLineEdited(y, x, x_end - x, 0);
        lineBuffer[y].remove(x, x_end - x);
        buffer[y].erase(x, x_end);
        spliceEraseFromPreTriggerPassLine(y, x, x_end);
        noteTriggerPassLineEdit(y, x, x_end - x, 0);
    }

    // insert replacement
    insertInLine(P_begin, with, format);
    return true;
}

// What an OSC 8 link to rawUrl does and the tooltip it shows, with its style in mCurrentHyperlinkStyling and its menu in
// mCurrentHyperlinkMenu; false when Mudlet refuses the link
bool TBuffer::hyperlinkActionsForUri(const QString& rawUrl, QStringList& command, QStringList& hint, bool* hasCustomTooltip)
{
    // Parse query parameters for enhanced functionality
#if defined(DEBUG_OSC_PROCESSING)
    qDebug() << "[OSC] Raw URL for parameter parsing:" << rawUrl;
#endif
    // Reset styling to defaults before parsing
    mCurrentHyperlinkStyling = Mudlet::HyperlinkStyling();
    mCurrentHyperlinkMenu.clear();
    QMap<QString, QString> queryParams;
    parseUriQueryParameters(rawUrl, mCurrentHyperlinkStyling, queryParams);

#if defined(DEBUG_OSC_PROCESSING)
    qDebug() << "[OSC] Styling parsed directly from JSON (isUnderlined=" << mCurrentHyperlinkStyling.isUnderlined << ")";
#endif

    // Extract custom tooltip parameter
    QString customTooltip;

    if (queryParams.contains(qsl("tooltip"))) {
        customTooltip = UntrustedText::forAuthoredText(queryParams.value(qsl("tooltip")));
    }

    // Note: title is now parsed directly into mCurrentHyperlinkStyling by parseJsonHyperlinkConfig

    QString baseUrl = rawUrl;

    if (systemMayOpenUrl(QUrl(rawUrl))) {
        int queryStart = baseUrl.indexOf('?');
        if (queryStart != -1) {
            // Strip reserved parameters when corresponding OSC 8 features are enabled
            // (currently always true; will reflect NEW-ENVIRON negotiation once fully implemented)
            const bool stripConfig = mpHost->shouldStripOscHyperlinkConfigParam();
            const bool stripPreset = mpHost->shouldStripOscHyperlinkPresetParam();

            // Mudlet only removes what the style parser claims, which leaves two kinds of
            // parameter in place: one whose name is percent-encoded (%63%6F%6E%66%69%67
            // for "config"), since keys are compared as literal strings, and one with no
            // '=' at all, since the split gives that no key and the style parser passes
            // over it. Both are the server's own URL data.
            QStringList kept;
            for (const auto& parameter : splitOscQueryParameters(baseUrl.mid(queryStart + 1))) {
                if (parameter.hasSeparator && ((stripConfig && parameter.key == qsl("config")) || (stripPreset && parameter.key == qsl("preset")))) {
                    continue;
                }
                kept.append(parameter.text);
            }

            baseUrl = baseUrl.left(queryStart);
            if (!kept.isEmpty()) {
                baseUrl += '?' + kept.join('&');
            }
        }
    } else {
        // On a scheme the system does not open the whole query is Mudlet's, so a '?' in a gmcp: message has to be percent-encoded
        int queryStart = baseUrl.indexOf('?');
        if (queryStart != -1) {
            baseUrl = baseUrl.left(queryStart);
        }
    }


    if (baseUrl.startsWith(qsl("send:"))) {
        QString innerCommand = QUrl::fromPercentEncoding(baseUrl.mid(5).toUtf8());
        mCurrentHyperlinkStyling.actionScheme = Mudlet::HyperlinkStyling::ActionSend;
        mCurrentHyperlinkStyling.baseCommand = innerCommand;
        command = {qsl("send(%1, false)").arg(LuaLiteral::quote(innerCommand))};
        hint = {qsl("%1: %2").arg(QObject::tr("Send"), UntrustedText::forTarget(innerCommand))};
    } else if (baseUrl.startsWith(qsl("prompt:"))) {
        QString innerCommand = QUrl::fromPercentEncoding(baseUrl.mid(7).toUtf8());
        mCurrentHyperlinkStyling.actionScheme = Mudlet::HyperlinkStyling::ActionPrompt;
        mCurrentHyperlinkStyling.baseCommand = innerCommand;
        command = {qsl("sendCmdLine(%1)").arg(LuaLiteral::quote(innerCommand))};
        hint = {qsl("%1: %2").arg(QObject::tr("Prompt"), UntrustedText::forTarget(innerCommand))};
    } else if (baseUrl.startsWith(qsl("gmcp:"))) {
        QString whyNot;
        const auto gmcpLink = parseGmcpLinkUri(baseUrl, &whyNot);
        // A selection reports its state in the link's JSON object, so other data leaves it nowhere to go
        if (gmcpLink && mCurrentHyperlinkStyling.selection.hasSelectionSettings && !gmcpLink->dataAllowsSelection()) {
            whyNot = qsl("a selection link's data has to be a JSON object");
        }
        if (!gmcpLink || !whyNot.isEmpty()) {
            qWarning().noquote().nospace() << "TBuffer::decodeOSC(...) - Ignored a gmcp: link, as " << whyNot << ": \"" << baseUrl << "\"";
            return false;
        }
        const QString message = gmcpLink->message();
        mCurrentHyperlinkStyling.actionScheme = Mudlet::HyperlinkStyling::ActionGmcp;
        mCurrentHyperlinkStyling.baseCommand = message;
        command = {qsl("sendGMCP(%1)").arg(LuaLiteral::quote(message))};
        //: Start of the tooltip on a game's link that sends a GMCP message, followed by a colon and the message
        hint = {qsl("%1: %2").arg(QObject::tr("Send GMCP"), UntrustedText::forTarget(message))};
    } else if (baseUrl.startsWith(qsl("local:"))) {
        mCurrentHyperlinkStyling.actionScheme = Mudlet::HyperlinkStyling::ActionLocal;
        command = {QString()};
        hint = {QString()};
    } else {
        QUrl qurl(baseUrl);
        QString scheme = qurl.scheme().toLower();

        if (systemMayOpenUrl(qurl)) {
            baseUrl = MailtoUri::withOnlyMessageFields(baseUrl);
            if (baseUrl.isEmpty()) {
                qWarning().noquote() << "TBuffer::decodeOSC(...) - Ignored a mailto link with a field hidden in a recipient";
                return false;
            }
            mCurrentHyperlinkStyling.actionScheme = Mudlet::HyperlinkStyling::ActionOpenUrl;
            mCurrentHyperlinkStyling.baseCommand = baseUrl;
            command = {qsl("openUrl(%1)").arg(LuaLiteral::quote(baseUrl))};
            QString action = QObject::tr("Open browser to");
            if (scheme == qsl("mailto")) {
                //: Start of the tooltip on a game's link that opens the mail app, followed by a colon and the link's mailto: address
                action = QObject::tr("Write an email to");
            }
            hint = {qsl("%1: %2").arg(action, UntrustedText::forTarget(baseUrl))};
        } else if ((scheme == qsl("telnet") || scheme == qsl("telnets")) && parseTelnetUri(baseUrl)) {
            command = {qsl("connectFromGameLink(%1)").arg(LuaLiteral::quote(baseUrl))};
            //: Start of the tooltip on a link from the game to a game's address, which may be the game being played, followed by a colon and that address
            hint = {qsl("%1: %2").arg(QObject::tr("Connect to"), UntrustedText::forTarget(baseUrl))};
        } else {
            qWarning().noquote().nospace() << "TBuffer::decodeOSC(...) - Ignored untrusted or unsupported URI scheme: \"" << scheme << "\"";
            return false;
        }
    }

    // Add standalone tooltip support (for links without menus)
    if (!customTooltip.isEmpty() && (mCurrentHyperlinkMenu.isEmpty() || mCurrentHyperlinkMenu.size() < 2)) {
        // Replace the default hint with the custom tooltip
        hint = {customTooltip};
#if defined(DEBUG_OSC_PROCESSING)
        qDebug() << "[OSC] Added standalone tooltip:" << customTooltip;
#endif
    }

    // Handle menu functionality by extending commands and hints
    if (!mCurrentHyperlinkMenu.isEmpty()) {
#if defined(DEBUG_OSC_PROCESSING)
        qDebug() << "[OSC] Building menu commands from" << mCurrentHyperlinkMenu.size() << "menu items";
#endif
        QStringList menuCommands;
        QStringList menuHints;

        // Add menu items in pairs (label, command)
        // The first menu item becomes the link's own action (index 0), except on a local: link, where activating it opens the menu
        // All items (including first) appear in the menu (index 1+)
        for (int i = 0; i < mCurrentHyperlinkMenu.size() - 1; i += 2) {
            QString menuLabel = mCurrentHyperlinkMenu[i];
            QString menuCommand = mCurrentHyperlinkMenu[i + 1];

            // Determine command type based on prefix
            if (menuCommand.startsWith(qsl("send:"))) {
                QString innerCommand = QUrl::fromPercentEncoding(menuCommand.mid(5).toUtf8());
                menuCommands.append(qsl("send(%1, false)").arg(LuaLiteral::quote(innerCommand)));
                menuHints.append(UntrustedText::forAuthoredText(menuLabel));
            } else if (menuCommand.startsWith(qsl("prompt:"))) {
                QString innerCommand = QUrl::fromPercentEncoding(menuCommand.mid(7).toUtf8());
                menuCommands.append(qsl("sendCmdLine(%1)").arg(LuaLiteral::quote(innerCommand)));
                menuHints.append(UntrustedText::forAuthoredText(menuLabel));
            } else if (menuCommand.startsWith(qsl("gmcp:"), Qt::CaseInsensitive)) {
                // One that is not valid stays in the menu with nothing to run, so it shows greyed out, and is never typed at the game
                // An item has no parameters of its own, so a '?' here is the game's data, as it would be in a send: item
                QString whyNot;
                const auto gmcpItem = parseGmcpLinkUri(QString(menuCommand).replace(QLatin1Char('?'), qsl("%3F")), &whyNot);
                if (!gmcpItem) {
                    qWarning().noquote().nospace() << "TBuffer::decodeOSC(...) - Greyed out a gmcp: menu item, as " << whyNot << ": \"" << menuCommand << "\"";
                }
                menuCommands.append(gmcpItem ? qsl("sendGMCP(%1)").arg(LuaLiteral::quote(gmcpItem->message())) : QString());
                menuHints.append(UntrustedText::forAuthoredText(menuLabel));
            } else if (menuCommand.startsWith(qsl("local:"), Qt::CaseInsensitive)) {
                // An item is an action, and this has none: it is left out rather than typed at the game
                continue;
            } else if (menuCommand == qsl("-")) {
                // Special case: "-" creates a menu separator
                menuCommands.append(QString());
                menuHints.append(QString());
            } else if (const QString address = MailtoUri::withOnlyMessageFields(menuCommand); systemMayOpenUrl(QUrl(address))) {
                menuCommands.append(qsl("openUrl(%1)").arg(LuaLiteral::quote(address)));
                menuHints.append(UntrustedText::forAuthoredText(menuLabel));
            } else if (const QString menuScheme = QUrl(menuCommand).scheme().toLower(); menuScheme == qsl("telnet") || menuScheme == qsl("telnets")) {
                // One Mudlet could not connect to stays in the menu with nothing to run, so it shows greyed out
                menuCommands.append(parseTelnetUri(menuCommand) ? qsl("connectFromGameLink(%1)").arg(LuaLiteral::quote(menuCommand)) : QString());
                menuHints.append(UntrustedText::forAuthoredText(menuLabel));
            } else {
                // Treat as direct command
                menuCommands.append(qsl("send(%1, false)").arg(LuaLiteral::quote(menuCommand)));
                menuHints.append(UntrustedText::forAuthoredText(menuLabel));
            }
        }

        // Set the tooltip for the link (what shows on hover)
        // Use custom tooltip if provided, otherwise say how to open the menu
        QString linkTooltip;
        if (!customTooltip.isEmpty()) {
            // Custom tooltip explicitly provided
            linkTooltip = customTooltip;
        } else {
            // Default tooltip for menu links
            linkTooltip = QObject::tr("Right-click for menu");
            if (mCurrentHyperlinkStyling.actionScheme == Mudlet::HyperlinkStyling::ActionLocal) {
                //: Default tooltip on a game's link that opens its menu when clicked, rather than running the menu's first item
                linkTooltip = QObject::tr("Click for menu");
            }
        }

        // For menus, we need tooltip as first hint, then menu labels
        // This ensures tooltip.size() > commands.size() so only first hint shows in tooltip
        QStringList finalHints;
        finalHints.append(linkTooltip); // First: tooltip for hover
        finalHints.append(menuHints);   // Rest: the menu's item labels

        // Every item may have been left out or be a separator; then the link has no menu and keeps its own action and tooltip
        bool hasMenuItem = false;
        for (int i = 0; i < menuCommands.size(); ++i) {
            hasMenuItem = hasMenuItem || !menuCommands.at(i).isEmpty() || !menuHints.at(i).isEmpty();
        }
        if (hasMenuItem) {
            command = menuCommands;
            hint = finalHints;
        } else if (!customTooltip.isEmpty()) {
            hint = {customTooltip};
        }
#if defined(DEBUG_OSC_PROCESSING)
        qDebug() << "[OSC] Final menu commands:" << command;
        qDebug() << "[OSC] Final menu hints:" << hint;
#endif
    }

    if (hasCustomTooltip) {
        *hasCustomTooltip = !customTooltip.isEmpty();
    }
    return true;
}

// Ends the active hyperlink, from either the OSC 8 terminator or the end of the
// line for one the game never closed. Characters already stamped with the id
// stay clickable.
void TBuffer::finaliseActiveHyperlink()
{
    // The rest of a link split by a flush can arrive with the pointer or caret already on it; the redraw as they
    // leave restores its resting state
    const auto state = getLinkState(mCurrentHyperlinkLinkId);
    const bool keepsItsState = !mCurrentHyperlinkStyling.selection.disabled
                               && (state == Mudlet::HyperlinkStyling::StateHover || state == Mudlet::HyperlinkStyling::StateActive || state == Mudlet::HyperlinkStyling::StateFocus
                                   || state == Mudlet::HyperlinkStyling::StateFocusVisible);
    // Apply initial selection/disabled state styling when link closes (from selection branch)
    // OR apply :link pseudo-class styling for preset-only links (from compact branch)
    if (!keepsItsState && mCurrentHyperlinkLinkId > 0 && (mCurrentHyperlinkStyling.selection.hasSelectionSettings || mCurrentHyperlinkStyling.selection.disabled)) {
#if defined(DEBUG_OSC_PROCESSING)
        qDebug() << "[OSC] Queuing initial selection styling for link" << mCurrentHyperlinkLinkId << "selected:" << mCurrentHyperlinkStyling.selection.selected
                 << "disabled:" << mCurrentHyperlinkStyling.selection.disabled << "selectedStyle.hasCustomStyling:" << mCurrentHyperlinkStyling.selectedStyle.hasCustomStyling;
#endif
        if (mCurrentHyperlinkStyling.selection.disabled) {
            // saveLinkLooks() draws the disabled state as the line is committed
            setLinkState(mCurrentHyperlinkLinkId, Mudlet::HyperlinkStyling::StateDisabled);
        } else if (mCurrentHyperlinkStyling.selection.selected) {
            setLinkState(mCurrentHyperlinkLinkId, Mudlet::HyperlinkStyling::StateSelected);
            mPendingSelectionStyling.insert(mCurrentHyperlinkLinkId);
        }
    } else if (!keepsItsState && mCurrentHyperlinkLinkId > 0) {
        // Set initial :link pseudo-class state for regular links
        setLinkState(mCurrentHyperlinkLinkId, Mudlet::HyperlinkStyling::StateDefault);
        // No updateLinkCharacters() here: the link's text is not in the buffer yet, and saveLinkLooks()
        // draws the :link style over it once its line is committed
    }

    // On a Markdown line the columns are not known until its markers are taken out, so the link's spoiler and visibility
    // wait for the line: linkMarkdownLine() applies them to it rendered, applyWaitingLinkLooks() to it as sent
    const bool looksWaitForMarkdown = mCurrentHyperlinkLinkId > 0 && markdownLineUnderWay() && (mCurrentHyperlinkStyling.isSpoiler || mCurrentHyperlinkStyling.visibility.hasVisibilitySettings);
    if (looksWaitForMarkdown) {
        mMarkdownLinkLooks.insert(mCurrentHyperlinkLinkId, {mCurrentHyperlinkStyling, mCurrentHyperlinkStartLine == static_cast<int>(lineBuffer.size()) - 1});
    }

    // For spoilers, capture original text BEFORE any visibility concealment
    // This ensures spoiler reveal works even when combined with visibility actions
    if (!looksWaitForMarkdown && mCurrentHyperlinkLinkId > 0 && mCurrentHyperlinkStyling.isSpoiler) {
        if (!mServerWrapPendingLine.isEmpty() && !mCurrentHyperlinkStartsAfterHeldText) {
            mHeldSpoilerLinkId = mCurrentHyperlinkLinkId;
            mHeldSpoilerStartColumn = mCurrentHyperlinkStartColumn;
            mHeldSpoilerContinuationLength = static_cast<int>(mMudLine.length());
        } else {
            maskSpoilerText(mCurrentHyperlinkLinkId, mMudLine, mMudBuffer, mCurrentHyperlinkStartColumn, mMudLine.length() - mCurrentHyperlinkStartColumn);
        }
    }

    // Register with visibility manager if visibility settings exist
    // Visibility currently only supports single-line hyperlinks
    // Multi-line links will not have visibility management applied
    if (!looksWaitForMarkdown && mCurrentHyperlinkLinkId > 0 && mCurrentHyperlinkStyling.visibility.hasVisibilitySettings) {
        if (!mServerWrapPendingLine.isEmpty()) {
            // Held text may yet be joined on in front, shifting the columns, or be committed on its
            // own, leaving them as they are - so registered once that is known.
            mHeldVisibilities.append({mCurrentHyperlinkLinkId, mCurrentHyperlinkStartColumn, static_cast<int>(mMudLine.length()), mCurrentHyperlinkStartsAfterHeldText, mCurrentHyperlinkStyling});
        } else if (mCurrentHyperlinkStartLine == static_cast<int>(lineBuffer.size()) - 1) {
            registerLinkVisibility(mCurrentHyperlinkLinkId, mCurrentHyperlinkStartColumn, mMudLine.length() - mCurrentHyperlinkStartColumn, mCurrentHyperlinkStyling);
        } else {
#if defined(DEBUG_OSC_PROCESSING)
            qDebug() << "[OSC] Skipping visibility registration for multi-line hyperlink" << "(visibility only applies to single-line links)" << "- started on line" << mCurrentHyperlinkStartLine
                     << "ending on line" << static_cast<int>(lineBuffer.size()) - 1;
#endif
        }
    }

    mCurrentHyperlinkCommand.clear();
    mCurrentHyperlinkHint.clear();
    mCurrentHyperlinkLinkId = 0;
    // Ids are handed out again, so the print drawing cached for this link must not outlive it
    mPrintDrawingLinkId = 0;
    mHyperlinkActive = false;
    mHyperlinkEnteredMarkdown = false;
    mHyperlinkEnclosingMxpLinkId = 0;
    // Reset enhanced styling
    mCurrentHyperlinkStyling = Mudlet::HyperlinkStyling();
    mCurrentHyperlinkMenu.clear();
    // Reset visibility tracking
    mCurrentHyperlinkStartLine = 0;
    mCurrentHyperlinkStartColumn = 0;
    mCurrentHyperlinkStartsAfterHeldText = false;
    mCurrentHyperlinkText.clear();
}

// Registers a link on the line being built with the visibility manager, and conceals its text there
// if it should start concealed.
void TBuffer::registerLinkVisibility(const int linkId, const int column, const int length, const Mudlet::HyperlinkStyling& styling)
{
    if (!mpModel) {
        return;
    }
    if (length <= 0) {
#if defined(DEBUG_OSC_PROCESSING)
        qDebug() << "[OSC] Skipping registration for hyperlink with invalid length:" << length;
#endif
        return;
    }
    const QString linkText = mMudLine.mid(column, length);
    const int line = static_cast<int>(lineBuffer.size()) - 1;

#if defined(DEBUG_OSC_PROCESSING)
    qDebug() << "[OSC] Registering hyperlink" << linkId << "line:" << line << "col:" << column << "length:" << length << "text:" << linkText;
#endif
    const bool shouldStartConcealed = mpModel->mHyperlinkVisibilityManager.registerHyperlink(linkId, line, column, length, linkText, styling);

    // If link should start concealed, replace its text with spaces in mMudLine
    // Skip if spoiler already did this to avoid double-replacement
    if (shouldStartConcealed && !styling.isSpoiler) {
#if defined(DEBUG_OSC_PROCESSING)
        qDebug() << "[OSC] Link starts concealed - replacing text with spaces";
#endif
        // CRITICAL: Maintain exact character length to preserve buffer consistency
        // Even though emojis have different visual widths, we must keep the same
        // character count to avoid disrupting buffer indices and causing crashes.
        mMudLine.replace(column, length, QString(length, ' '));
    }
}

// Mudlet's own flush marker commits line part way through the active link,
// which carries on into the text after it: a spoiler's text so far is masked
// here, where finaliseActiveHyperlink() will not reach it, and the link's
// columns count from the start of the next line.
void TBuffer::carryActiveHyperlinkPastFlush(QString& line, const TLineFormat& format)
{
    if (mCurrentHyperlinkLinkId > 0 && mCurrentHyperlinkStyling.isSpoiler) {
        maskSpoilerText(mCurrentHyperlinkLinkId, line, format, mCurrentHyperlinkStartColumn, line.length() - mCurrentHyperlinkStartColumn);
    }
    mCurrentHyperlinkStartColumn = 0;
}

// revealSpoilerLink() hands out a spoiler's set-aside text a character at a time
// in buffer order, so the text of its characters on the lines comes first
void TBuffer::forgetSpoilerTextOnTheLines(const QSet<int>& linkIds)
{
    QHash<int, qsizetype> onTheLines;
    for (const int linkId : linkIds) {
        if (mLinkOriginalText.contains(linkId)) {
            onTheLines.insert(linkId, 0);
        }
    }
    if (onTheLines.isEmpty()) {
        return;
    }
    for (const TLineFormat& line : buffer) {
        for (const TChar& c : line) {
            if (const int id = c.linkIndex()) {
                if (const auto it = onTheLines.find(id); it != onTheLines.end()) {
                    ++it.value();
                }
            }
        }
    }
    for (auto it = onTheLines.cbegin(); it != onTheLines.cend(); ++it) {
        QString& originalText = mLinkOriginalText[it.key()];
        originalText.remove(0, it.value());
        if (originalText.isEmpty()) {
            mLinkOriginalText.remove(it.key());
        }
    }
}

// Sets a spoiler's text aside and masks it space for space. One spread over
// several lines is set aside a piece at a time, in the order
// revealSpoilerLink() restores it. Text not stamped with the spoiler's id, such
// as an MXP <SEND> inside it, is left alone: the reveal finds its text by that id.
void TBuffer::maskSpoilerText(const int linkId, QString& line, const std::vector<TChar>& format, const int column, const int length)
{
    if (length <= 0) {
        return;
    }
    QString& originalText = mLinkOriginalText[linkId];
    const int end = std::min(column + length, static_cast<int>(line.size()));
    for (int i = std::max(column, 0); i < end; ++i) {
        if (static_cast<size_t>(i) < format.size() && format[static_cast<size_t>(i)].linkIndex() != linkId) {
            continue;
        }
        originalText += line.at(i);
        line[i] = QChar::Space;
    }
}

void TBuffer::maskSpoilerText(const int linkId, QString& line, const TLineFormat& format, const int column, const int length)
{
    if (length <= 0) {
        return;
    }
    QString& originalText = mLinkOriginalText[linkId];
    const int end = std::min(column + length, static_cast<int>(line.size()));
    for (int i = std::max(column, 0); i < end; ++i) {
        if (static_cast<size_t>(i) < format.size() && format[i].linkIndex() != linkId) {
            continue;
        }
        originalText += line.at(i);
        line[i] = QChar::Space;
    }
}

// A scratch buffer has no model, so it cannot reach - and drop - the links of
// the buffer it was copied from.
THyperlinkVisibilityManager* TBuffer::hyperlinkVisibilityManagerOrNull()
{
    return mpModel ? &mpModel->mHyperlinkVisibilityManager : nullptr;
}

// What pads a short line and fills a cut: the model's current format without
// its link, or the built-in default for a buffer that is nobody's model's.
TChar TBuffer::currentFormat() const
{
    TChar format;
    if (mpModel) {
        format.mFgColor = mpModel->mFormatCurrent.mFgColor;
        format.mBgColor = mpModel->mFormatCurrent.mBgColor;
        format.mFlags = mpModel->mFormatCurrent.allDisplayAttributes();
    }
    return format;
}

void TBuffer::clear()
{
    mSilenceIncomingLines = false;
    // Clearing the display is not gagging: flush any deferred log text before
    // the deleteLines() calls below would discard it, so a received line that
    // was still pending for logging is not lost from the log file.
    // mainConsoleModelOrNull() rather than mainConsoleModel() because this runs
    // from the TBuffer constructor, and the main console's buffer is built
    // inside the very model Host has not taken hold of yet.
    TConsoleModel* pModel = mpHost.isNull() ? nullptr : mpHost->mainConsoleModelOrNull();
    if (pModel && this == &pModel->buffer && pModel->mLogToLogFile) {
        logRemainingOutput();

        // A line whose own trigger calls clearWindow() has been committed and
        // displayed, but commitLine() defers its log() call until runTriggers()
        // returns - and the deleteLines() below will reset its commit index to
        // -1, suppressing that call. Log those still-pending lines now so they
        // are not lost. mCommitLineIndices holds them in display order.
        for (const int commitLineIndex : mCommitLineIndices) {
            if (commitLineIndex >= 0 && commitLineIndex < static_cast<int>(lineBuffer.size())) {
                pModel->mLogStream << assembleLog(commitLineIndex, commitLineIndex);
            }
        }
        pModel->mLogStream.flush();

        lastTextToLog.clear();
        lastLoggedFromLine = -1;
        lastloggedToLine = -1;
    }

    // A spoiler outliving the lines about to go would otherwise reveal their text over what is left of it
    QSet<int> outlivingLinkIds = linkIdsOnTheLinesStillToCome();
    if (mHyperlinkActive) {
        outlivingLinkIds.insert(mCurrentHyperlinkLinkId);
    }
    forgetSpoilerTextOnTheLines(outlivingLinkIds);
    // The open link ends here, as its close would have ended it
    if (mHyperlinkActive) {
        mHeldLinkEndedByClear = !mServerWrapPendingLine.isEmpty() && !mCurrentHyperlinkStartsAfterHeldText ? mCurrentHyperlinkLinkId : 0;
        finaliseActiveHyperlink();
    }
    mCurrentHyperlinkCommand.clear();
    mCurrentHyperlinkHint.clear();
    mCurrentHyperlinkLinkId = 0;
    mHyperlinkActive = false;
    mHyperlinkEnclosingMxpLinkId = 0;

    // every line is about to go, so the tracked links and any announcement queued for them go with it,
    // but for those on the line still to come, which lands where it lands only once the game ends it:
    // a script may print first
    auto* pHyperlinkManager = hyperlinkVisibilityManagerOrNull();
    QList<TrackedHyperlink> linksStillToCome;
    if (pHyperlinkManager) {
        linksStillToCome = pHyperlinkManager->takeLinks(linkIdsOnTheLinesStillToCome());
        pHyperlinkManager->clear();
    }

    // Cleared first: forgetting looks line by line in deleteLines() would recount every later line for each one
    mLinkLooks.clear();
    while (!buffer.empty()) {
        if (!deleteLines(0, 0)) {
            break;
        }
    }
    if (pHyperlinkManager) {
        pHyperlinkManager->trackAwaitingTheirLine(linksStillToCome);
    }

    // The game's unended or held line, and an open MXP link, carry their ids on past the clear
    clearLinkState(liveLinkIdsOutsideTheLines());

    buffer.emplace_back();
    lineBuffer << QString();
    timeBuffer << csmNoTimeStamp;
    promptBuffer.push_back(false);
    wrapGapBuffer.append(0);
    markdownBuffer.append(0);
    if (mLineIdsKept) {
        lineIdBuffer.append(mNextLineId++);
    }
}

void TBuffer::clearLinkState(const QSet<int>& stillLiveLinkIds)
{
    mLinkIdsRemovedSinceSweep.clear();
    if (mLinkStore.pristine() && mLinkStates.isEmpty() && mVisitedLinks.isEmpty() && mLinkSelectionState.isEmpty() && mLinkOriginalBackgrounds.isEmpty() && mLinkLooks.isEmpty()
        && mLinkOriginalText.isEmpty() && mPendingSelectionStyling.isEmpty() && !mCurrentHoveredLinkIndex && !mCurrentActiveLinkIndex && !mCurrentFocusedLinkIndex && !mLastClickedLinkIndex) {
        return;
    }

    Host* pH = mpHost;
    const QSet<int> activeLinkIds = collectLiveLinkIdsResettingIssueLines() | stillLiveLinkIds;

    if (pH) {
        const QList<int> removedIds = mLinkStore.removeUnreferencedLinks(activeLinkIds, pH);
        if (mpModel && mpModel->mNotifier.linkChangedConnected()) {
            for (const int id : removedIds) {
                emit mpModel->mNotifier.linkChanged(id);
            }
        }
    } else {
        qWarning() << "TBuffer::clearLinkState() WARNING - mpHost is null, cannot remove unreferenced links from store";
    }

    QSet<int> staleIds;

    auto collectStale = [&activeLinkIds, &staleIds](const auto& map) {
        for (auto it = map.constBegin(); it != map.constEnd(); ++it) {
            if (!activeLinkIds.contains(it.key())) {
                staleIds.insert(it.key());
            }
        }
    };

    collectStale(mLinkStates);
    collectStale(mVisitedLinks);
    collectStale(mLinkSelectionState);
    collectStale(mLinkOriginalBackgrounds);
    collectStale(mLinkLooks);
    collectStale(mLinkOriginalText);
    collectStale(mHyperlinkUris);
    collectStale(mMarkdownLinkLooks);

    for (int key : staleIds) {
        mLinkStates.remove(key);
        mVisitedLinks.remove(key);
        mLinkSelectionState.remove(key);
        mLinkOriginalBackgrounds.remove(key);
        mLinkLooks.remove(key);
        mLinkOriginalText.remove(key);
        mHyperlinkUris.remove(key);
        mMarkdownLinkLooks.remove(key);
    }

    // Prevent applyPendingSelectionStyling from updating non-existent links
    mPendingSelectionStyling &= activeLinkIds;

    // Reset hover/active/focus state if those links are gone
    if (!activeLinkIds.contains(mCurrentHoveredLinkIndex)) {
        mCurrentHoveredLinkIndex = 0;
    }

    if (!activeLinkIds.contains(mCurrentActiveLinkIndex)) {
        mCurrentActiveLinkIndex = 0;
    }

    if (!activeLinkIds.contains(mCurrentFocusedLinkIndex)) {
        mCurrentFocusedLinkIndex = 0;
    }

    if (!activeLinkIds.contains(mLastClickedLinkIndex)) {
        mLastClickedLinkIndex = 0;
    }
}

QSet<int> TBuffer::collectActiveLinkIds() const
{
    QSet<int> activeLinkIds;

    for (const auto& line : buffer) {
        for (const TChar& tchar : line) {
            int linkId = tchar.linkIndex();

            if (linkId > 0) {
                activeLinkIds.insert(linkId);
            }
        }
    }

    return activeLinkIds;
}

// The newest copy of an id may never have reached the buffer, so each id's issue
// line becomes that of its lowest copy, the one whose removal has to be recorded
QSet<int> TBuffer::collectLiveLinkIdsResettingIssueLines()
{
    QSet<int> liveLinkIds;
    mLinkIdIssuedAtLine.clear();
    for (int y = 0, total = static_cast<int>(buffer.size()); y < total; ++y) {
        int previousId = 0;
        for (const TChar& c : buffer[y]) {
            const int id = c.linkIndex();
            if (id && id != previousId) {
                liveLinkIds.insert(id);
                mLinkIdIssuedAtLine.insert(id, mLinesRemovedTotal + y);
                previousId = id;
            }
        }
    }
    return liveLinkIds;
}

// A concealed link's characters carry no index, and a link the game is still
// writing has none in a line yet, so a sweep has to be told of both
QSet<int> TBuffer::liveLinkIdsOutsideTheLines()
{
    QSet<int> ids = mpModel ? mpModel->mHyperlinkVisibilityManager.trackedLinkIds() : QSet<int>();
    if (mHyperlinkActive && mCurrentHyperlinkLinkId) {
        ids.insert(mCurrentHyperlinkLinkId);
    }
    if (mHyperlinkEnclosingMxpLinkId) {
        ids.insert(mHyperlinkEnclosingMxpLinkId);
    }
    // The MXP client issues its ids from the main console's store, not this buffer's
    TConsoleModel* pMainModel = mpHost.isNull() ? nullptr : mpHost->mainConsoleModelOrNull();
    if (pMainModel && this == &pMainModel->buffer && mpHost->mMxpClient.isInLinkMode() && mpHost->mMxpClient.linkId()) {
        ids.insert(mpHost->mMxpClient.linkId());
    }
    ids |= linkIdsOnTheLinesStillToCome();
    // A table's rows wait in the parser until it is complete, on no line yet
    if (mpMarkdown) {
        ids |= mpMarkdown->mParser.heldLinkIds();
    }
    for (auto link = mMarkdownLinksToCommit.cbegin(); link != mMarkdownLinksToCommit.cend(); ++link) {
        ids.insert(link.key());
    }
    return ids;
}

// The line the game is still sending, and the one held for a server wrap
QSet<int> TBuffer::linkIdsOnTheLinesStillToCome() const
{
    QSet<int> ids;
    for (const TLineFormat* pPending : {&mMudBuffer, &mServerWrapPendingBuffer}) {
        int previousId = 0;
        for (const TChar& c : *pPending) {
            const int id = c.linkIndex();
            if (id && id != previousId) {
                ids.insert(id);
                previousId = id;
            }
        }
    }
    return ids;
}

void TBuffer::clearLastLine()
{
    if (!buffer.empty()) {
        materialisePreTriggerPassLine(static_cast<int>(buffer.size()) - 1);
        noteRemovedLinks(buffer.back(), mLinesRemovedTotal + static_cast<qint64>(buffer.size()) - 1);
        forgetLooksOfRemovedCharacters(static_cast<int>(buffer.size()) - 1, 0, -1);
        buffer.back().clear();
        if (!lineBuffer.isEmpty()) {
            lineBuffer.back().clear();
        }
        // what goes in its place starts a line rather than carrying on one
        if (!timeBuffer.isEmpty() && timeBuffer.back() == csmWrappedLineTimeStamp) {
            timeBuffer.back() = csmNoTimeStamp;
        }
    }
}

bool TBuffer::deleteLine(int y)
{
    return deleteLines(y, y);
}

void TBuffer::shrinkBuffer()
{
    // The link sweep below reads every character in the buffer, so it waits for a
    // quarter of the buffer to be trimmed
    bool sweepLinks = mLinesUntilLinkSweep <= 0;
    const bool noteLinks = !sweepLinks && !mLinkStore.pristine();
    const qint64 firstTrimmedLine = mLinesRemovedTotal;
    // Not told: link() of an id still in the store reads the whole buffer, and an app reading it for every link of
    // every trim would do that thousands of times a trim. The sweep tells of each id once it is out of the store.
    if (noteLinks) {
        for (int i = 0; i < mBatchDeleteSize; ++i) {
            noteRemovedLinks(buffer[i], firstTrimmedLine + i, 0, -1, false);
        }
    }

    triggerPassLinesRemoved(0, mBatchDeleteSize - 1);
    if (mpModel && mpModel->mNotifier.linesRemovedConnected()) {
        emit mpModel->mNotifier.linesRemoved(0, mBatchDeleteSize - 1, true);
    }
    for (int i = 0; i < mBatchDeleteSize; ++i) {
        // The lines going away were written a whole buffer ago, so freeing each
        // one stalls on a cache miss for its allocator header. Asking for the
        // headers a few lines ahead overlaps those misses with the frees in
        // front of them.
        constexpr int prefetchDistance = 8;
        if (prefetchDistance < lineBuffer.size() && static_cast<size_t>(prefetchDistance) < buffer.size()) {
            prefetchAllocatorHeader(lineBuffer.at(prefetchDistance).constData(), sizeof(QArrayData));
            if (const TChar* chars = buffer[prefetchDistance].heapData()) {
                prefetchAllocatorHeader(chars, 0);
            }
        }
        if (const quint32 id = markdownBuffer.at(0); id && mpMarkdown) {
            if (markdownBuffer.size() > 1 && markdownBuffer.at(1) == 0 && wrapsFromPreviousLine(1)) {
                rebaseMarkdownBlock(id, markdownHandOnDelta(0, 1));
                markdownBuffer[1] = id;
            } else {
                mpMarkdown->forget(id);
            }
        }
        lineBuffer.pop_front();
        promptBuffer.pop_front();
        timeBuffer.pop_front();
        wrapGapBuffer.pop_front();
        markdownBuffer.pop_front();
        buffer.pop_front();
        mCursorY--;
    }
    if (mLineIdsKept) {
        lineIdBuffer.remove(0, mBatchDeleteSize);
    }
    // We need to adjust the search result line as some lines have now gone
    // away:
    if (mpModel) {
        // Once they have gone, as what is held is read back from the lines left
        mpModel->heldForLineShownLinesRemoved(0, mBatchDeleteSize - 1);
        mpModel->mCurrentSearchResult = qMax(0, mpModel->mCurrentSearchResult - mBatchDeleteSize);
        // As mCursorY above, which a real view's upper pane takes its line from as it repaints
        if (mpModel->mScrolledBackTo) {
            mpModel->mScrolledBackTo = std::max(0, *mpModel->mScrolledBackTo - mBatchDeleteSize);
        }
        // A script's cursor and selection name their line by number, so they move up with it, or to the top when it went
        QPoint& userCursor = mpModel->mUserCursor;
        userCursor = (userCursor.y() < mBatchDeleteSize) ? QPoint() : QPoint(userCursor.x(), userCursor.y() - mBatchDeleteSize);
        if (mpModel->mEngineCursor >= 0) {
            mpModel->mEngineCursor = std::max(0, mpModel->mEngineCursor - mBatchDeleteSize);
        }
        if (mpModel->P_begin.y() < mBatchDeleteSize) {
            mpModel->deselect();
        } else {
            mpModel->P_begin.ry() -= mBatchDeleteSize;
            mpModel->P_end.ry() -= mBatchDeleteSize;
        }
    }
    if (mLastFoundLine >= mBatchDeleteSize) {
        mFirstFoundLine = std::max(0, mFirstFoundLine - mBatchDeleteSize);
        mLastFoundLine -= mBatchDeleteSize;
    } else {
        mFirstFoundLine = -1;
        mLastFoundLine = -1;
    }

    // The removed leading lines shift every remaining index down; keep the
    // deferred logging state pointing at the same lines
    if (lastloggedToLine >= mBatchDeleteSize) {
        lastLoggedFromLine = qMax(0, lastLoggedFromLine - mBatchDeleteSize);
        lastloggedToLine -= mBatchDeleteSize;
    } else if (lastLoggedFromLine >= 0) {
        lastLoggedFromLine = -1;
        lastloggedToLine = -1;
    }
    for (auto& commitLineIndex : mCommitLineIndices) {
        if (commitLineIndex >= 0) {
            commitLineIndex = (commitLineIndex < mBatchDeleteSize) ? -1 : commitLineIndex - mBatchDeleteSize;
        }
    }
    if (mSelectionStylingFromLine >= 0) {
        mSelectionStylingFromLine = std::max(0, mSelectionStylingFromLine - mBatchDeleteSize);
    }

    // Tracked OSC 8 hyperlinks are addressed by line number, so they shift with
    // everything else - any whose line just went away are dropped
    if (mpModel) {
        const QList<int> droppedLinkIds = mpModel->mHyperlinkVisibilityManager.adjustLineNumbers(0, mBatchDeleteSize);
        // A concealed link's characters carry no index, so only its tracking says it was trimmed
        if (noteLinks) {
            for (const int id : droppedLinkIds) {
                noteRemovedLinkId(id, firstTrimmedLine + mBatchDeleteSize - 1, false);
            }
        }
    }
    mLinesRemovedTotal += mBatchDeleteSize;
    mLinesTrimmedTotal += mBatchDeleteSize;
    // Enter runs the focused link, so a trim that removes that one sweeps at once
    sweepLinks = sweepLinks || (mCurrentFocusedLinkIndex && mLinkIdsRemovedSinceSweep.contains(mCurrentFocusedLinkIndex));

    if (sweepLinks) {
        mLinesUntilLinkSweep = mLinesLimit / 4;
        clearLinkState(liveLinkIdsOutsideTheLines());
    }
    mLinesUntilLinkSweep -= mBatchDeleteSize;

    // Everything below needs the Host, whether or not there is a view: on app
    // quit the profile is destroyed while its widgets are still only queued for
    // deletion, so a live view is no promise that mpHost survived with it.
    if (mpHost.isNull()) {
        return;
    }

    // Scripts keep their own line-index bookkeeping, so they have to be told
    // the indexes shifted whether or not anyone is watching the text:
    if (mpModel && mpModel->mScriptAddressable) {
        // Signal to lua subsystem that indexes into the Console will need adjusting
        TEvent bufferShrinkEvent{};
        bufferShrinkEvent.mArgumentList.append(QLatin1String("sysBufferShrinkEvent"));
        bufferShrinkEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        bufferShrinkEvent.mArgumentList.append(mpModel->mConsoleName);
        bufferShrinkEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        bufferShrinkEvent.mArgumentList.append(QString::number(mBatchDeleteSize));
        bufferShrinkEvent.mArgumentTypeList.append(ARGUMENT_TYPE_NUMBER);
        mpHost->raiseEvent(bufferShrinkEvent);
    }
}

bool TBuffer::deleteLines(int from, int to)
{
    if ((from >= 0) && (from < static_cast<int>(buffer.size())) && (from <= to) && (to < static_cast<int>(buffer.size()))) {
        const int delta = to - from + 1;
        for (int i = from; i <= to; ++i) {
            noteRemovedLinks(buffer[i], mLinesRemovedTotal + i);
            forgetLooksOfRemovedCharacters(i, 0, -1);
        }

        // Before the stamps change below, which would hide that the row after the range continues a paragraph
        if (mpMarkdown) {
            retireMarkdownRows(from, to);
        }
        // A line continuing a logical line that starts in the range takes the stamp of the last
        // line there to start one; below a range of continuations alone it still continues the line above
        if (wrapsFromPreviousLine(to + 1)) {
            for (int i = to; i >= from; --i) {
                if (!wrapsFromPreviousLine(i)) {
                    timeBuffer[to + 1] = timeBuffer.at(i);
                    if (mLineIdsKept) {
                        lineIdBuffer[to + 1] = lineIdBuffer.at(i);
                    }
                    break;
                }
            }
        }

        triggerPassLinesRemoved(from, to);
        if (mpModel && mpModel->mNotifier.linesRemovedConnected()) {
            emit mpModel->mNotifier.linesRemoved(from, to, false);
        }
        lineBuffer.remove(from, delta);
        timeBuffer.remove(from, delta);
        promptBuffer.remove(from, delta);
        wrapGapBuffer.remove(from, delta);
        markdownBuffer.remove(from, delta);
        if (mLineIdsKept) {
            lineIdBuffer.remove(from, delta);
        }

        buffer.erase(buffer.begin() + from, buffer.begin() + to + 1);
        if (mpModel) {
            mpModel->heldForLineShownLinesRemoved(from, to);
        }
        if (mLastFoundLine >= from) {
            mLastFoundLine = (mLastFoundLine > to) ? mLastFoundLine - delta : from - 1;
            if (mFirstFoundLine > to) {
                mFirstFoundLine -= delta;
            } else if (mFirstFoundLine > from) {
                mFirstFoundLine = from;
            }
            if (mLastFoundLine < mFirstFoundLine) {
                mFirstFoundLine = -1;
                mLastFoundLine = -1;
            }
        }

        // Keep the deferred logging state in step with the removed lines so
        // pending text is only dropped when the lines it holds were deleted
        if (lastloggedToLine >= from && lastLoggedFromLine <= to) {
            if ((from <= lastLoggedFromLine && lastloggedToLine <= to) || lastTextToLog.isEmpty() || mpHost.isNull()) {
                lastTextToLog.clear();
                lastLoggedFromLine = -1;
                lastloggedToLine = -1;
            } else {
                // only part of the pending range was deleted - rebuild the
                // pending text from the lines that survived
                lastLoggedFromLine = (lastLoggedFromLine < from) ? lastLoggedFromLine : from;
                lastloggedToLine = (lastloggedToLine > to) ? lastloggedToLine - delta : from - 1;
                lastTextToLog = assembleLog(lastLoggedFromLine, lastloggedToLine);
            }
        } else if (lastLoggedFromLine > to) {
            lastLoggedFromLine -= delta;
            lastloggedToLine -= delta;
        }
        for (auto& commitLineIndex : mCommitLineIndices) {
            if (commitLineIndex >= from && commitLineIndex <= to) {
                commitLineIndex = -1;
            } else if (commitLineIndex > to) {
                commitLineIndex -= delta;
            }
        }
        if (mSelectionStylingFromLine > from) {
            mSelectionStylingFromLine = std::max(from, mSelectionStylingFromLine - delta);
        }

        // Tracked OSC 8 hyperlinks are addressed by line number too, so they
        // shift with everything else - any whose line just went away are dropped
        if (auto* pHyperlinkManager = hyperlinkVisibilityManagerOrNull()) {
            const QList<int> droppedLinkIds = pHyperlinkManager->adjustLineNumbers(from, delta);
            for (const int id : droppedLinkIds) {
                noteRemovedLinkId(id, mLinesRemovedTotal + to);
            }
        }
        // Lines above the deleted ones now read as later than they are, which only records more
        mLinesRemovedTotal += delta;
        return true;
    }
    return false;
}

bool TBuffer::applyLink(const QPoint& P_begin, const QPoint& P_end, const QStringList& linkFunction, const QStringList& linkHint, QVector<int> luaReference)
{
    const int x1 = P_begin.x();
    const int x2 = P_end.x();
    const int y1 = P_begin.y();
    const int y2 = P_end.y();
    int linkID = 0;

    // clang-format off
    if ((x1 >= 0)
        && ((x2 > x1) || (y2 > y1))
        && ((y2 >= 0) && (y2 < static_cast<int>(buffer.size())))
        && (x1 < static_cast<int>(buffer.at(y1).size()))) {
        // clang-format on

        /*
         * Even if the end selection is out of bounds we still apply the format
         * until the end of the line to simplify and ultimately speed up user
         * scripting (no need to calc end of line) - so we don't use:
         * && ( x2 < static_cast<int>(buffer.at(y2).size()) ) )
         */
        for (int y = y1; y <= y2; ++y) {
            materialisePreTriggerPassLine(y);
            int x = 0;
            if (y == y1) {
                x = x1;
            }
            // The old link drops its saved looks for these characters, and its drawing comes off them
            forgetLooksOfRemovedCharacters(y, x, y == y2 ? x2 : -1);
            while (x < static_cast<int>(buffer.at(y).size())) {
                if (y >= y2) {
                    if (x >= x2) {
                        return true;
                    }
                }
                if (linkID == 0) {
                    linkID = addLinkToStore(linkFunction, linkHint, luaReference, QString(), y1);
                }
                TChar& c = buffer.at(y).expand().at(x++);
                if (c.mLinkIndex && c.mLinkIndex != linkID) {
                    noteRemovedLinkId(c.mLinkIndex, mLinesRemovedTotal + y);
                }
                c.mLinkIndex = linkID;
            }
        }
        return true;
    }
    return false;
}

// The columns [from, to) of line y that styling from (x1, y1) to (x2, y2) reaches: on to the end of
// every line but the last, which stops at x2
static std::pair<int, int> styledColumns(const TLineFormat& line, const int y, const int x1, const int y1, const int x2, const int y2)
{
    const int size = static_cast<int>(line.size());
    const int from = (y == y1) ? x1 : 0;
    const int to = (y >= y2) ? std::min(x2, size) : size;
    return {from, std::max(from, to)};
}

// Replaces (bool)TBuffer::applyXxxx(QPoint& P_begin, QPoint& P_end, bool state)
// where Xxxxx is Bold, Italics, Strikeout, Underline
// Can set multiple attributes to given state
bool TBuffer::applyAttribute(const QPoint& P_begin, const QPoint& P_end, const TChar::AttributeFlags attributes, const bool state)
{
    const int x1 = P_begin.x();
    const int x2 = P_end.x();
    const int y1 = P_begin.y();
    const int y2 = P_end.y();

    // clang-format off
    if ((x1 >= 0)
        && ((x2 > x1) || (y2 > y1))
        && ((y2 >= 0) && (y2 < static_cast<int>(buffer.size())))
            && (x1 < static_cast<int>(buffer[y1].size()))) {
        // clang-format on

        /*
         * Even if the end selection is out of bounds we still apply the format
         * until the end of the line to simplify and ultimately speed up user
         * scripting (no need to calc end of line) - so we don't use:
         * && ( x2 < static_cast<int>(buffer.at(y2).size()) ) )
         */

        if (state && (attributes & TChar::Found)) {
            noteFoundLines(y1, y2);
        }
        // No materialisePreTriggerPassLine(): color matching reads only foreground()/background(), and
        // snapshotting would copy every line for a script that styles all of them.
        for (int y = y1; y <= y2; ++y) {
            TLineFormat& line = buffer.at(y);
            const auto [from, to] = styledColumns(line, y, x1, y1, x2, y2);
            if (TChar* pShared = (from == 0 && to == static_cast<int>(line.size())) ? line.sharedFormat() : nullptr) {
                pShared->setAttributes(attributes, state);
            } else if (from < to) {
                std::vector<TChar>& chars = line.expand();
                for (int x = from; x < to; ++x) {
                    chars[x].setAttributes(attributes, state);
                }
            }
        }
        return true;
    }
    return false;
}

bool TBuffer::applyFgColor(const QPoint& P_begin, const QPoint& P_end, const QColor& newColor)
{
    const int x1 = P_begin.x();
    const int x2 = P_end.x();
    const int y1 = P_begin.y();
    const int y2 = P_end.y();

    // clang-format off
    if ((x1 >= 0)
        && ((x2 > x1) || (y2 > y1))
        && ((y2 >= 0) && (y2 < static_cast<int>(buffer.size())))
            && (x1 < static_cast<int>(buffer[y1].size()))) {
        // clang-format on

        /*
         * Even if the end selection is out of bounds we still apply the format
         * until the end of the line to simplify and ultimately speed up user
         * scripting (no need to calc end of line) - so we don't use:
         * && ( x2 < static_cast<int>(buffer.at(y2).size()) ) )
         */

        for (int y = y1; y <= y2; ++y) {
            materialisePreTriggerPassLine(y);
            TLineFormat& line = buffer.at(y);
            const auto [from, to] = styledColumns(line, y, x1, y1, x2, y2);
            if (TChar* pShared = (from == 0 && to == static_cast<int>(line.size())) ? line.sharedFormat() : nullptr) {
                pShared->setForeground(newColor);
            } else if (from < to) {
                std::vector<TChar>& chars = line.expand();
                for (int x = from; x < to; ++x) {
                    chars[x].setForeground(newColor);
                }
            }
        }
        return true;
    }
    return false;
}

bool TBuffer::applyBgColor(const QPoint& P_begin, const QPoint& P_end, const QColor& newColor)
{
    const int x1 = P_begin.x();
    const int x2 = P_end.x();
    const int y1 = P_begin.y();
    const int y2 = P_end.y();

    // clang-format off
    if ((x1 >= 0)
        && ((x2 > x1) || (y2 > y1))
        && ((y2 >= 0) && (y2 < static_cast<int>(buffer.size())))
            && (x1 < static_cast<int>(buffer[y1].size()))) {
        // clang-format on

        /*
         * Even if the end selection is out of bounds we still apply the format
         * until the end of the line to simplify and ultimately speed up user
         * scripting (no need to calc end of line) - so we don't use:
         * && ( x2 < static_cast<int>(buffer.at(y2).size()) ) )
         */

        for (int y = y1; y <= y2; ++y) {
            materialisePreTriggerPassLine(y);
            TLineFormat& line = buffer.at(y);
            const auto [from, to] = styledColumns(line, y, x1, y1, x2, y2);
            if (TChar* pShared = (from == 0 && to == static_cast<int>(line.size())) ? line.sharedFormat() : nullptr) {
                pShared->setBackground(newColor);
            } else if (from < to) {
                std::vector<TChar>& chars = line.expand();
                for (int x = from; x < to; ++x) {
                    chars[x].setBackground(newColor);
                }
            }
        }
        return true;
    }
    return false;
}

QStringList TBuffer::getEndLines(int n)
{
    QStringList linesList;
    for (int i = getLastLineNumber() - n, total = getLastLineNumber(); i < total; ++i) {
        linesList << line(i);
    }
    return linesList;
}

// This actually only works on a SINGLE line at a time - so was restuctured to
// reflect that in the arguments needed - with sensible defaults on all
// arguments - the positions within the line refer to raw QChar/TChar indexes
// and not graphemes, it is up to the caller to ensure those indexes are useful
// this method only checks that they fit.
// Note: spacePadding is expected to be non-zero on ONLY the first call to this
// method - it is needed to pad the first line out when the first line of a
// selection is not a complete line of text and there are more lines to follow
QString TBuffer::bufferToHtml(const bool showTimeStamp /*= false*/, const int row /*= -1*/, const int endColumn /*= -1*/, const int startColumn /*= 0*/, int spacePadding /*= 0*/)
{
    int pos = startColumn;
    QString s;
    if (row < 0 || row >= static_cast<int>(buffer.size())) {
        // Empty string
        return s;
    }

    // std:deque uses std::deque:size_type as index type which is unsigned,
    // but row (and pos) are signed ints...!
    auto cookedRow = static_cast<size_t>(row);

    if ((pos < 0) || (pos >= static_cast<int>(buffer.at(cookedRow).size()))) {
        pos = 0;
    }

    int lastPos = endColumn;
    if (lastPos < 0 || lastPos > static_cast<int>(buffer.at(cookedRow).size())) {
        // lastPos is now at ONE PAST the last valid one to use to index into
        // row - this can have been triggered by a -1 argument
        lastPos = static_cast<int>(buffer.at(cookedRow).size());
    }
    // Room for the text and a span or two of markup, so most lines are built
    // without regrowing the string
    s.reserve(160 + 2 * (lastPos - pos));

    TChar::AttributeFlags currentFlags = TChar::None;
    QRgb currentFgColor = qRgb(0, 0, 0);
    QRgb currentBgColor = qRgb(0, 0, 0);
    int currentLinkIndex = 0;
    // This combination of color values (black on black) cannot usefully be used in practice
    // - so use as initialization values

    // Assume we are on the first line until told otherwise - and we will need
    // to NOT close a previous <span ...>:
    bool firstSpan = true;
    // If times stamps are to be shown AND the first line is a partial
    // then we need:
    // <span timestamp format>Timestamp (13 chars)</span><span default>___padding spaces___</span><span first chunk style>first chunk...
    // we will NOT need a closing "</span>"
    const QColor consoleBgColor{mpModel ? mpModel->mBgColor : QColor(Qt::black)};
    if (showTimeStamp && timeBuffer.at(row) != csmNoTimeStamp) {
        // Use the console's background so the timestamp blends in with the
        // rest of the text, as done in TTextEdit::layoutLine(...).
        s.append(QLatin1StringView("<span style=\"color: rgb(200,150,0); background: "));
        s.append(consoleBgColor.name());
        s.append(QLatin1StringView("; \">"));
        const QString timeStamp = timeStampText(row);
        s.append(QStringView(timeStamp).left(TBuffer::smTimeStampFormat.length()));
        // Set the current idea of what the formatting is so we can spot if it
        // changes:
        currentFgColor = qRgb(200, 150, 0);
        currentBgColor = consoleBgColor.rgba();
        currentFlags = TChar::None;
        // We are no longer before the first span - so we need to flag that
        // there will be one to close:
        firstSpan = false;
    }

    if (spacePadding > 0) {
        // used for "copy HTML", this is the first line of selection (because of
        // the padding needed)
        if (firstSpan) {
            // Must skip the close of the preceding span as there isn't one
            firstSpan = false;
        } else {
            s.append(QLatin1String("</span>"));
        }

        // Pad out with spaces to the right so a partial first line lines up
        s.append(qsl("<span>%1").arg(QString(spacePadding, QChar::Space)));
    }

    const TLineFormat& lineChars = buffer.at(cookedRow);
    const QString& lineText = lineBuffer.at(row);
    // Text is read in runs straight from the QString, so never past its end
    lastPos = std::min(lastPos, static_cast<int>(lineText.size()));
    const bool enableBlink = (mpHost != nullptr) && mpHost->getEnableBlinkText();
    int textRunStart = pos;
    for (; pos < lastPos; ++pos) {
        const TChar& ch = lineChars[static_cast<size_t>(pos)];
        const int charLinkIndex = ch.linkIndex();
        QRgb charBgColor = ch.backgroundRgba();
        if (qAlpha(charBgColor) == 0) {
            // A transparent cell (e.g. a system message) has no colour of its
            // own on screen - it shows the console's background through it -
            // so fall back to that rather than exporting alpha-0 as black.
            charBgColor = consoleBgColor.rgba();
        }
        // Do we need to start a new span?
        if (firstSpan || ch.foregroundRgba() != currentFgColor || charBgColor != currentBgColor || (ch.mFlags & TChar::TestMask) != currentFlags || charLinkIndex != currentLinkIndex) {
            appendHtmlEscaped(s, lineText.constData() + textRunStart, pos - textRunStart);
            textRunStart = pos;
            if (firstSpan) {
                firstSpan = false; // The first span - won't need to close the previous one
            } else {
                s.append(QLatin1String("</span>"));
            }
            currentFgColor = ch.foregroundRgba();
            currentBgColor = charBgColor;
            currentFlags = ch.mFlags & TChar::TestMask;
            currentLinkIndex = charLinkIndex;

            // clang-format off
            // Build text-decoration CSS including decoration colors from TLinkStore
            QString textDecorationCss;
            if (currentFlags & (TChar::Underline | TChar::StrikeOut | TChar::Overline)) {
                QString decorations;
                if (currentFlags & TChar::Underline) {
                    decorations.append(QLatin1String(" underline"));
                }
                if (currentFlags & TChar::StrikeOut) {
                    decorations.append(QLatin1String(" line-through"));
                }
                if (currentFlags & TChar::Overline) {
                    decorations.append(QLatin1String(" overline"));
                }
                textDecorationCss = qsl(" text-decoration:%1;").arg(decorations);

                // Look up decoration color from TLinkStore if available
                if (currentLinkIndex > 0 && mLinkStore.hasStyling(currentLinkIndex)) {
                    Mudlet::HyperlinkStyling styling = mLinkStore.getStyling(currentLinkIndex);
                    styling.currentState = getLinkState(currentLinkIndex);
                    Mudlet::HyperlinkStyling::StateStyle effectiveStyle = styling.getEffectiveStyle();

                    // CSS text-decoration-color applies a single color to all
                    // decoration lines, so pick the most visually prominent one
                    // (underline > strikeout > overline). The render path in
                    // drawCustomDecorations can apply each color independently.
                    QColor decorationColor;
                    bool hasDecorationColor = false;
                    if (effectiveStyle.hasUnderlineColor && (currentFlags & TChar::Underline)) {
                        decorationColor = effectiveStyle.underlineColor;
                        hasDecorationColor = true;
                    } else if (effectiveStyle.hasStrikeoutColor && (currentFlags & TChar::StrikeOut)) {
                        decorationColor = effectiveStyle.strikeoutColor;
                        hasDecorationColor = true;
                    } else if (effectiveStyle.hasOverlineColor && (currentFlags & TChar::Overline)) {
                        decorationColor = effectiveStyle.overlineColor;
                        hasDecorationColor = true;
                    }

                    if (hasDecorationColor) {
                        textDecorationCss.append(QLatin1StringView(" text-decoration-color: "));
                        appendHtmlRgb(textDecorationCss, decorationColor.rgb());
                        textDecorationCss.append(QLatin1Char(';'));
                    }
                }
            }

            // clang-format on
            s.append(QLatin1StringView("<span"));
            if (enableBlink) {
                if (currentFlags & TChar::FastBlink) {
                    s.append(QLatin1StringView(" class='blink-fast'"));
                } else if (currentFlags & TChar::Blink) {
                    s.append(QLatin1StringView(" class='blink-slow'"));
                }
            }
            const bool reverse = currentFlags.testFlag(TChar::Reverse);
            s.append(QLatin1StringView(" style=\"color: "));
            appendHtmlRgb(s, reverse ? currentBgColor : currentFgColor);
            s.append(QLatin1StringView("; background: "));
            appendHtmlRgb(s, reverse ? currentFgColor : currentBgColor);
            s.append(QLatin1Char(';'));
            if (currentFlags & TChar::Bold) {
                s.append(QLatin1StringView(" font-weight: bold;"));
            }
            if (currentFlags & TChar::Italic) {
                s.append(QLatin1StringView(" font-style: italic;"));
            }
            s.append(textDecorationCss);
            s.append(QLatin1StringView("\">"));
        }
    }
    appendHtmlEscaped(s, lineText.constData() + textRunStart, pos - textRunStart);
    if (!s.isEmpty()) {
        s.append(QLatin1String("</span>"));
        // Needed to balance the very first open <span>, but only if we have
        // included anything. the previously appearing <br /> is an XML tag, NOT
        // a (strict) HTML 4 one
    }

    s.append(QLatin1String("<br>\n"));
    // Needed to reproduce empty lines in capture, as this method is called for
    // EACH line, even the empty ones, the spans are styled as "pre" so literal
    // linefeeds would be treated as such THERE but we deliberately place the
    // line-feeds OUTSIDE so they come under the <body>s no wrap and as such
    // line-feeds can be used to break the HTML over lots of lines (which is
    // easier to hand edit and examine afterwards) without impacting the
    // formatting. To get the line feeds at the end of displayed HTML lines the
    // <br> is used.  This slightly weird way of doing things is so that some
    // on-line tools preserve the formatting when the HTML-lised selection is
    // pasted to them AND retain the ability to paste the HTML from the
    // clipboard into a plain text editor and not have everything on one line in
    // that editor!

    return s;
}

bool TBuffer::processUtf8Sequence(const std::string& bufferData, const bool isFromServer, const size_t len, size_t& pos, bool& isNonBMPCharacter)
{
    // In Utf-8 mode we have to process the data more than one byte at a
    // time because there is not necessarily a one-byte to one TChar
    // mapping, instead we use one TChar per QChar - and that has to be
    // tweaked for non-BMP characters that use TWO QChars per codepoint.
    if (bufferData.at(pos) & 0x80) {
        // MSB is set, so if this is Utf-8 then assume this is the first byte
        size_t utf8SequenceLength = 1;
        if ((bufferData.at(pos) & 0xE0) == 0xC0) {
            // 2 byte sequence - Unicode code-points: U+00000080 to U+000007FF
            utf8SequenceLength = 2;
        } else if ((bufferData.at(pos) & 0xF0) == 0xE0) {
            // 3 byte sequence - Unicode code-points: U+00000800 to U+0000FFFF
            utf8SequenceLength = 3;
        } else if ((bufferData.at(pos) & 0xF8) == 0xF0) {
            // 4 byte sequence - Unicode code-points: U+00010000 to U+001FFFFF (<= U+0010FFF LEGAL)
            utf8SequenceLength = 4;
        } else if ((bufferData.at(pos) & 0xFC) == 0xF8) {
            // 5 byte sequence - Unicode code-points: U+00200000 to U+03FFFFFF (ALL ILLEGAL)
            utf8SequenceLength = 5;
        } else if ((bufferData.at(pos) & 0xFE) == 0xFC) {
            // 6 byte sequence - Unicode code-points: U+04000000 to U+7FFFFFFF (ALL ILLEGAL)
            utf8SequenceLength = 6;
        }

        // A byte that is not a continuation byte cannot be part of this
        // sequence, so the sequence ends malformed just before it - and that
        // byte, which may be a line ending or the ESC opening a control
        // sequence, is left for the caller to handle rather than taken with it:
        const size_t available = std::min(utf8SequenceLength, len - pos);
        for (size_t i = 1; i < available; ++i) {
            if ((static_cast<quint8>(bufferData[pos + i]) & 0xC0) != 0x80) {
#if defined(DEBUG_UTF8_PROCESSING)
                qDebug().nospace() << "TBuffer::processUtf8Sequence(...) " << utf8SequenceLength << "-byte UTF-8 sequence cut short after " << i << " byte(s) by <" << Qt::hex
                                   << static_cast<int>(static_cast<quint8>(bufferData.at(pos + i))) << Qt::dec << ">, rejected!";
#endif
                mMudLine.append(QChar::ReplacementCharacter);
                pos += i - 1;
                return true;
            }
        }

        if ((pos + utf8SequenceLength) > len) {
            // Not enough bytes left in bufferData to complete the utf-8
            // sequence. Everything the decoder was allowed to look at is taken
            // - see decodableLength() for why that can stop short of the end of
            // bufferData.
            if (isFromServer) {
                // Save it to prepend onto the next packet:
#if defined(DEBUG_UTF8_PROCESSING)
                qDebug() << "TBuffer::processUtf8Sequence(...) Insufficient bytes in buffer to complete UTF-8 sequence, need:" << utf8SequenceLength
                         << " but we currently only have: " << bufferData.substr(pos, len - pos).length() << " bytes (which we will store for next call to this method)...";
#endif
                mIncompleteSequenceBytes = bufferData.substr(pos, len - pos);
                return false; // Bail out
            }

            // Locally generated text, such as from Lua feedTriggers(...), is
            // never continued by the next call, so this is the end of its
            // input and the unfinished sequence is malformed:
#if defined(DEBUG_UTF8_PROCESSING)
            qDebug().nospace() << "TBuffer::processUtf8Sequence(...) " << utf8SequenceLength << "-byte UTF-8 sequence cut short after " << len - pos
                               << " byte(s) by the end of locally generated text, rejected!";
#endif
            mMudLine.append(QChar::ReplacementCharacter);
            pos = len - 1;
            return true;
        }

        // If we have got here we have enough bytes to work with:
        bool isValid = true;
        bool isToUseReplacementMark = false;
        bool isToUseByteOrderMark = false; // When BOM seen in stream it transcodes as zero characters
        switch (utf8SequenceLength) {
        case 4:
            if (((bufferData.at(pos) & 0x07) > 0x04) || (((bufferData.at(pos) & 0x07) == 0x04) && ((bufferData.at(pos + 1) & 0x3F) > 0x0F))) {
                // For 4 byte values the bits are distributed:
                //  Byte 1    Byte 2    Byte 3    Byte 4
                // 11110ABC  10DEFGHI  10JKLMNO  10PQRSTU   A is MSB
                // U+10FFFF in binary is: 1 0000 1111 1111 1111 1111
                // So this (the maximum valid character) is:
                //      ABC    DEFGHI    JKLMNO    PQRSTU
                //      100    001111    111111    111111
                // So if the first byte bufferData.at(pos] & 0x07 is:
                //  < 0x04 then must be in range
                //  > 0x04 then must be out of range
                // == 0x04 then consider bufferData.at(pos+1] & 0x3F:
                //     <= 001111 0x0F then must be in range
                //      > 001111 0x0F then must be out of range

#if defined(DEBUG_UTF8_PROCESSING)
                qDebug() << "TBuffer::processUtf8Sequence(...) 4 byte UTF-8 sequence is valid but is beyond range of legal codepoints!";
#endif
                isValid = false;
                isToUseReplacementMark = true;
            }

            // Fall-through
            [[fallthrough]];
        case 3:
            if ((bufferData.at(pos) & 0x0F) == 0x0D && (bufferData.at(pos + 1) & 0x20) == 0x20) {
// For 3 byte values the bits are distributed:
//  Byte 1    Byte 2    Byte 3
// 1110ABCD  10DEFGHI  10JKLMNO   A is MSB
// First High surrogate 0xed 0xa0 0x80 (U+D800)
// 1101 1000 0000 0000
// ----1101  --100000  --000000
// Last Low surrogate 0xed 0xbf 0xbf (U+DFFF)
// 1101 1111 1111 1111
// ----1101  --111111  --111111
/*
    * As per Wikipedia {https://en.wikipedia.org/wiki/UTF-16#U.2BD800_to_U.2BDFFF}
    * "The Unicode standard permanently reserves these code point values for UTF-16
    * encoding of the high and low surrogates, and they will never be assigned a
    * character, so there should be no reason to encode them. The official Unicode
    * standard says that no UTF forms, including UTF-16, can encode these code
    * points.
    *
    * However UCS-2, UTF-8, and UTF-32 can encode these code points in trivial and
    * obvious ways, and large amounts of software does so even though the standard
    * states that such arrangements should be treated as encoding errors. It is
    * possible to unambiguously encode them in UTF-16 by using a code unit equal to
    * the code point, as long as no sequence of two code units can be interpreted
    * as a legal surrogate pair (that is, as long as a high surrogate is never
    * followed by a low surrogate). The majority of UTF-16 encoder and decoder
    * implementations translate between encodings as though this were the case
    * and Windows allows such sequences in filenames."
    *
    * So test for and, considering the LS Nibble of first byte:
    * * accept if LS Nibble of first byte is             less than 0xD
    * * accept if LS Nibble of first byte is greater than/equal to 0xE
    * * otherwise (if LS Nibble of first byte IS 0xD)
    *   * accept if 6 LS Bits of second byte is 0x1F of or less
    * Conversely this can be stated as:
    * * reject if LS Nibble of first byte is 0xD AND 6th MS Bit of second byte is set
    */
#if defined(DEBUG_UTF8_PROCESSING)
                qDebug() << "TBuffer::processUtf8Sequence(...) 3 byte UTF-8 sequence is a High or Low UTF-16 Surrogate and is not valid in UTF-8!";
#endif
                isValid = false;
                isToUseReplacementMark = true;
            } else if ((static_cast<quint8>(bufferData.at(pos + 2)) == 0xBF) && (static_cast<quint8>(bufferData.at(pos + 1)) == 0xBB) && (static_cast<quint8>(bufferData.at(pos)) == 0xEF)) {
                // Got caught out by this one - it is the UTF-8 BOM (or
                // Zero-Width No-Break Space) and needs to be detected specially
                // as Qt's codec ignores it and transcodes it to NO codepoints!
#if defined(DEBUG_UTF8_PROCESSING)
                qDebug() << "TBuffer::processUtf8Sequence(...) UTF-8 BOM sequence seen and handled!";
#endif
                isValid = false;
                isToUseByteOrderMark = true;
            }

            // Fall-through
            [[fallthrough]];
        case 2: {
            // Test for (and reject) overlong sequences - 5 and 6 byte ones do
            // not get here, the default case rejects them
            const auto firstByte = static_cast<quint8>(bufferData.at(pos));
            const auto secondByte = static_cast<quint8>(bufferData.at(pos + 1));
            // Overlong 2-byte: C0/C1 xx (could be encoded in 1 byte)
            const bool twoByteOverlong = (firstByte & 0xFE) == 0xC0;
            // Overlong 3-byte: E0 80-9F xx (could be encoded in 2 bytes)
            const bool threeByteOverlong = (firstByte == 0xE0) && ((secondByte & 0xE0) == 0x80);
            // Overlong 4-byte: F0 80-8F xx xx (could be encoded in 3 bytes)
            const bool fourByteOverlong = (firstByte == 0xF0) && ((secondByte & 0xF0) == 0x80);

            if (twoByteOverlong || threeByteOverlong || fourByteOverlong) {
#if defined(DEBUG_UTF8_PROCESSING)
                qDebug().nospace() << "TBuffer::processUtf8Sequence(...) Overlong " << utf8SequenceLength << "-byte sequence as UTF-8 rejected!";
#endif
                isValid = false;
                isToUseReplacementMark = true;
            }
            break;
        }

        default:
#if defined(DEBUG_UTF8_PROCESSING)
            qDebug().nospace() << "TBuffer::processUtf8Sequence(...) " << utf8SequenceLength << "-byte sequence as UTF-8 rejected!";
#endif
            isValid = false;
            isToUseReplacementMark = true;
        }

        // Will be one (BMP codepoint) or two (non-BMP codepoints) QChar(s)
        if (isValid) {
            // Every malformation (bad continuation, overlong, surrogate, past U+10FFFF, 5/6 bytes, BOM) was
            // rejected above, so gather the bits directly rather than build a QString per character:
            char32_t codePoint = static_cast<quint8>(bufferData.at(pos)) & (utf8SequenceLength == 2 ? 0x1F : (utf8SequenceLength == 3 ? 0x0F : 0x07));
            for (size_t i = 1; i < utf8SequenceLength; ++i) {
                codePoint = (codePoint << 6) | (static_cast<quint8>(bufferData.at(pos + i)) & 0x3F);
            }
            const bool nonBMP = QChar::requiresSurrogates(codePoint);
#if defined(DEBUG_UTF8_PROCESSING)
            qDebug().nospace() << "TBuffer::processUtf8Sequence(...) " << utf8SequenceLength << "-byte UTF-8 sequence accepted, it was " << (nonBMP ? 2 : 1) << " QChar(s) long [U+" << Qt::hex
                               << static_cast<quint32>(codePoint) << Qt::dec << "]";
#endif
            if (nonBMP) {
                isNonBMPCharacter = true;
                mMudLine.append(QChar(QChar::highSurrogate(codePoint)));
                mMudLine.append(QChar(QChar::lowSurrogate(codePoint)));
            } else {
                mMudLine.append(QChar(static_cast<char16_t>(codePoint)));
            }
        }

        if (!isValid) {
#if defined(DEBUG_UTF8_PROCESSING)
            QString debugMsg;
            for (size_t i = 0; i < utf8SequenceLength; ++i) {
                debugMsg.append(qsl("<%1>").arg(static_cast<quint8>(bufferData.at(pos + i)), 2, 16, QChar('0')));
            }
            qDebug().nospace() << "    Sequence bytes are: " << debugMsg;
#endif
            if (isToUseReplacementMark) {
                mMudLine.append(QChar::ReplacementCharacter);
            } else if (isToUseByteOrderMark) {
                mMudLine.append(QChar::ByteOrderMark);
            }
        }

        // As there is already a unit increment at the bottom of loop
        // add one less than the sequence length:
        pos += utf8SequenceLength - 1;
    } else {
        // Single byte character i.e. Unicode points: U+00000000 to U+0000007F
        mMudLine.append(bufferData.at(pos));
    }

    return true;
}

bool TBuffer::processGBSequence(const std::string& bufferData, const bool isFromServer, const bool isGB18030, const size_t len, size_t& pos, bool& isNonBmpCharacter)
{
    // In GBK/GB18030 mode we have to process the data more than one byte at a
    // time because there is not necessarily a one-byte to one TChar
    // mapping, instead we use one TChar per QChar - and that has to be
    // tweaked for non-BMP characters that use TWO QChars per codepoint.
    // GB2312 is the predecessor to both and - according to Wikipedia (EN) covers
    // over 99% of the characters of contemporary usage.
    // GBK is a sub-set of GB18030 so can be processed in the same method
    // Assume we are at the first byte of a single (ASCII), pair (GBK/GB18030)
    // or four byte (GB18030) sequence

#if defined(DEBUG_GB_PROCESSING)
    std::string dataIdentity;
#endif

    // The range deductions for two-byte sequences are take from:
    // https://en.wikipedia.org/wiki/GBK#Encoding
    size_t gbSequenceLength = 1;
    bool isValid = true;
    bool isToUseReplacementMark = false;
    // Only set this if we are adding more than one code-point to
    // mCurrentLineCharacters:
    isNonBmpCharacter = false;
    if (static_cast<quint8>(bufferData.at(pos)) < 0x80) {
        // Is ASCII - single byte character, straight forward for a "first" byte case
        mMudLine.append(bufferData.at(pos));
        // As there is already a unit increment at the bottom of caller's loop
        // there is no need to tweak pos in THIS case

        return true;
    } else if (static_cast<quint8>(bufferData.at(pos)) == 0x80) { // NOLINT(readability-else-after-return)
        // Invalid as first byte
        isValid = false;
        isToUseReplacementMark = true;
#if defined(DEBUG_GB_PROCESSING)
        qDebug().nospace() << "TBuffer::processGBSequence(...) 1-byte sequence as " << (isGB18030 ? "GB18030" : "GB2312/GBK") << " rejected!";
#endif

        // Proceed to handle 1 byte (as GB2312/GBK/GB18030 data) outside of checks...

    } else if (!isGB18030) {
        // Could be two byte GBK - but do we have a second byte?
        // As we are not in GB18030 mode treat it as if it is a 2 byte sequence
        gbSequenceLength = 2;
        if ((pos + gbSequenceLength - 1) < len) {
            // We have enough bytes to look at the second one - let's see which
            // range it is in:
            const auto byte1 = static_cast<quint8>(bufferData.at(pos));
            const auto byte2 = static_cast<quint8>(bufferData.at(pos + 1));

            // GBK Area 3: byte1 81-A0, byte2 40-FE (excluding 7F)
            const bool gbkArea3 = (byte1 >= 0x81) && (byte1 <= 0xA0) && (byte2 >= 0x40) && (byte2 <= 0xFE) && (byte2 != 0x7F);
            // GBK Area 1 (& GB2312): byte1 A1-A9, byte2 A1-FE
            const bool gbkArea1 = (byte1 >= 0xA1) && (byte1 <= 0xA9) && (byte2 >= 0xA1) && (byte2 <= 0xFE);
            // GBK Area 2 (& GB2312): byte1 B0-F7, byte2 A1-FE
            const bool gbkArea2 = (byte1 >= 0xB0) && (byte1 <= 0xF7) && (byte2 >= 0xA1) && (byte2 <= 0xFE);
            // GBK Area 5: byte1 A8-A9, byte2 40-A0 (excluding 7F)
            const bool gbkArea5 = (byte1 >= 0xA8) && (byte1 <= 0xA9) && (byte2 >= 0x40) && (byte2 <= 0xA0) && (byte2 != 0x7F);
            // GBK Area 4: byte1 AA-FE, byte2 40-A0 (excluding 7F)
            const bool gbkArea4 = (byte1 >= 0xAA) && (byte1 <= 0xFE) && (byte2 >= 0x40) && (byte2 <= 0xA0) && (byte2 != 0x7F);
            // User Defined (PU) Area 1: byte1 AA-AF, byte2 A1-FE
            const bool userArea1 = (byte1 >= 0xAA) && (byte1 <= 0xAF) && (byte2 >= 0xA1) && (byte2 <= 0xFE);
            // User Defined (PU) Area 2: byte1 F8-FE, byte2 A1-FE
            const bool userArea2 = (byte1 >= 0xF8) && (byte1 <= 0xFE) && (byte2 >= 0xA1) && (byte2 <= 0xFE);
            // User Defined (PU) Area 3: byte1 A1-A7, byte2 40-A0 (excluding 7F)
            const bool userArea3 = (byte1 >= 0xA1) && (byte1 <= 0xA7) && (byte2 >= 0x40) && (byte2 <= 0xA0) && (byte2 != 0x7F);
            // Looks like first pair of 4-byte GB18030 non-BMP sequence: byte1 90-E3, byte2 30-39
            const bool looksLikeGB18030NonBMP = (byte1 >= 0x90) && (byte1 <= 0xE3) && (byte2 >= 0x30) && (byte2 <= 0x39);
            // Looks like first pair of 4-byte GB18030 Private Use sequence: byte1 FD-FE, byte2 30-39
            const bool looksLikeGB18030PrivateUse = (byte1 >= 0xFD) && (byte1 <= 0xFE) && (byte2 >= 0x30) && (byte2 <= 0x39);

            if (gbkArea3) {
                // GBK Area 3 sequence
#if defined(DEBUG_GB_PROCESSING)
                dataIdentity = "GBK Area 3";
#endif
            } else if (gbkArea1) {
                // GBK Area 1 (& GB2312) sequence
#if defined(DEBUG_GB_PROCESSING)
                dataIdentity = "GBK Area 1 (or GB2312)";
#endif
            } else if (gbkArea2) {
                // GBK Area 2 (& GB2312) sequence
#if defined(DEBUG_GB_PROCESSING)
                dataIdentity = "GBK Area 2 (or GB2312)";
#endif
            } else if (gbkArea5) {
                // GBK/5 sequence
#if defined(DEBUG_GB_PROCESSING)
                dataIdentity = "GBK Area 5";
#endif
            } else if (gbkArea4) {
                // GBK/4 sequence
#if defined(DEBUG_GB_PROCESSING)
                dataIdentity = "GBK Area 4";
#endif
            } else if (userArea1) {
                // User Defined 1 sequence - possibly invalid for us but if the
                // MUD supplies their own font it could be used:
#if defined(DEBUG_GB_PROCESSING)
                dataIdentity = "User Defined (PU) Area 1";
#endif
            } else if (userArea2) {
                // User Defined 2 sequence - possibly invalid for us but if the
                // MUD supplies their own font it could be used:
#if defined(DEBUG_GB_PROCESSING)
                dataIdentity = "User Defined (PU) Area 2";
#endif
            } else if (userArea3) {
                // User Defined 3 sequence - possibly invalid for us but if the
                // MUD supplies their own font it could be used:
#if defined(DEBUG_GB_PROCESSING)
                dataIdentity = "User Defined (PU) Area 3";
#endif
            } else if (looksLikeGB18030NonBMP) {
                // First two bytes of a 4-byte GB18030 sequence - for a non-BMP mapped Unicode
                // codepoint if byte 3 is within 0x81-0xFE and byte 4 is within 0x30-0x39
                isValid = false;
                isToUseReplacementMark = true;
#if defined(DEBUG_GB_PROCESSING)
                qDebug().nospace() << "TBuffer::processGBSequence(...) 2-byte sequence as "
                                      "GB2312/GBK rejected because it is seems to be the "
                                      "first pair of a 4-byte GB18030 non-BMP Unicode sequence!";
#endif
            } else if (looksLikeGB18030PrivateUse) {
                // First two bytes of a 4-byte GB18030 sequence - for a non-BMP mapped Unicode
                // codepoint if byte 3 is within 0x81-0xFE and byte 4 is within 0x30-0x39
                isValid = false;
                isToUseReplacementMark = true;
#if defined(DEBUG_GB_PROCESSING)
                qDebug().nospace() << "TBuffer::processGBSequence(...) 2-byte sequence as "
                                      "GB2312/GBK rejected because it is seems to be the "
                                      "first pair of a 4-byte GB18030 Private Use sequence!";
#endif
            } else {
                // Outside expected ranges
                isValid = false;
                isToUseReplacementMark = true;
#if defined(DEBUG_GB_PROCESSING)
                qDebug().nospace() << "TBuffer::processGBSequence(...) 2-byte sequence as "
                                      "GB2312/GBK rejected!";
#endif
            }

            // Proceed to handle 2 bytes (of GB2312/GBK data) outside of checks...

        } else {
            // Not enough bytes to process yet - so store what we have and return
            if (isFromServer) {
#if defined(DEBUG_GB_PROCESSING)
                qDebug().nospace() << "TBuffer::processGBSequence(...) Insufficient bytes in buffer to "
                                      "complete GB2312/GBK sequence, need at least: "
                                   << gbSequenceLength << " but we currently only have: " << bufferData.substr(pos, len - pos).length()
                                   << " bytes (which we will store for next call to this method)...";
#endif
                mIncompleteSequenceBytes = bufferData.substr(pos, len - pos);
            }
            return false; // Bail out
        }

    } else {
        // isGB18030 is true!
        // Could be two bytes or four bytes - but do we have at least a second
        // byte? Treat it as if it is a 2 byte sequence until we know we have a
        // four byte one - from examining the second byte and it is in range
        // 0x30 to 0x39 inclusive:

        gbSequenceLength = 2;
        if ((pos + gbSequenceLength - 1) < len) {
            // We have enough bytes to look at the second one - let's see which
            // range it is in:
            const auto byte1 = static_cast<quint8>(bufferData.at(pos));
            const auto byte2 = static_cast<quint8>(bufferData.at(pos + 1));

            // Check if this is a 4-byte sequence: byte1 81-FE, byte2 30-39
            const bool fourByteSequence = (byte1 >= 0x81) && (byte1 <= 0xFE) && (byte2 >= 0x30) && (byte2 <= 0x39);

            if (fourByteSequence) {
                // This IS a 4-byte sequence
                gbSequenceLength = 4;

                // A third byte that cannot belong to the sequence ends it now, as below, rather than
                // being held with it for a fourth byte that cannot help
                if ((pos + 2) < len) {
                    const auto thirdByte = static_cast<quint8>(bufferData.at(pos + 2));
                    if (thirdByte < 0x81 || thirdByte == 0xFF) {
                        mMudLine.append(QChar::ReplacementCharacter);
                        return true;
                    }
                }

                if ((pos + gbSequenceLength - 1) >= len) {
                    // Not enough bytes to process yet - so store what we have and return
                    if (isFromServer) {
#if defined(DEBUG_GB_PROCESSING)
                        qDebug().nospace() << "TBuffer::processGBSequence(...) Insufficient bytes in buffer to "
                                              "complete GB18030 sequence, need at least: "
                                           << gbSequenceLength << " but we currently only have: " << bufferData.substr(pos, len - pos).length()
                                           << " bytes (which we will store for next call to this method)...";
#endif
                        mIncompleteSequenceBytes = bufferData.substr(pos, len - pos);
                    }

                    return false; // Bail out
                }

                // Continue with four-byte sequence validation processing as we
                // have all four bytes to work with:
                const auto byte3 = static_cast<quint8>(bufferData.at(pos + 2));
                const auto byte4 = static_cast<quint8>(bufferData.at(pos + 3));

                // Valid 4-byte: byte1 in (81-84 or 90-E3), byte2 30-39 (already checked),
                // byte3 81-FE, byte4 30-39
                const bool byte1InValidRange = (byte1 <= 0x84) || ((byte1 >= 0x90) && (byte1 <= 0xE3));
                const bool byte3Valid = (byte3 >= 0x81) && (byte3 <= 0xFE);
                const bool byte4Valid = (byte4 >= 0x30) && (byte4 <= 0x39);

                if (byte1InValidRange && byte3Valid && byte4Valid) {
                    // Okay we should have a valid four byte sequence now
#if defined(DEBUG_GB_PROCESSING)
                    dataIdentity = "Non-BMP mapped Unicode";
#endif
                } else {
                    // if first byte was < 0x90 then it would have been a BMP
                    // unicode codepoint but it is academic as it is not
                    // currently defined as a valid codepoint value and will be
                    // substituted with the replacement character anyway:
                    isValid = false;
                    isToUseReplacementMark = true;

#if defined(DEBUG_GB_PROCESSING)
                    qDebug().nospace() << "TBuffer::processGBSequence(...) 4-byte sequence as "
                                          "GB18030 rejected!";
#endif
                }

                // Proceed to handle 4 bytes (as GB18030 data) outside of checks...

            } else {
                // Looks as though it is a two-byte sequence after all - so
                // validate it as that:

                // GBK Area 3: byte1 81-A0, byte2 40-FE (excluding 7F)
                const bool isGBKArea3 = (byte1 >= 0x81) && (byte1 <= 0xA0) && (byte2 >= 0x40) && (byte2 <= 0xFE) && (byte2 != 0x7F);
                // GBK Area 1 (& GB2312): byte1 A1-A9, byte2 A1-FE
                const bool isGBKArea1 = (byte1 >= 0xA1) && (byte1 <= 0xA9) && (byte2 >= 0xA1) && (byte2 <= 0xFE);
                // GBK Area 2 (& GB2312): byte1 B0-F7, byte2 A1-FE
                const bool isGBKArea2 = (byte1 >= 0xB0) && (byte1 <= 0xF7) && (byte2 >= 0xA1) && (byte2 <= 0xFE);
                // GBK Area 5: byte1 A8-A9, byte2 40-A0 (excluding 7F)
                const bool isGBKArea5 = (byte1 >= 0xA8) && (byte1 <= 0xA9) && (byte2 >= 0x40) && (byte2 <= 0xA0) && (byte2 != 0x7F);
                // GBK Area 4: byte1 AA-FE, byte2 40-A0 (excluding 7F)
                const bool isGBKArea4 = (byte1 >= 0xAA) && (byte1 <= 0xFE) && (byte2 >= 0x40) && (byte2 <= 0xA0) && (byte2 != 0x7F);
                // User Defined (PU) Area 1: byte1 AA-AF, byte2 A1-FE
                const bool isUserArea1 = (byte1 >= 0xAA) && (byte1 <= 0xAF) && (byte2 >= 0xA1) && (byte2 <= 0xFE);
                // User Defined (PU) Area 2: byte1 F8-FE, byte2 A1-FE
                const bool isUserArea2 = (byte1 >= 0xF8) && (byte1 <= 0xFE) && (byte2 >= 0xA1) && (byte2 <= 0xFE);
                // User Defined (PU) Area 3: byte1 A1-A7, byte2 40-A0 (excluding 7F)
                const bool isUserArea3 = (byte1 >= 0xA1) && (byte1 <= 0xA7) && (byte2 >= 0x40) && (byte2 <= 0xA0) && (byte2 != 0x7F);

                if (isGBKArea3) {
                    // GBK/3 sequence
#if defined(DEBUG_GB_PROCESSING)
                    dataIdentity = "GBK Area 3";
#endif
                } else if (isGBKArea1) {
                    // GBK/1 (& GB2312) sequence
#if defined(DEBUG_GB_PROCESSING)
                    dataIdentity = "GBK Area 1";
#endif
                } else if (isGBKArea2) {
                    // GBK/2 (& GB2312) sequence
#if defined(DEBUG_GB_PROCESSING)
                    dataIdentity = "GBK Area 2";
#endif
                } else if (isGBKArea5) {
                    // GBK/5 sequence
#if defined(DEBUG_GB_PROCESSING)
                    dataIdentity = "GBK Area 5";
#endif
                } else if (isGBKArea4) {
                    // GBK/4 sequence
#if defined(DEBUG_GB_PROCESSING)
                    dataIdentity = "GBK Area 4";
#endif
                } else if (isUserArea1) {
                    // User Defined 1 sequence - possibly invalid for us but if the
                    // MUD supplies their own font it could be used:
#if defined(DEBUG_GB_PROCESSING)
                    dataIdentity = "User Defined (PU) Area 1";
#endif
                } else if (isUserArea2) {
                    // User Defined 2 sequence - possibly invalid for us but if the
                    // MUD supplies their own font it could be used:
#if defined(DEBUG_GB_PROCESSING)
                    dataIdentity = "User Defined (PU) Area 2";
#endif
                } else if (isUserArea3) {
                    // User Defined 3 sequence - possibly invalid for us but if the
                    // MUD supplies their own font it could be used:
#if defined(DEBUG_GB_PROCESSING)
                    dataIdentity = "User Defined (PU) Area 3";
#endif
                } else {
                    // Outside expected range
                    isValid = false;
                    isToUseReplacementMark = true;
#if defined(DEBUG_GB_PROCESSING)
                    qDebug().nospace() << "TBuffer::processGBSequence(...) 2-byte sequence as GB18030 rejected!";
#endif
                }

            } // End of IF is a four-byte ELSE is a two-byte sequence...

            // Proceed to handle 2 bytes (of GB18030 data) outside of checks...

        } else {
            // Not enough bytes to process yet could be we need two OR four but
            // we only have one - so store what we have and return
            if (isFromServer) {
#if defined(DEBUG_GB_PROCESSING)
                qDebug().nospace() << "TBuffer::processGBSequence(...) Insufficient bytes in buffer to complete GB18030 sequence, need at least:" << gbSequenceLength
                                   << " but we currently only have: " << bufferData.substr(pos, len - pos).length() << " bytes (which we will store for next call to this method)...";
#endif
                mIncompleteSequenceBytes = bufferData.substr(pos, len - pos);
            }
            return false; // Bail out
        }
    }

    // At this point we know how many bytes to consume, and whether they are in
    // the right ranges of individual values to be valid

    if (isValid) {
        // Try and convert two or four byte sequence to Unicode using Qts own
        // decoder - and check number of codepoints returned

        QStringView codePoint;
        if (decodeMultibyteSequence(QByteArrayView(bufferData.data() + pos, gbSequenceLength), codePoint)) {
            switch (codePoint.size()) {
            default:
                Q_UNREACHABLE(); // This can't happen, unless we got pos or gbSequenceLength wrong
                qWarning().nospace() << "TBuffer::processGBSequence(...) " << gbSequenceLength << "-byte " << (isGB18030 ? "GB18030" : "GB2312/GBK") << " sequence accepted, and it encoded to "
                                     << codePoint.size() << " QChars which does not make sense!!!";
                isValid = false;
                isToUseReplacementMark = true;
                break;
            case 2:
                isNonBmpCharacter = true;
                // Fall-through
                [[fallthrough]];
            case 1:
#if defined(DEBUG_GB_PROCESSING)
                qDebug().nospace() << "TBuffer::processGBSequence(...) " << gbSequenceLength << "-byte " << (isGB18030 ? "GB18030" : "GB2312/GBK") << " sequence accepted, it is " << codePoint.size()
                                   << " QChar(s) long [" << codePoint << "] and is in the " << dataIdentity.c_str() << " range";
#endif
                mMudLine.append(codePoint);
                break;
            case 0:
                qWarning().nospace() << "TBuffer::processGBSequence(...) " << gbSequenceLength << "-byte " << (isGB18030 ? "GB18030" : "GB2312/GBK")
                                     << " sequence accepted, but it did not encode to ANY QChar(s)!!!";
                isValid = false;
                isToUseReplacementMark = true;
            }
        } else {
            // Unable to decode it - no Qt decoder...!
            isValid = false;
            isToUseReplacementMark = true;
        }
    }

    if (!isValid) {
#if defined(DEBUG_GB_PROCESSING)
        QString debugMsg;
        for (size_t i = 0; i < gbSequenceLength; ++i) {
            debugMsg.append(qsl("<%1>").arg(static_cast<quint8>(bufferData.at(pos + i)), 2, 16, QChar('0')));
        }
        qDebug().nospace() << "    Sequence bytes are: " << debugMsg;
#endif
        if (isToUseReplacementMark) {
            mMudLine.append(QChar::ReplacementCharacter);
        }
        // A byte that cannot belong to the sequence is the game's own - its line ending, a colour code's
        // ESC - so only the lead byte is lost and that byte is decoded on its own, as browsers do
        const auto byteAt = [&bufferData, pos](const size_t offset) {
            return static_cast<quint8>(bufferData.at(pos + offset));
        };
        if ((gbSequenceLength == 2 && byteAt(1) < 0x80) || (gbSequenceLength == 4 && (byteAt(2) < 0x81 || byteAt(2) == 0xFF || byteAt(3) < 0x30 || byteAt(3) > 0x39))) {
            gbSequenceLength = 1;
        }
    }

    // As there is already a unit increment at the bottom of loop
    // add one less than the sequence length:
    pos += gbSequenceLength - 1;

    return true;
}

bool TBuffer::processBig5Sequence(const std::string& bufferData, const bool isFromServer, const size_t len, size_t& pos, bool& isNonBmpCharacter)
{
#if defined(DEBUG_BIG5_PROCESSING)
    std::string dataIdentity;
#endif

    // The encoding standard are taken from https://en.wikipedia.org/wiki/Big5
    size_t big5SequenceLength = 1;
    bool isValid = true;
    bool isToUseReplacementMark = false;
    // Only set this if we are adding more than one code-point to
    // mCurrentLineCharacters:
    isNonBmpCharacter = false;
    if (static_cast<quint8>(bufferData.at(pos)) < 0x80) {
        // Is ASCII - single byte character, straight forward for a "first" byte case
        mMudLine.append(bufferData.at(pos));
        // As there is already a unit increment at the bottom of caller's loop
        // there is no need to tweak pos in THIS case

        return true;
    } else if (static_cast<quint8>(bufferData.at(pos)) == 0x80 || static_cast<quint8>(bufferData.at(pos)) > 0xFE) { // NOLINT(readability-else-after-return)
        // Invalid as first byte
        isValid = false;
        isToUseReplacementMark = true;
#if defined(DEBUG_BIG5_PROCESSING)
        qDebug().nospace() << "TBuffer::processBig5Sequence(...) 1-byte sequence as Big5 rejected!";
#endif
    } else {
        // We have two bytes
        big5SequenceLength = 2;
        if ((pos + big5SequenceLength - 1) >= len) {
            // Not enough bytes to process yet - so store what we have and return
            if (isFromServer) {
#if defined(DEBUG_BIG5_PROCESSING)
                qDebug().nospace() << "TBuffer::processBig5Sequence(...) Insufficient bytes in buffer to "
                                      "complete Big5 sequence, need at least: "
                                   << big5SequenceLength << " but we currently only have: " << bufferData.substr(pos, len - pos).length()
                                   << " bytes (which we will store for next call to this method)...";
#endif
                mIncompleteSequenceBytes = bufferData.substr(pos, len - pos);
            }
            return false; // Bail out
        } else {          // NOLINT(readability-else-after-return)
            // check if second byte range is valid
            auto val2 = static_cast<quint8>(bufferData.at(pos + 1));
            if (val2 < 0x40 || (val2 > 0x7E && val2 < 0xA1) || val2 > 0xFE) {
                // second byte range is invalid
                isValid = false;
                isToUseReplacementMark = true;
            }
        }
    }

    // At this point we know how many bytes to consume, and whether they are in
    // the right ranges of individual values to be valid

    if (isValid) {
        // Try and convert two byte sequence to Unicode using Qts own
        // decoder - and check number of codepoints returned

        QStringView codePoint;
        if (decodeMultibyteSequence(QByteArrayView(bufferData.data() + pos, big5SequenceLength), codePoint)) {
            switch (codePoint.size()) {
            default:
                Q_UNREACHABLE(); // This can't happen, unless we got pos or big5SequenceLength wrong
                qWarning().nospace() << "TBuffer::processBig5Sequence(...) " << big5SequenceLength << "-byte Big5 sequence accepted, and it encoded to " << codePoint.size()
                                     << " QChars which does not make sense!!!";
                isValid = false;
                isToUseReplacementMark = true;
                break;
            case 2:
                // Fall-through
                [[fallthrough]];
            case 1:
                // If Qt's decoder found bad characters, update status flags to reflect that.
                if (codePoint.contains(QChar::ReplacementCharacter)) {
                    isValid = false;
                    isToUseReplacementMark = true;
                    break;
                }
#if defined(DEBUG_BIG5_PROCESSING)
                qDebug().nospace() << "TBuffer::processBig5Sequence(...) " << big5SequenceLength << "-byte Big5 sequence accepted, it is " << codePoint.size() << " QChar(s) long [" << codePoint
                                   << "] and is in the " << dataIdentity.c_str() << " range";
#endif
                isNonBmpCharacter = codePoint.size() == 2;
                mMudLine.append(codePoint);
                break;
            case 0:
                qWarning().nospace() << "TBuffer::processBig5Sequence(...) " << big5SequenceLength << "-byte Big5" << "sequence accepted, but it did not encode to ANY QChar(s)!!!";
                isValid = false;
                isToUseReplacementMark = true;
            }
        } else {
            // Unable to decode it - no Qt decoder...!
#if defined(DEBUG_BIG5_PROCESSING)
            qDebug().nospace() << "No Qt decoder found...";
#endif
            isValid = false;
            isToUseReplacementMark = true;
        }
    }

    if (!isValid) {
#if defined(DEBUG_BIG5_PROCESSING)
        QString debugMsg;
        for (size_t i = 0; i < big5SequenceLength; ++i) {
            debugMsg.append(qsl("<%1>").arg(static_cast<quint8>(bufferData.at(pos + i)), 2, 16, QChar('0')));
        }
        qDebug().nospace() << "    Invalid.  Sequence bytes are: " << debugMsg;
#endif
        if (isToUseReplacementMark) {
            mMudLine.append(QChar::ReplacementCharacter);
        }
        // A byte that cannot belong to the sequence is the game's own - its line ending, a colour code's
        // ESC - so only the lead byte is lost and that byte is decoded on its own, as browsers do
        if (big5SequenceLength == 2 && static_cast<quint8>(bufferData.at(pos + 1)) < 0x80) {
            big5SequenceLength = 1;
        }
    }

    // As there is already a unit increment at the bottom of loop
    // add one less than the sequence length:
    pos += big5SequenceLength - 1;

    return true;
}

bool TBuffer::processEUC_KRSequence(const std::string& bufferData, const bool isFromServer, const size_t len, size_t& pos, bool& isNonBmpCharacter)
{
#if defined(DEBUG_EUC_KR_PROCESSING)
    std::string dataIdentity;
#endif

    // The encoding standard are taken from https://en.wikipedia.org/wiki/Extended_Unix_Code
    size_t eucSequenceLength = 1;
    bool isValid = true;
    bool isToUseReplacementMark = false;
    // Only set this if we are adding more than one code-point to
    // mCurrentLineCharacters:
    isNonBmpCharacter = false;
    if (static_cast<quint8>(bufferData.at(pos)) < 0x7F) {
        // Is ASCII - single byte character, straight forward for a "first" byte case
        mMudLine.append(bufferData.at(pos));
        // As there is already a unit increment at the bottom of caller's loop
        // there is no need to tweak pos in THIS case

        return true;
    } else if (static_cast<quint8>(bufferData.at(pos)) < 0xA1 || static_cast<quint8>(bufferData.at(pos)) == 0xFF) { // NOLINT(readability-else-after-return)
        // Invalid as first byte
        isValid = false;
        isToUseReplacementMark = true;
#if defined(DEBUG_EUC_KR_PROCESSING)
        qDebug().nospace() << "TBuffer::processEUC_KRSequence(...) 1-byte sequence as EUC-KR rejected!";
#endif
    } else {
        // We have two bytes
        eucSequenceLength = 2;
        if ((pos + eucSequenceLength - 1) >= len) {
            // Not enough bytes to process yet - so store what we have and return
            if (isFromServer) {
#if defined(DEBUG_EUC_KR_PROCESSING)
                qDebug().nospace() << "TBuffer::processEUC_KRSequence(...) Insufficient bytes in buffer to "
                                      "complete EUC-KR sequence, need at least: "
                                   << eucSequenceLength << " but we currently only have: " << bufferData.substr(pos, len - pos).length()
                                   << " bytes (which we will store for next call to this method)...";
#endif
                mIncompleteSequenceBytes = bufferData.substr(pos, len - pos);
            }
            return false; // Bail out
        } else {          // NOLINT(readability-else-after-return)
            // check if second byte range is valid
            auto val2 = static_cast<quint8>(bufferData.at(pos + 1));
            if (val2 < 0xA1 || val2 == 0xFF) {
                // second byte range is invalid
                isValid = false;
                isToUseReplacementMark = true;
            }
        }
    }

    // At this point we know how many bytes to consume, and whether they are in
    // the right ranges of individual values to be valid

    if (isValid) {
        // Try and convert two byte sequence to Unicode using Qts own
        // decoder - and check number of codepoints returned

        QStringView codePoint;
        if (decodeMultibyteSequence(QByteArrayView(bufferData.data() + pos, eucSequenceLength), codePoint)) {
            switch (codePoint.size()) {
            default:
                Q_UNREACHABLE(); // This can't happen, unless we got pos or eucSequenceLength wrong
                qWarning().nospace() << "TBuffer::processEUC_KRSequence(...) " << eucSequenceLength << "-byte EUC-KR sequence accepted, and it encoded to " << codePoint.size()
                                     << " QChars which does not make sense!!!";
                isValid = false;
                isToUseReplacementMark = true;
                break;
            case 2:
                // Fall-through
                [[fallthrough]];
            case 1:
                // If Qt's decoder found bad characters, update status flags to reflect that.
                if (codePoint.contains(QChar::ReplacementCharacter)) {
                    isValid = false;
                    isToUseReplacementMark = true;
                    break;
                }
#if defined(DEBUG_EUC_KR_PROCESSING)
                qDebug().nospace() << "TBuffer::processEUC_KRSequence(...) " << eucSequenceLength << "-byte EUC-KR sequence accepted, it is " << codePoint.size() << " QChar(s) long [" << codePoint
                                   << "] and is in the " << dataIdentity.c_str() << " range";
#endif
                isNonBmpCharacter = codePoint.size() == 2;
                mMudLine.append(codePoint);
                break;
            case 0:
                qWarning().nospace() << "TBuffer::processEUC_KRSequence(...) " << eucSequenceLength << "-byte EUC-KR" << "sequence accepted, but it did not encode to ANY QChar(s)!!!";
                isValid = false;
                isToUseReplacementMark = true;
            }
        } else {
            // Unable to decode it - no Qt decoder...!
#if defined(DEBUG_EUC_KR_PROCESSING)
            qDebug().nospace() << "No Qt decoder found...";
#endif
            isValid = false;
            isToUseReplacementMark = true;
        }
    }

    if (!isValid) {
#if defined(DEBUG_EUC_KR_PROCESSING)
        QString debugMsg;
        for (size_t i = 0; i < eucSequenceLength; ++i) {
            debugMsg.append(qsl("<%1>").arg(static_cast<quint8>(bufferData.at(pos + i)), 2, 16, QChar('0')));
        }
        qDebug().nospace() << "    Invalid.  Sequence bytes are: " << debugMsg;
#endif
        if (isToUseReplacementMark) {
            mMudLine.append(QChar::ReplacementCharacter);
        }
        // A byte that cannot belong to the sequence is the game's own - its line ending, a colour code's
        // ESC - so only the lead byte is lost and that byte is decoded on its own, as browsers do
        if (eucSequenceLength == 2 && static_cast<quint8>(bufferData.at(pos + 1)) < 0x80) {
            eucSequenceLength = 1;
        }
    }

    // As there is already a unit increment at the bottom of loop
    // add one less than the sequence length:
    pos += eucSequenceLength - 1;

    return true;
}

bool TBuffer::processDoubleByteSequence(const std::string& data, const bool isFromServer, const size_t length, size_t& position, bool& isNonBmpCharacter)
{
    switch (mDecoder) {
    case Decoder::Gbk:
        return processGBSequence(data, isFromServer, false, length, position, isNonBmpCharacter);
    case Decoder::Gb18030:
        return processGBSequence(data, isFromServer, true, length, position, isNonBmpCharacter);
    case Decoder::EucKr:
        return processEUC_KRSequence(data, isFromServer, length, position, isNonBmpCharacter);
    case Decoder::Big5:
        return processBig5Sequence(data, isFromServer, length, position, isNonBmpCharacter);
    case Decoder::ShiftJis:
    case Decoder::EucJp:
        return processJapaneseSequence(data, isFromServer, length, position, isNonBmpCharacter);
    default:
        Q_UNREACHABLE_RETURN(true);
    }
}

// The widest ranges the double-byte decoders accept, which decide the validity
// of the pair. Only full-width characters are split: not GB18030's four-byte
// sequences, EUC-JP's three-byte ones, nor half-width katakana.
bool TBuffer::doubleByteLead(const Decoder decoder, const quint8 byte)
{
    switch (decoder) {
    case Decoder::Gbk:
    case Decoder::Gb18030:
    case Decoder::Big5:
        return byte >= 0x81 && byte <= 0xFE;
    case Decoder::ShiftJis:
        return (byte >= 0x81 && byte <= 0x9F) || (byte >= 0xE0 && byte <= 0xFC);
    case Decoder::EucKr:
    case Decoder::EucJp:
        return byte >= 0xA1 && byte <= 0xFE;
    default:
        return false;
    }
}

bool TBuffer::doubleByteTrail(const Decoder decoder, const quint8 byte)
{
    switch (decoder) {
    case Decoder::Gbk:
    case Decoder::Gb18030:
        return byte >= 0x40 && byte <= 0xFE && byte != 0x7F;
    case Decoder::Big5:
        return (byte >= 0x40 && byte <= 0x7E) || (byte >= 0xA1 && byte <= 0xFE);
    case Decoder::ShiftJis:
        return byte >= 0x40 && byte <= 0xFC && byte != 0x7F;
    case Decoder::EucKr:
    case Decoder::EucJp:
        return byte >= 0xA1 && byte <= 0xFE;
    default:
        return false;
    }
}

bool TBuffer::processJapaneseSequence(const std::string& data, const bool isFromServer, const size_t length, size_t& position, bool& isNonBmpCharacter)
{
    isNonBmpCharacter = false;
    const auto lead = static_cast<quint8>(data[position]);
    // Printable ASCII is itself in both encodings; C0 and DEL go through the codec, which may remap them:
    if (lead >= 0x20 && lead < 0x7F) {
        mMudLine.append(QChar::fromLatin1(lead));
        return true;
    }
    size_t count = 1;
    if (mDecoder == Decoder::ShiftJis) {
        if (doubleByteLead(Decoder::ShiftJis, lead)) {
            count = 2;
        }
    } else if (lead == 0x8F) {
        count = 3;
    } else if (lead == 0x8E || doubleByteLead(Decoder::EucJp, lead)) {
        count = 2;
    }
    for (size_t offset = 1; offset < count; ++offset) {
        if (position + offset >= length) {
            if (isFromServer) {
                mIncompleteSequenceBytes = data.substr(position, length - position);
                return false;
            }
            mMudLine.append(QChar::ReplacementCharacter);
            position = length - 1;
            return true;
        }
        const auto trail = static_cast<quint8>(data[position + offset]);
        // EUC-JP's half-width katakana follow 0x8E:
        const bool valid = (mDecoder == Decoder::EucJp && lead == 0x8E) ? (trail >= 0xA1 && trail <= 0xDF) : doubleByteTrail(mDecoder, trail);
        if (!valid) {
            // The byte that broke the sequence starts the next one:
            mMudLine.append(QChar::ReplacementCharacter);
            position += offset - 1;
            return true;
        }
    }
    QStringView decoded;
    decodeMultibyteSequence(QByteArrayView(data.data() + position, count), decoded);
    if (decoded.isEmpty() || decoded.contains(QChar::ReplacementCharacter)) {
        mMudLine.append(QChar::ReplacementCharacter);
    } else {
        mMudLine.append(decoded);
        isNonBmpCharacter = decoded.size() == 2;
    }
    position += count - 1;
    return true;
}

// The OSC 8 hyperlink or MXP link the game is sending, and MXP colors, style every character decoded while they last:
void TBuffer::styleForCurrentLink(TChar& c)
{
    if (mHyperlinkActive) {
        c.mLinkIndex = mCurrentHyperlinkLinkId;

        if (mPrintDrawingLinkId != mCurrentHyperlinkLinkId) {
            mPrintDrawingLinkId = mCurrentHyperlinkLinkId;
            mPrintDrawing = printDrawing(mCurrentHyperlinkLinkId);
        }
        // Only the base and :any-link styles go on now: triggers, wrapping and held-text joins add, drop and move a
        // line's characters, so saveLinkLooks() draws the state once the line is committed
        applyDrawing(c, mPrintDrawing);
    }

    // The worker's buffer only parses while MXP has no link or colour open, see speculationEligible()
    if (Q_UNLIKELY(mpParseConfig)) {
        return;
    }

    if (mpHost->mMxpClient.isInLinkMode()) {
        // Whichever link opened inside the other is the one the text belongs to
        if (!mHyperlinkActive || mHyperlinkEnclosingMxpLinkId != mpHost->mMxpClient.linkId()) {
            c.mLinkIndex = mpHost->mMxpClient.linkId();
        }
        c.setAttributes(TChar::Underline, true);
    }

    if (mpHost->mMxpClient.hasFgColor()) {
        c.setForeground(mpHost->mMxpClient.getFgColor());
    }

    if (mpHost->mMxpClient.hasBgColor()) {
        c.setBackground(mpHost->mMxpClient.getBgColor());
    }
}

void TBuffer::flushPendingLead()
{
    // What came after the lead byte was not its trail byte:
    mPendingLead = 0;
    appendReplacementCharacter(mPendingLeadFormat);
}

void TBuffer::appendMxpText(const QString& text)
{
    if (text.isEmpty()) {
        return;
    }
    TChar::AttributeFlags attributeFlags = computeCurrentAttributeFlags();
    attributeFlags &= ~(TChar::FastBlink | TChar::Concealed | TChar::AltFontMask);
    appendLinkedText(text, TChar((!mIsDefaultColor && mBold) ? mForeGroundColorLight : mForeGroundColor, mBackGroundColor, attributeFlags));
}

void TBuffer::appendReplacementCharacter(TChar c)
{
    appendLinkedText(QString(QChar::ReplacementCharacter), c);
}

// Text added whole rather than decoded a character at a time, as part of any link open around it
void TBuffer::appendLinkedText(const QString& text, TChar c)
{
    styleForCurrentLink(c);
    if (mHyperlinkActive && mCurrentHyperlinkText.isEmpty()) {
        mCurrentHyperlinkStartColumn = static_cast<int>(mMudBuffer.size());
    }
    mMudLine.append(text);
    mMudBuffer.append(static_cast<TLineFormat::size_type>(text.size()), c);
    if (mHyperlinkActive) {
        mCurrentHyperlinkText += text;
    }
}

TBuffer::Decoder TBuffer::decoderFor(const QByteArray& encoding)
{
    if (encoding == "UTF-8") {
        return Decoder::Utf8;
    }
    if (encoding == "ISO 8859-1") {
        return Decoder::Latin1;
    }
    if (encoding == "GBK") {
        return Decoder::Gbk;
    }
    if (encoding == "GB18030") {
        return Decoder::Gb18030;
    }
    if (encoding == "EUC-KR") {
        return Decoder::EucKr;
    }
    if (encoding == "BIG5" || encoding == "BIG5-HKSCS") {
        return Decoder::Big5;
    }
    if (encoding == "SHIFT_JIS") {
        return Decoder::ShiftJis;
    }
    if (encoding == "EUC-JP") {
        return Decoder::EucJp;
    }
    return Decoder::Ascii;
}

QStringDecoder TBuffer::multibyteDecoderFor(const Decoder decoder, const QByteArray& encoding)
{
    switch (decoder) {
    case Decoder::Gbk:
    case Decoder::Gb18030:
    case Decoder::EucKr:
    case Decoder::Big5:
    case Decoder::ShiftJis:
    case Decoder::EucJp:
        return QStringDecoder(encoding.constData());
    default:
        return {};
    }
}

// Falls back to a Qt5Compat codec for Qt builds without ICU
bool TBuffer::decodeMultibyteSequence(QByteArrayView bytes, QStringView& decoded)
{
    if (mMultibyteDecoder.isValid()) {
        mMultibyteDecoder.resetState();
        // Spares a QString allocation per character; callers pass at most four bytes
        if (Q_LIKELY(mMultibyteDecoder.requiredSpace(bytes.size()) <= static_cast<qsizetype>(mMultibyteDecoded.size()))) {
            const QChar* end = mMultibyteDecoder.appendToBuffer(mMultibyteDecoded.data(), bytes);
            decoded = QStringView(mMultibyteDecoded.data(), end);
        } else {
            mMultibyteDecodedString = mMultibyteDecoder.decode(bytes);
            decoded = mMultibyteDecodedString;
        }
        return true;
    }
    if (!mLegacyMultibyteCodec) {
        return false;
    }
    mMultibyteDecodedString = mLegacyMultibyteCodec->toUnicode(bytes.data(), static_cast<int>(bytes.size()));
    decoded = mMultibyteDecodedString;
    return true;
}

void TBuffer::encodingChanged(const QByteArray& newEncoding)
{
    if (mEncoding != newEncoding) {
        mEncoding = newEncoding;
        mDecoder = decoderFor(mEncoding);
        mMultibyteDecoder = multibyteDecoderFor(mDecoder, mEncoding);
        mLegacyMultibyteCodec = nullptr;
        if (mEncoding == "GBK" || mEncoding == "GB18030" || mEncoding == "BIG5" || mEncoding == "BIG5-HKSCS" || mEncoding == "EUC-KR" || mEncoding == "SHIFT_JIS" || mEncoding == "EUC-JP") {
            if (!mMultibyteDecoder.isValid()) {
                mLegacyMultibyteCodec = TEncodingHelper::legacyCodec(mEncoding);
            }
            if (!TEncodingHelper::isEncodingAvailable(mEncoding)) {
                qCritical().nospace() << "encodingChanged(" << newEncoding << ") ERROR: This encoding cannot be handled as a required codec was not found in the system!";
            } else {
                qDebug().nospace() << "encodingChanged(" << newEncoding << ") INFO: Encoding is available and will be used.";
            }
        }
    }
}

// Count the graphemes in a QString - returning its length in terms of those:
int TBuffer::lengthInGraphemes(const QString& text)
{
    if (text.isEmpty()) {
        return 0;
    }

    QTextBoundaryFinder graphemeFinder(QTextBoundaryFinder::Grapheme, text);
    int pos = graphemeFinder.toNextBoundary();
    int count = 0;
    while (pos > 0) {
        ++count;
        pos = graphemeFinder.toNextBoundary();
    }
    return count;
}

const QList<QByteArray> TBuffer::getEncodingNames()
{
    return csmEncodingTable.getEncodingNames();
}

void TBuffer::noteFoundLines(const int first, const int last)
{
    if (mFirstFoundLine < 0) {
        mFirstFoundLine = first;
        mLastFoundLine = last;
        return;
    }
    mFirstFoundLine = std::min(mFirstFoundLine, first);
    mLastFoundLine = std::max(mLastFoundLine, last);
}

void TBuffer::clearSearchHighlights()
{
    if (mFirstFoundLine < 0) {
        return;
    }
    const int lastLine = std::min(mLastFoundLine, static_cast<int>(buffer.size()) - 1);
    for (int y = mFirstFoundLine; y <= lastLine; ++y) {
        TLineFormat& line = buffer[y];
        // Checked first so a line with nothing to clear stays stored as one TChar
        if (std::none_of(line.cbegin(), line.cend(), [](const TChar& character) {
                return character.isFound();
            })) {
            continue;
        }
        for (auto& character : line.expand()) {
            character.mFlags &= ~TChar::AttributeFlag::Found;
        }
    }
    mFirstFoundLine = -1;
    mLastFoundLine = -1;
}

void TBuffer::injectOSC8DocumentationExamples()
{
    // Inject OSC 8 hyperlink examples - concise, progressive, matching wiki docs
#if defined(DEBUG_OSC_PROCESSING)
    qDebug() << "[OSC] injectOSC8DocumentationExamples() called";
#endif

    QString output = "\n";
    output += "╔══════════════════════════════════════════════════════════════════════╗\n";
    output += "║              OSC 8 Hyperlink Examples - Try them all!                ║\n";
    output += "╚══════════════════════════════════════════════════════════════════════╝\n\n";

    // ═══════════════════════════════════════════════════════════════════
    // 1. FUNDAMENTALS - Basic links with color
    // ═══════════════════════════════════════════════════════════════════
    output += "── FUNDAMENTALS ───────────────────────────────────────────────────────\n";
    output += "Basic: ";
    output += "\x1b]8;;send:look\x1b\\\x1b[34mLook\x1b[0m\x1b]8;;\x1b\\ ";
    output += "\x1b]8;;prompt:cast%20fireball\x1b\\\x1b[33mCast Spell\x1b[0m\x1b]8;;\x1b\\ ";
    output += "\x1b]8;;https://mudlet.org\x1b\\\x1b[36mWebsite\x1b[0m\x1b]8;;\x1b\\\n";
    output += "       send:CMD  prompt:CMD (editable)  https://URL (browser)\n";
    output += "URLs:  ";
    output += "\x1b]8;;https://mudlet.org/?id=42&lang=en\x1b\\\x1b[36mWith params\x1b[0m\x1b]8;;\x1b\\ ";
    output += "\x1b]8;;https://mudlet.org/?%63%6F%6E%66%69%67=value\x1b\\\x1b[36mEncoded config\x1b[0m\x1b]8;;\x1b\\\n";
    output += "       query params preserved (?id=42&lang=en)  percent-encoded reserved names kept\n\n";

    // ═══════════════════════════════════════════════════════════════════
    // 2. JSON CONFIGURATION - Show the structure early
    // ═══════════════════════════════════════════════════════════════════
    output += "── JSON CONFIG (append ?config={...} to URI) ───────────────────────────\n";
    output += "Structure: send:cmd?config={\"style\":{...},\"menu\":[...],\"tooltip\":\"...\"}\n";
    output += "Example:   \x1b]8;;send:attack?config={\"style\":{\"color\":\"red\",\"bold\":true}}\x1b\\Attack\x1b]8;;\x1b\\ ← ";
    output += "{\"style\":{\"color\":\"red\",\"bold\":true}}\n\n";

    // ═══════════════════════════════════════════════════════════════════
    // 3. STYLING - Colors, decorations, states
    // ═══════════════════════════════════════════════════════════════════
    output += "── STYLING ────────────────────────────────────────────────────────────\n";
    output += "Colors: ";
    output += "\x1b]8;;send:c1?config={\"style\":{\"color\":\"red\"}}\x1b\\red\x1b]8;;\x1b\\ ";
    output += "\x1b]8;;send:c2?config={\"style\":{\"color\":\"#0066ff\"}}\x1b\\#0066ff\x1b]8;;\x1b\\ ";
    output += "\x1b]8;;send:c3?config={\"style\":{\"color\":\"rgb(0,200,100)\"}}\x1b\\rgb()\x1b]8;;\x1b\\ ";
    output += "\x1b]8;;send:c4?config={\"style\":{\"bg\":\"yellow\",\"color\":\"black\"}}\x1b\\bg:yellow\x1b]8;;\x1b\\\n";
    output += "Text:   ";
    output += "\x1b]8;;send:t1?config={\"style\":{\"bold\":true}}\x1b\\bold\x1b]8;;\x1b\\ ";
    output += "\x1b]8;;send:t2?config={\"style\":{\"italic\":true}}\x1b\\italic\x1b]8;;\x1b\\ ";
    output += "\x1b]8;;send:t3?config={\"style\":{\"underline\":true}}\x1b\\underline\x1b]8;;\x1b\\ ";
    output += "\x1b]8;;send:t4?config={\"style\":{\"underline\":\"wavy\",\"text-decoration-color\":\"red\"}}\x1b\\wavy-red\x1b]8;;\x1b\\ ";
    output += "\x1b]8;;send:t5?config={\"style\":{\"strikethrough\":true}}\x1b\\strike\x1b]8;;\x1b\\\n";
    output += "States: ";
    output += "\x1b]8;;send:s1?config={\"style\":{\"color\":\"blue\",\"hover\":{\"color\":\"red\"}}}\x1b\\hover:red\x1b]8;;\x1b\\ ";
    output += "\x1b]8;;send:s2?config={\"style\":{\"bg\":\"green\",\"active\":{\"bg\":\"darkgreen\"}}}\x1b\\active:dark\x1b]8;;\x1b\\ ";
    output += "\x1b]8;;send:s3?config={\"style\":{\"link\":{\"color\":\"blue\"},\"visited\":{\"color\":\"purple\"}}}\x1b\\visited:purple\x1b]8;;\x1b\\\n\n";

    // ═══════════════════════════════════════════════════════════════════
    // 4. MENUS & TOOLTIPS
    // ═══════════════════════════════════════════════════════════════════
    output += "── MENUS & TOOLTIPS ───────────────────────────────────────────────────\n";
    output += "Menu: \x1b]8;;send:attack?config={\"menu\":[{\"Strike\":\"send:strike\"},{\"Power\":\"send:power\"},\"-\",{\"Flee\":\"send:flee\"}]}\x1b\\⚔️ Combat\x1b]8;;\x1b\\ ← right-click "
              "(left=primary, \"-\"=separator)\n";
    output += "Tip:  \x1b]8;;send:item?config={\"tooltip\":\"Legendary sword +5 damage\",\"style\":{\"color\":\"orange\"}}\x1b\\🗡️ Flaming Blade\x1b]8;;\x1b\\ ← hover for tooltip\n";
    output += "Both: \x1b]8;;send:spell?config={\"menu\":[{\"Fire\":\"send:fireball\"},{\"Ice\":\"send:icebolt\"}],\"tooltip\":\"Magic spells\",\"style\":{\"color\":\"#9966ff\"}}\x1b\\✨ "
              "Magic\x1b]8;;\x1b\\\n\n";

    // ═══════════════════════════════════════════════════════════════════
    // 5. VISIBILITY - Hide/reveal
    // ═══════════════════════════════════════════════════════════════════
    output += "── VISIBILITY (auto-hide/reveal) ──────────────────────────────────────\n";
    output += "Click-hide: \x1b]8;;send:h1?config={\"style\":{\"color\":\"yellow\"},\"visibility\":{\"action\":\"conceal\",\"delay\":2000}}\x1b\\I vanish 2s after click\x1b]8;;\x1b\\\n";
    output += "Expire:     \x1b]8;;send:h2?config={\"style\":{\"color\":\"cyan\"},\"visibility\":{\"action\":\"conceal\",\"expire\":{\"input\":true}}}\x1b\\Send any command to hide\x1b]8;;\x1b\\\n";
    output += "Reveal:     Wait... \x1b]8;;send:h3?config={\"style\":{\"color\":\"lime\",\"bold\":true},\"visibility\":{\"action\":\"reveal\",\"delay\":5000}}\x1b\\I APPEAR!\x1b]8;;\x1b\\ (5 "
              "seconds)\n";
    output += "Wide chars: \x1b]8;;send:h4?config={\"style\":{\"bg\":\"blue\"},\"visibility\":{\"action\":\"conceal\",\"delay\":2000}}\x1b\\🎉🚀💎\x1b]8;;\x1b\\ ← emojis handled correctly\n\n";

    // ═══════════════════════════════════════════════════════════════════
    // 6. SPOILERS - Click to reveal
    // ═══════════════════════════════════════════════════════════════════
    output += "── SPOILERS (click-to-reveal) ─────────────────────────────────────────\n";
    output += "The answer is: \x1b]8;;send:sp1?config={\"spoiler\":true,\"disabled\":true}\x1b\\42\x1b]8;;\x1b\\  ";
    output += "Secret code: \x1b]8;;https://www.mudlet.org?config={\"spoiler\":true,\"style\":{\"color\":\"yellow\"}}\x1b\\XYZZY\x1b]8;;\x1b\\  ";
    output += "Emoji secret: \x1b]8;;send:sp3?config={\"spoiler\":true,\"disabled\":true}\x1b\\🔮💀🗝️\x1b]8;;\x1b\\\n\n";

    // ═══════════════════════════════════════════════════════════════════
    // 7. DISABLED - Non-clickable
    // ═══════════════════════════════════════════════════════════════════
    output += "── DISABLED LINKS ─────────────────────────────────────────────────────\n";
    output += "\x1b]8;;send:d1?config={\"disabled\":true,\"style\":{\"color\":\"gray\",\"strikethrough\":true}}\x1b\\Locked\x1b]8;;\x1b\\ ";
    output += "\x1b]8;;send:d2?config={\"disabled\":true,\"style\":{\"color\":\"#666\"},\"tooltip\":\"Requires level 10\"}\x1b\\Premium\x1b]8;;\x1b\\ ";
    output += "← click/right-click blocked, tooltip works\n\n";

    // ═══════════════════════════════════════════════════════════════════
    // 8. SELECTION - Toggle states
    // ═══════════════════════════════════════════════════════════════════
    output += "── SELECTION (stateful toggles) ───────────────────────────────────────\n";
    output += "Radio:    ";
    output += "\x1b]8;;send:easy?config={\"selection\":{\"group\":\"diff\",\"value\":\"easy\",\"exclusive\":true},\"style\":{\"color\":\"#8f8\",\"selected\":{\"bg\":\"green\",\"bold\":true}}}"
              "\x1b\\Easy\x1b]8;;\x1b\\ ";
    output += "\x1b]8;;send:hard?config={\"selection\":{\"group\":\"diff\",\"value\":\"hard\",\"exclusive\":true},\"style\":{\"color\":\"#f88\",\"selected\":{\"bg\":\"red\",\"bold\":true}}}"
              "\x1b\\Hard\x1b]8;;\x1b\\ (one at a time)\n";
    output += "Checkbox: ";
    output += "\x1b]8;;send:b1?config={\"selection\":{\"group\":\"buffs\",\"value\":\"str\",\"exclusive\":false},\"style\":{\"selected\":{\"bg\":\"#f60\",\"bold\":true}}}\x1b\\[STR]\x1b]8;;\x1b\\ ";
    output += "\x1b]8;;send:b2?config={\"selection\":{\"group\":\"buffs\",\"value\":\"dex\",\"exclusive\":false},\"style\":{\"selected\":{\"bg\":\"#08f\",\"bold\":true}}}\x1b\\[DEX]\x1b]8;;\x1b\\ ";
    output += "\x1b]8;;send:b3?config={\"selection\":{\"group\":\"buffs\",\"value\":\"int\",\"exclusive\":false},\"style\":{\"selected\":{\"bg\":\"#a0f\",\"bold\":true}}}\x1b\\[INT]\x1b]8;;\x1b\\ "
              "(multi-select)\n";
    output += "Server receives: &selected=true/false in callback\n\n";

    // ═══════════════════════════════════════════════════════════════════
    // 9. COMPACT SYNTAX - Shorthand keys
    // ═══════════════════════════════════════════════════════════════════
    output += "── COMPACT SYNTAX (shorthand) ─────────────────────────────────────────\n";
    output += "Full:  {\"style\":{\"color\":\"red\",\"bold\":true},\"tooltip\":\"info\"}\n";
    output += "Short: {\"s\":{\"c\":\"red\",\"b\":true},\"t\":\"info\"}  ";
    output += "\x1b]8;;send:sh1?config={\"s\":{\"c\":\"red\",\"b\":true},\"t\":\"Shorthand!\"}\x1b\\Try me\x1b]8;;\x1b\\\n";
    output += "Keys: s=style c=color bg=bg b=bold i=italic u=underline t=tooltip m=menu\n\n";

    // ═══════════════════════════════════════════════════════════════════
    // 10. PRESETS - Reusable styles
    // ═══════════════════════════════════════════════════════════════════
    output += "── PRESETS (define once, reuse) ───────────────────────────────────────\n";
    // Define presets (invisible)
    output += "\x1b]8;;preset:btn?config={\"s\":{\"bg\":\"#07f\",\"c\":\"white\",\"b\":true},\"t\":\"Button preset\"}\x1b\\\x1b]8;;\x1b\\";
    output += "\x1b]8;;preset:warn?config={\"s\":{\"bg\":\"orange\",\"c\":\"black\",\"b\":true}}\x1b\\\x1b]8;;\x1b\\";
    output += "\x1b]8;;preset:danger?config={\"s\":{\"bg\":\"red\",\"c\":\"white\",\"b\":true}}\x1b\\\x1b]8;;\x1b\\";
    output += "Define: preset:NAME?config={...}  Use: ?preset=NAME\n";
    output += "Usage:  ";
    output += "\x1b]8;;send:p1?preset=btn\x1b\\Button\x1b]8;;\x1b\\ ";
    output += "\x1b]8;;send:p2?preset=warn\x1b\\Warning\x1b]8;;\x1b\\ ";
    output += "\x1b]8;;send:p3?preset=danger\x1b\\Danger\x1b]8;;\x1b\\ ";
    output += "\x1b]8;;send:p4?preset=btn&config={\"s\":{\"c\":\"yellow\"}}\x1b\\Override\x1b]8;;\x1b\\\n\n";

    output += "── GMCP AND LOCAL (a click types no command) ──────────────────────────\n";
    output += "GMCP:  ";
    output += "\x1b]8;;gmcp:IRE.Target.Set%20%22rat%22\x1b\\Target the rat\x1b]8;;\x1b\\ ";
    output += "\x1b]8;;gmcp:Game.Preference.Set%20%7B%22preference%22%3A%22hints%22%7D?config={\"selection\":{\"group\":\"docPrefs\",\"value\":\"hints\",\"exclusive\":false},\"style\":{\"selected\":{"
              "\"bold\":true}}}\x1b\\Hints\x1b]8;;\x1b\\\n";
    output += "       one GMCP message per click, nothing when GMCP is off\n";
    output += "Local: ";
    output += "\x1b]8;;local:?config={\"tooltip\":\"It needs a silver key\",\"style\":{\"u\":\"dotted\"}}\x1b\\Note\x1b]8;;\x1b\\ ";
    output += "\x1b]8;;local:?config={\"spoiler\":true}\x1b\\The butler\x1b]8;;\x1b\\ ";
    output += "\x1b]8;;local:?config={\"tooltip\":\"Click to dismiss\",\"visibility\":{\"action\":\"conceal\"}}\x1b\\Dismiss\x1b]8;;\x1b\\ ";
    output += "\x1b]8;;local:?config={\"selection\":{\"group\":\"docRecipe\",\"value\":\"flour\",\"exclusive\":false},\"style\":{\"selected\":{\"strikethrough\":true}}}\x1b\\Flour\x1b]8;;\x1b\\ ";
    output += "\x1b]8;;local:?config={\"menu\":[{\"Look\":\"send:look sword\"},{\"Wield\":\"send:wield sword\"}]}\x1b\\Sword\x1b]8;;\x1b\\\n";
    output += "       a note, a spoiler, a dismiss, a checklist item, and a menu on click\n\n";

    // ═══════════════════════════════════════════════════════════════════
    // REAL-WORLD SHOWCASE
    // ═══════════════════════════════════════════════════════════════════
    output += "── REAL-WORLD EXAMPLE ─────────────────────────────────────────────────\n";
    output += "Nav: ";
    output += "\x1b]8;;send:north?config={\"s\":{\"c\":\"#0af\",\"b\":true,\"h\":{\"u\":true}}}\x1b\\North\x1b]8;;\x1b\\ ";
    output += "\x1b]8;;send:south?config={\"s\":{\"c\":\"#0af\",\"b\":true,\"h\":{\"u\":true}}}\x1b\\South\x1b]8;;\x1b\\ ";
    output += "\x1b]8;;send:east?config={\"s\":{\"c\":\"#0af\",\"b\":true,\"h\":{\"u\":true}}}\x1b\\East\x1b]8;;\x1b\\ ";
    output += "\x1b]8;;send:west?config={\"s\":{\"c\":\"#0af\",\"b\":true,\"h\":{\"u\":true}}}\x1b\\West\x1b]8;;\x1b\\\n";
    output += "Item: "
              "\x1b]8;;send:sword?config={\"style\":{\"color\":\"#f80\",\"bold\":true,\"hover\":{\"bg\":\"#fc9\",\"color\":\"black\"}},\"menu\":[{\"Equip\":\"send:equip\"},{\"Examine\":\"send:exam\"}"
              ",\"-\",{\"Drop\":\"send:drop\"}],\"tooltip\":\"+5 Fire Damage\"}\x1b\\🗡️ Flaming Sword\x1b]8;;\x1b\\\n\n";

    output += "───────────────────────────────────────────────────────────────────────\n";
    output += "Docs: https://wiki.mudlet.org/w/Manual:Supported_Protocols#OSC_8:_Hyperlink_Protocol\n";
    output += "Standard: https://wiki.mudlet.org/w/Standards:OSC_8_Hyperlinks\n";

    // Process the output through the normal text processing pipeline
    // Skip trigger processing to avoid re-entrancy issues during injection
    std::string outputBytes = output.toStdString();
#if defined(DEBUG_OSC_PROCESSING)
    qDebug() << "[OSC] About to process documentation examples through translateToPlainText, length:" << outputBytes.length();
#endif
    mSkipTriggerProcessing = true;
    translateToPlainText(outputBytes, true); // Mark as from server
    mSkipTriggerProcessing = false;
}

// True for a command of the Markdown demo, which the client answers in the game's place
bool TBuffer::answerMarkdownDemoCommand(const QString& command)
{
    const QLatin1String phrase("!markdown-demo");
    const QStringView words = QStringView(command).trimmed();
    if (!words.startsWith(phrase)) {
        return false;
    }
    int showing = 0;
    int chore = 0;
    if (words.size() != phrase.size()) {
        // " toggle 2 1", the first chore of the second showing
        const QList<QStringView> arguments = words.sliced(phrase.size()).split(u' ');
        if (arguments.size() != 4 || !arguments.at(0).isEmpty() || arguments.at(1) != u"toggle") {
            return false;
        }
        showing = arguments.at(2).toInt();
        chore = arguments.at(3).toInt();
        if (showing < 1 || showing > mMarkdownDemoChores.size() || chore < 1 || chore > 3) {
            return false;
        }
    }
    if (!mpHost->mEnableMarkdown) {
        //: Shown when the player types the Markdown demo's command while "Show formatted text (Markdown) from the game" is unchecked in the profile's settings; use that setting's own translation for its name
        mpHost->postMessage(QCoreApplication::translate("TBuffer", "[ INFO ]  - The Markdown demo needs \"Show formatted text (Markdown) from the game\" checked in this profile's settings."));
        return true;
    }
    if (!showing) {
        injectMarkdownDemo();
        return true;
    }
    quint8& done = mMarkdownDemoChores[showing - 1];
    const quint8 bit = 1 << (chore - 1);
    done ^= bit;
    changeMarkdownDemo(qsl("tasks%1:%2=%3:mark=%4").arg(QString::number(showing), (done & bit) ? qsl("check") : qsl("uncheck"), QString::number(chore), done == 7 ? qsl("ok") : qsl("neutral")));
    return true;
}

void TBuffer::injectMarkdownDemo()
{
    // The third chore is sent done
    mMarkdownDemoChores.append(4);
    const QString showing = QString::number(mMarkdownDemoChores.size());
    const bool wasOn = mpMarkdown && mpMarkdown->mOn;

    // In the profile's colors, whichever the game left on, and set apart from the game's text above it
    QString output = "\x1b[0m\n";
    output += "\x1b]67;1\x1b\\";
    output += "# Markdown Text Examples\n";
    output += "A game sends `ESC ] 67 ; 1 ST` before Markdown text and `ESC ] 67 ; 0 ST` after it.\n";
    output += "\n";

    output += "## Text\n";
    output += "| Sent | Shown |\n";
    output += "|:---|:---|\n";
    output += "| `*italic*` | *italic* |\n";
    output += "| `**bold**` | **bold** |\n";
    output += "| `***both***` | ***both*** |\n";
    output += "| `~~struck~~` | ~~struck~~ |\n";
    output += "| `` `code` `` | `code` |\n";
    output += "| `\\*a star\\*` | \\*a star\\* |\n";
    output += "\n";
    output += "> A quote.\n";
    output += ">\n";
    output += "> > A quote inside it.\n";
    output += "\n";
    output += "---\n";
    output += "\n";

    output += "## Lists\n";
    output += "- A bulleted item\n";
    output += "- Another, with a list inside it:\n";
    output += "  1. First\n";
    output += "  2. Second\n";
    output += "- [x] A task done\n";
    output += "- [ ] A task not yet done\n";
    output += "\n";

    output += "## Code\n";
    output += "A span: `look north`. A block keeps its spacing:\n";
    output += "```\n";
    output += "    N\n";
    output += "  W + E\n";
    output += "    S\n";
    output += "```\n";
    output += "\n";

    output += "## Links\n";
    output += "- A command: [north](send:north)\n";
    output += "- With a tooltip: [the quay](send:north \"Walk north\")\n";
    output += "- For the command line: [cast a spell](<prompt:cast fireball>)\n";
    output += "- A web address: [Mudlet](https://www.mudlet.org), <https://www.mudlet.org> or https://www.mudlet.org\n";
    output += "- An image, as its alt text: ![a map of the quay](https://example.com/quay.png)\n";
    output += "- A note with a tooltip: [the iron door](local: \"It needs a silver key\")\n";
    output += "\n";

    output += "## Shown as typed\n";
    output += "- An HTML tag: <b>bold?</b>\n";
    output += "- An entity: Fish &amp; chips\n";
    output += "- Escaped: \\# not a heading, \\[not a link](x)\n";
    output += "- Arithmetic: 5 * 3 * 2, and snake_case_name\n";
    output += "\n";

    output += "## Color\n";
    output += "\x1b[31mRed\x1b[0m from an ANSI code, \x1b[38;2;255;136;0morange through **bold** and *italic*\x1b[0m, and an \x1b[4munderline\x1b[24m.\n";
    output += "\n";

    output += "## Tables\n";
    output += "| Left | Center | Right |\n";
    output += "|:---|:---:|---:|\n";
    output += "| **Tam** | sells `ale` | 12 |\n";
    output += "| Rowena | keeps the rolls | 7 |\n";
    output += "\n";
    output += "Hints on the sequence that turns Markdown on say how a message's tables are drawn.\n";

    output += "\x1b]67;1;grid=all\x1b\\";
    output += "`grid=all`, or `rows`, `cols` and `none`:\n";
    output += "| Skill | Ranked |\n";
    output += "|:---|---:|\n";
    output += "| 1h edged | #1 |\n";
    output += "| Archery | #4 |\n";
    output += "\x1b]67;1;grid=none:stripes=rows\x1b\\";
    output += "`stripes=rows`:\n";
    output += "| Skill | Ranked |\n";
    output += "|:---|---:|\n";
    output += "| 1h edged | #1 |\n";
    output += "| Archery | #4 |\n";
    output += "| Tumbling | #9 |\n";
    output += "| Lockpicking | #12 |\n";
    output += "| Herbalism | #15 |\n";
    output += "| Swimming | #21 |\n";
    output += "\x1b]67;1;rowheaders=1\x1b\\";
    output += "`rowheaders=1`, under a header row of empty cells, which gives a table no header:\n";
    output += "| | |\n";
    output += "|:---|---:|\n";
    output += "| Strength | 18 |\n";
    output += "| Agility | 14 |\n";

    output += "\x1b]67;1\x1b\\";
    output += "\n";
    output += "## Sections\n";
    output += "<details>\n";
    output += "<summary>A folded section</summary>\n";
    output += "Folded at first.\n";
    output += "</details>\n";
    output += "<details open>\n";
    output += "<summary>An open section</summary>\n";
    output += "Open at first.\n";
    output += "</details>\n";
    output += "<details>\n";
    output += "<summary>Outer</summary>\n";
    output += "Outer text.\n";
    output += "<details>\n";
    output += "<summary>Inner, with **bold**</summary>\n";
    output += "Inner text.\n";
    output += "</details>\n";
    output += "</details>\n";
    output += "\n";

    output += "## Marks\n";
    output += "A mark is a dot beside a message, in a color that says how it went. The marks of messages that follow one "
              "another join into a line, and a game can change a mark after it has sent the message.\n";
    output += "\n";
    output += "Each line below is a message of its own, sent with `mark=` and a value.\n";
    for (const char* mark : {"neutral", "info", "ok", "warn", "error"}) {
        output += qsl("\x1b]67;1;mark=%1\x1b\\A message marked `%1`.\n").arg(QLatin1String(mark));
    }
    output += "\x1b]67;1;mark=ff8800\x1b\\A mark in a color the game chooses, `ff8800`.\n";
    output += "\x1b]67;0\x1b\\";
    output += "A line of ordinary text has no mark, and breaks the line that joins them.\n";

    output += "\x1b]67;1\x1b\\";
    output += "### A fight, read at a glance\n";
    const std::pair<const char*, const char*> fight[] = {{"ok", "You slash the troll for 14."},
                                                         {"error", "The troll clubs you for 22."},
                                                         {"ok", "You slash the troll for 17."},
                                                         {"neutral", "The troll swings wide and misses."},
                                                         {"warn", "You are bleeding."},
                                                         {"error", "The troll clubs you for 19."},
                                                         {"info", "The troll staggers. One more blow will fell it."},
                                                         {"ok", "The troll falls. You gain 420 experience."}};
    for (const auto& [mark, text] : fight) {
        output += qsl("\x1b]67;1;mark=%1\x1b\\%2\n").arg(QLatin1String(mark), QLatin1String(text));
    }

    output += "\x1b]67;1\x1b\\";
    output += "### Work that takes time\n";
    output += "Each job is `busy` until the game changes its mark, three, five and seven seconds from now. The draught and "
              "the blade turn out well, and the lock holds.\n";
    output += qsl("\x1b]67;1;id=demobrew%1:mark=busy\x1b\\You set a healing draught to simmer.\n").arg(showing);
    output += qsl("\x1b]67;1;id=demolock%1:mark=busy\x1b\\Tam works at the lock of the vault.\n").arg(showing);
    output += qsl("\x1b]67;1;id=demoforge%1:mark=busy\x1b\\The smith tempers your blade.\n").arg(showing);

    output += "\x1b]67;1\x1b\\";
    output += "### Who is talking\n";
    output += "A game picks its own colors too, here one for each channel.\n";
    output += "\x1b]67;1;mark=c084fc\x1b\\**Tam** tells you: meet me at the quay.\n";
    output += "\x1b]67;1;mark=2dd4bf\x1b\\**Rina** says to the guild: the east gate is clear.\n";
    output += "\x1b]67;1;mark=f59e0b\x1b\\**The auctioneer** calls: a silver ring, 40 gold, going once.\n";
    output += "\x1b]67;1;mark=c084fc\x1b\\**Tam** tells you: and bring the key.\n";
    output += "\x1b]67;1;mark=2dd4bf\x1b\\**Orin** says to the guild: on my way.\n";

    output += "\x1b]67;1\x1b\\";
    output += "\n";
    output += "## Tasks\n";
    output += "Click a box, or the link beside it, and the game ticks it. Click again and the game clears it. Once every chore "
              "is done, the game marks the list `ok`.\n";
    // Marked from the start, so the list does not move over when its mark comes
    output += qsl("\x1b]67;1;id=demotasks%1:mark=neutral\x1b\\").arg(showing);
    output += qsl("- [ ] [Feed the cat](<send:!markdown-demo toggle %1 1>)\n").arg(showing);
    output += qsl("- [ ] [Water the plants](<send:!markdown-demo toggle %1 2>)\n").arg(showing);
    output += qsl("- [x] [Sweep the hearth](<send:!markdown-demo toggle %1 3>)\n").arg(showing);
    output += "- [x] Light the lamps, a task with no link: a click on its box does nothing\n";

    output += "\x1b]67;1\x1b\\";
    output += "\n";
    output += "---\n";
    output += "Now resize the window: the page lays its paragraphs, lists and tables out again to fit the new width.\n";
    output += "\n";
    output += "Standard: https://wiki.mudlet.org/w/Standards:Markdown_Text_for_MUDs\n";
    // A game that leaves Markdown on for a whole session has it on again, in a message of its own
    output += wasOn ? "\x1b]67;1\x1b\\" : "\x1b]67;0\x1b\\";

    // The game's text still waiting for the rest of it is its own, so it is committed with its triggers, as the
    // timers that would have committed it do
    const bool wasParsingServerText = std::exchange(mParsingServerText, true);
    const bool wasInTriggerEngineMode = std::exchange(mpModel->mTriggerEngineMode, true);
    size_t unusedBufferPosition = 0;
    commitLine('\r', unusedBufferPosition, true);
    flushMarkdownHeldLines();
    mpModel->mTriggerEngineMode = wasInTriggerEngineMode;
    mParsingServerText = wasParsingServerText;

    const auto textStyle = [this] {
        return std::tie(mIsDefaultColor,
                        mForeGroundColor,
                        mForeGroundColorLight,
                        mBackGroundColor,
                        mForeGroundAnsiIndex,
                        mBackGroundAnsiIndex,
                        mBold,
                        mBoldAsked,
                        mItalics,
                        mOverline,
                        mReverse,
                        mStrikeOut,
                        mUnderline,
                        mUnderlineWavy,
                        mUnderlineDotted,
                        mUnderlineDashed,
                        mBlink,
                        mFastBlink,
                        mConcealed,
                        mAltFont);
    };
    const std::tuple<bool, QColor, QColor, QColor, qint8, qint8, bool, bool, bool, bool, bool, bool, bool, bool, bool, bool, bool, bool, bool, quint8> gameTextStyle = textStyle();
    std::string outputBytes = output.toStdString();
    mSkipTriggerProcessing = true;
    // Read as the game's, which alone turns Markdown on, but not inside a sequence a game packet cut short
    translateWholeText(outputBytes, true);
    mSkipTriggerProcessing = false;
    textStyle() = gameTextStyle;

    const std::pair<int, QString> changes[] = {{3000, qsl("brew%1:mark=ok")}, {5000, qsl("lock%1:mark=error")}, {7000, qsl("forge%1:mark=ok")}};
    for (const auto& [delay, change] : changes) {
        QTimer::singleShot(delay, mpHost, [pHost = mpHost.data(), change = change.arg(showing)] {
            if (TConsoleModel* pMainModel = pHost->mainConsoleModelOrNull()) {
                pMainModel->buffer.changeMarkdownDemo(change);
            }
        });
    }
}

// Decoded directly: bytes fed between two of the game's packets could land inside a sequence one of them cut short
void TBuffer::changeMarkdownDemo(const QString& change)
{
    const bool wasParsingServerText = std::exchange(mParsingServerText, true);
    decodeMarkdownOSC(qsl(";2;id=demo") + change);
    mParsingServerText = wasParsingServerText;
}

// ============================================================================
// Link States Implementation with Accessibility Best Practices
// ============================================================================

Mudlet::HyperlinkStyling::StateStyle Mudlet::HyperlinkStyling::getEffectiveStyle() const
{
    Mudlet::HyperlinkStyling::StateStyle effective;

    // Start with base/default styling
    effective.foregroundColor = foregroundColor;
    effective.backgroundColor = backgroundColor;
    effective.underlineColor = underlineColor;
    effective.overlineColor = overlineColor;
    effective.strikeoutColor = strikeoutColor;
    effective.hasForegroundColor = hasForegroundColor;
    effective.hasBackgroundColor = hasBackgroundColor;
    effective.hasUnderlineColor = hasUnderlineColor;
    effective.hasOverlineColor = hasOverlineColor;
    effective.hasStrikeoutColor = hasStrikeoutColor;
    effective.isBold = isBold;
    effective.isItalic = isItalic;
    effective.isUnderlined = isUnderlined;
    effective.isStrikeOut = isStrikeOut;
    effective.isOverlined = isOverlined;
    effective.namesBold = namesBold;
    effective.namesItalic = namesItalic;
    effective.namesUnderline = namesUnderline;
    effective.namesStrikeOut = namesStrikeOut;
    effective.namesOverline = namesOverline;
    effective.underlineStyle = underlineStyle;

    // A layer changes only what it gives, as the OSC 8 standard draws a state over the base
    const auto applyLayer = [&effective](const StateStyle& layer) {
        if (layer.hasForegroundColor) {
            effective.foregroundColor = layer.foregroundColor;
            effective.hasForegroundColor = true;
        }
        if (layer.hasBackgroundColor) {
            effective.backgroundColor = layer.backgroundColor;
            effective.hasBackgroundColor = true;
        }
        if (layer.hasUnderlineColor) {
            effective.underlineColor = layer.underlineColor;
            effective.hasUnderlineColor = true;
        }
        if (layer.hasOverlineColor) {
            effective.overlineColor = layer.overlineColor;
            effective.hasOverlineColor = true;
        }
        if (layer.hasStrikeoutColor) {
            effective.strikeoutColor = layer.strikeoutColor;
            effective.hasStrikeoutColor = true;
        }
        if (layer.namesBold || layer.isBold) {
            effective.isBold = layer.isBold;
            effective.namesBold = true;
        }
        if (layer.namesItalic || layer.isItalic) {
            effective.isItalic = layer.isItalic;
            effective.namesItalic = true;
        }
        if (layer.namesUnderline || layer.isUnderlined) {
            effective.isUnderlined = layer.isUnderlined;
            effective.underlineStyle = layer.underlineStyle;
            effective.namesUnderline = true;
        }
        if (layer.namesStrikeOut || layer.isStrikeOut) {
            effective.isStrikeOut = layer.isStrikeOut;
            effective.namesStrikeOut = true;
        }
        if (layer.namesOverline || layer.isOverlined) {
            effective.isOverlined = layer.isOverlined;
            effective.namesOverline = true;
        }
    };

    // Apply :any-link styles (applies to both :link and :visited)
    if (anyLinkStyle.hasCustomStyling) {
        applyLayer(anyLinkStyle);
    }

    // Apply state-specific styles with proper cascade order
    // Priority: disabled > active > hover > focus-visible > focus > selected > visited > link > default
    const StateStyle* stateStyle = nullptr;

    switch (currentState) {
    case StateDisabled:
        if (disabledStyle.hasCustomStyling) {
            stateStyle = &disabledStyle;
#if defined(DEBUG_OSC_PROCESSING)
            qDebug() << "[OSC] Using disabled style - hasCustomStyling:" << disabledStyle.hasCustomStyling << "hasForegroundColor:" << disabledStyle.hasForegroundColor
                     << "foregroundColor:" << (disabledStyle.hasForegroundColor ? disabledStyle.foregroundColor.name() : "none") << "hasBackgroundColor:" << disabledStyle.hasBackgroundColor
                     << "backgroundColor:" << (disabledStyle.hasBackgroundColor ? disabledStyle.backgroundColor.name() : "none") << "isBold:" << disabledStyle.isBold
                     << "isStrikeOut:" << disabledStyle.isStrikeOut;
#endif
        } else {
#if defined(DEBUG_OSC_PROCESSING)
            qDebug() << "[OSC] Disabled style has no custom styling - hasCustomStyling:" << disabledStyle.hasCustomStyling;
#endif
        }
        break;
    case StateSelected:
        if (selectedStyle.hasCustomStyling) {
            stateStyle = &selectedStyle;
#if defined(DEBUG_OSC_PROCESSING)
            qDebug() << "[OSC] Using selected style - hasCustomStyling:" << selectedStyle.hasCustomStyling << "hasForegroundColor:" << selectedStyle.hasForegroundColor
                     << "foregroundColor:" << (selectedStyle.hasForegroundColor ? selectedStyle.foregroundColor.name() : "none") << "hasBackgroundColor:" << selectedStyle.hasBackgroundColor
                     << "backgroundColor:" << (selectedStyle.hasBackgroundColor ? selectedStyle.backgroundColor.name() : "none") << "isBold:" << selectedStyle.isBold;
#endif
        } else {
#if defined(DEBUG_OSC_PROCESSING)
            qDebug() << "[OSC] Selected style has no custom styling - hasCustomStyling:" << selectedStyle.hasCustomStyling;
#endif
        }
        break;
    case StateVisited:
        if (visitedStyle.hasCustomStyling)
            stateStyle = &visitedStyle;
        break;
    case StateHover:
        if (hoverStyle.hasCustomStyling)
            stateStyle = &hoverStyle;
        break;
    case StateActive:
        if (activeStyle.hasCustomStyling)
            stateStyle = &activeStyle;
        break;
    case StateFocus:
        if (focusStyle.hasCustomStyling)
            stateStyle = &focusStyle;
        break;
    case StateFocusVisible:
        // Visible keyboard focus is focus too, so a link styled only for :focus shows that
        if (focusVisibleStyle.hasCustomStyling) {
            stateStyle = &focusVisibleStyle;
        } else if (focusStyle.hasCustomStyling) {
            stateStyle = &focusStyle;
        }
        break;
    case StateDefault:
    default:
        if (linkStyle.hasCustomStyling)
            stateStyle = &linkStyle;
        break;
    }

    // Apply the selected state style
    if (stateStyle) {
        applyLayer(*stateStyle);
        effective.hasCustomStyling = true;
    }

    // Even if the current state doesn't have custom styling, we need to mark that
    // the link has SOME pseudo-class styling so updateLinkCharacters() processes it.
    // This ensures ANSI base links with only :hover (but no :link) styling get updated.
    if (!effective.hasCustomStyling) {
        // Check if the base or ANY pseudo-class state has custom styling
        if (hasBaseCustomStyling || linkStyle.hasCustomStyling || visitedStyle.hasCustomStyling || hoverStyle.hasCustomStyling || activeStyle.hasCustomStyling || focusStyle.hasCustomStyling
            || focusVisibleStyle.hasCustomStyling || anyLinkStyle.hasCustomStyling || selectedStyle.hasCustomStyling || disabledStyle.hasCustomStyling) {
            effective.hasCustomStyling = true;
        }
    }

    return effective;
}

// Link state management methods for interactive pseudo-classes
void TBuffer::setLinkState(int linkIndex, Mudlet::HyperlinkStyling::LinkState state)
{
    if (linkIndex <= 0) {
        return; // Invalid link index
    }

    if (std::exchange(mLinkStates[linkIndex], state) != state) {
        noteLinkChanged(linkIndex);
    }

#if defined(DEBUG_OSC_PROCESSING)
    QString stateName;
    switch (state) {
    case Mudlet::HyperlinkStyling::StateDefault:
        stateName = "Default";
        break;
    case Mudlet::HyperlinkStyling::StateVisited:
        stateName = "Visited";
        break;
    case Mudlet::HyperlinkStyling::StateHover:
        stateName = "Hover";
        break;
    case Mudlet::HyperlinkStyling::StateActive:
        stateName = "Active";
        break;
    case Mudlet::HyperlinkStyling::StateFocus:
        stateName = "Focus";
        break;
    case Mudlet::HyperlinkStyling::StateFocusVisible:
        stateName = "FocusVisible";
        break;
    case Mudlet::HyperlinkStyling::StateSelected:
        stateName = "Selected";
        break;
    case Mudlet::HyperlinkStyling::StateDisabled:
        stateName = "Disabled";
        break;
    }
    qDebug() << "[OSC] Link" << linkIndex << "state changed to:" << stateName;
#endif
}

Mudlet::HyperlinkStyling::LinkState TBuffer::getLinkState(int linkIndex) const
{
    if (linkIndex <= 0) {
        return Mudlet::HyperlinkStyling::StateDefault;
    }
    return mLinkStates.value(linkIndex, Mudlet::HyperlinkStyling::StateDefault);
}

Mudlet::HyperlinkStyling TBuffer::getEffectiveHyperlinkStyling(int linkIndex) const
{
    return getEffectiveHyperlinkStyling(linkIndex, getLinkState(linkIndex));
}

namespace {
Mudlet::HyperlinkStyling resolvedStyling(Mudlet::HyperlinkStyling styling, const Mudlet::HyperlinkStyling::LinkState state)
{
    styling.currentState = state;
    const bool baseHasBackgroundColor = styling.hasBackgroundColor;
    const QColor baseBackgroundColor = styling.backgroundColor;

    // The HyperlinkStyling::getEffectiveStyle() method will compute the
    // effective styling based on currentState, cascading from base -> :any-link -> state-specific
    // However, for rendering we need to apply it to the base styling properties
    // so the rendering code can use it directly

    auto effective = styling.getEffectiveStyle();

#if defined(DEBUG_OSC_PROCESSING)
    qDebug() << "[OSC] resolvedStyling state:" << styling.currentState << "isSpoiler:" << styling.isSpoiler << "base hasBackgroundColor:" << styling.hasBackgroundColor
             << "base backgroundColor:" << (styling.hasBackgroundColor ? styling.backgroundColor.name() : "none") << "effective hasForegroundColor:" << effective.hasForegroundColor
             << "effective foregroundColor:" << (effective.hasForegroundColor ? effective.foregroundColor.name() : "none") << "effective hasBackgroundColor:" << effective.hasBackgroundColor
             << "effective backgroundColor:" << (effective.hasBackgroundColor ? effective.backgroundColor.name() : "none") << "effective isBold:" << effective.isBold;
#endif

    // Copy effective state back to base properties for rendering
    styling.foregroundColor = effective.foregroundColor;
    styling.backgroundColor = effective.backgroundColor;
    styling.underlineColor = effective.underlineColor;
    styling.overlineColor = effective.overlineColor;
    styling.strikeoutColor = effective.strikeoutColor;
    styling.hasForegroundColor = effective.hasForegroundColor;
    styling.hasBackgroundColor = effective.hasBackgroundColor;
    styling.hasUnderlineColor = effective.hasUnderlineColor;
    styling.hasOverlineColor = effective.hasOverlineColor;
    styling.hasStrikeoutColor = effective.hasStrikeoutColor;
    styling.isBold = effective.isBold;
    styling.isItalic = effective.isItalic;
    styling.isUnderlined = effective.isUnderlined;
    styling.isStrikeOut = effective.isStrikeOut;
    styling.isOverlined = effective.isOverlined;
    styling.namesBold = effective.namesBold;
    styling.namesItalic = effective.namesItalic;
    styling.namesUnderline = effective.namesUnderline;
    styling.namesStrikeOut = effective.namesStrikeOut;
    styling.namesOverline = effective.namesOverline;
    styling.underlineStyle = effective.underlineStyle;
    styling.hasCustomStyling = effective.hasCustomStyling; // CRITICAL: Copy hasCustomStyling flag

    // A spoiler always shows its own background, whatever the state gives
    if (styling.isSpoiler && baseHasBackgroundColor) {
        styling.backgroundColor = baseBackgroundColor;
        styling.hasBackgroundColor = true;
        styling.hasCustomStyling = true;
#if defined(DEBUG_OSC_PROCESSING)
        qDebug() << "[OSC] SPOILER FIX: Forced spoiler background" << baseBackgroundColor.name() << "over effective background"
                 << (effective.hasBackgroundColor ? effective.backgroundColor.name() : "none");
#endif
    }

    return styling;
}
} // anonymous namespace

Mudlet::HyperlinkStyling::LinkState TBuffer::restingState(const int linkIndex) const
{
    if (getLinkState(linkIndex) == Mudlet::HyperlinkStyling::StateDisabled) {
        return Mudlet::HyperlinkStyling::StateDisabled;
    }
    if (isLinkSelected(linkIndex)) {
        return Mudlet::HyperlinkStyling::StateSelected;
    }
    return isLinkVisited(linkIndex) ? Mudlet::HyperlinkStyling::StateVisited : Mudlet::HyperlinkStyling::StateDefault;
}

Mudlet::HyperlinkStyling TBuffer::getEffectiveHyperlinkStyling(int linkIndex, const Mudlet::HyperlinkStyling::LinkState state) const
{
    if (linkIndex <= 0) {
        return Mudlet::HyperlinkStyling(); // Return default styling
    }
    // Get the stored styling for this link from mLinkStore
    Mudlet::HyperlinkStyling styling = mLinkStore.getStyling(linkIndex);

    // A link the game gave no focus style keeps the look of the state below, with Mudlet's own focus cue on it
    // so a keyboard player can see which link the caret is on
    if (state == Mudlet::HyperlinkStyling::StateFocusVisible && !styling.focusStyle.hasCustomStyling && !styling.focusVisibleStyle.hasCustomStyling) {
        Mudlet::HyperlinkStyling cued = getEffectiveHyperlinkStyling(linkIndex, restingState(linkIndex));
        cued.isUnderlined = true;
        cued.namesUnderline = true;
        cued.underlineStyle = Mudlet::HyperlinkStyling::UnderlineSolid;
        cued.underlineColor = QColor(0, 120, 215);
        cued.hasUnderlineColor = true;
        cued.hasCustomStyling = true;
        cued.currentState = state;
        return cued;
    }

    return resolvedStyling(std::move(styling), state);
}

void TBuffer::setHoveredLink(int linkIndex)
{
    int previousHoveredLink = mCurrentHoveredLinkIndex;
    mCurrentHoveredLinkIndex = linkIndex;

    // Reset previous hovered link to its base state (focused, selected, visited or default)
    if (previousHoveredLink > 0 && previousHoveredLink != linkIndex) {
        auto currentState = getLinkState(previousHoveredLink);

        if (currentState == Mudlet::HyperlinkStyling::StateHover) {
            // Return to the appropriate base state:
            // Priority: disabled > focus > selected > visited > default
            // Disabled links should stay disabled
            Mudlet::HyperlinkStyling linkStyling = getEffectiveHyperlinkStyling(previousHoveredLink);
            if (linkStyling.selection.disabled) {
                setLinkState(previousHoveredLink, Mudlet::HyperlinkStyling::StateDisabled);
            } else if (showsFocus(previousHoveredLink)) {
                setLinkState(previousHoveredLink, Mudlet::HyperlinkStyling::StateFocusVisible);
            } else if (isLinkSelected(previousHoveredLink)) {
                setLinkState(previousHoveredLink, Mudlet::HyperlinkStyling::StateSelected);
            } else if (isLinkVisited(previousHoveredLink)) {
                setLinkState(previousHoveredLink, Mudlet::HyperlinkStyling::StateVisited);
            } else {
                setLinkState(previousHoveredLink, Mudlet::HyperlinkStyling::StateDefault);
            }

            updateLinkCharacters(previousHoveredLink); // Update displayed characters
        }
    }

    // Set new link to hover state
    if (linkIndex > 0) {
        auto currentState = getLinkState(linkIndex);
        // Don't override active or disabled states with hover
        // Disabled links should stay disabled and show their disabled styling
        // Without a hover style, hovering would draw the link as if it had no other state, hiding focus or selection
        if (currentState != Mudlet::HyperlinkStyling::StateActive && currentState != Mudlet::HyperlinkStyling::StateDisabled && mLinkStore.getStyling(linkIndex).hoverStyle.hasCustomStyling) {
            setLinkState(linkIndex, Mudlet::HyperlinkStyling::StateHover);
            updateLinkCharacters(linkIndex); // Update displayed characters
        }
    }
}

void TBuffer::setActiveLink(int linkIndex)
{
    // Restyling a disabled link to show it pressed would clear the game's own formatting
    if (linkIndex > 0 && getEffectiveHyperlinkStyling(linkIndex).selection.disabled) {
        return;
    }

    int previousActiveLink = mCurrentActiveLinkIndex;
    mCurrentActiveLinkIndex = linkIndex;

    // Reset previous active link
    if (previousActiveLink > 0 && previousActiveLink != linkIndex) {
        // Return to appropriate state based on priority: disabled > hover > focus > selected > visited > default
        Mudlet::HyperlinkStyling linkStyling = getEffectiveHyperlinkStyling(previousActiveLink);
        if (linkStyling.selection.disabled) {
            setLinkState(previousActiveLink, Mudlet::HyperlinkStyling::StateDisabled);
        } else if (previousActiveLink == mCurrentHoveredLinkIndex && linkStyling.hoverStyle.hasCustomStyling) {
            setLinkState(previousActiveLink, Mudlet::HyperlinkStyling::StateHover);
        } else if (showsFocus(previousActiveLink)) {
            setLinkState(previousActiveLink, Mudlet::HyperlinkStyling::StateFocusVisible);
        } else if (isLinkSelected(previousActiveLink)) {
            setLinkState(previousActiveLink, Mudlet::HyperlinkStyling::StateSelected);
        } else if (isLinkVisited(previousActiveLink)) {
            setLinkState(previousActiveLink, Mudlet::HyperlinkStyling::StateVisited);
        } else {
            setLinkState(previousActiveLink, Mudlet::HyperlinkStyling::StateDefault);
        }

        updateLinkCharacters(previousActiveLink); // Update displayed characters
    }

    // Set new link to active state, if it has a style to show it with
    if (linkIndex > 0 && mLinkStore.getStyling(linkIndex).activeStyle.hasCustomStyling) {
        setLinkState(linkIndex, Mudlet::HyperlinkStyling::StateActive);
        updateLinkCharacters(linkIndex); // Update displayed characters
    }
}

void TBuffer::setFocusedLink(int linkIndex)
{
    int previousFocusedLink = mCurrentFocusedLinkIndex;
    mCurrentFocusedLinkIndex = linkIndex;

    // Reset previous focused link to appropriate base state; one under the pointer stays hovered or pressed
    if (previousFocusedLink > 0 && previousFocusedLink != linkIndex && getLinkState(previousFocusedLink) == Mudlet::HyperlinkStyling::StateFocusVisible) {
        if (isLinkSelected(previousFocusedLink)) {
            setLinkState(previousFocusedLink, Mudlet::HyperlinkStyling::StateSelected);
        } else if (isLinkVisited(previousFocusedLink)) {
            setLinkState(previousFocusedLink, Mudlet::HyperlinkStyling::StateVisited);
        } else {
            setLinkState(previousFocusedLink, Mudlet::HyperlinkStyling::StateDefault);
        }
        updateLinkCharacters(previousFocusedLink);
    }

    // Set new link to focus state
    // Disabled links stay disabled, and a screen reader is told so from this state. The pointer and a
    // pressed button outrank focus.
    const auto state = getLinkState(linkIndex);
    if (showsFocus(linkIndex) && state != Mudlet::HyperlinkStyling::StateDisabled && state != Mudlet::HyperlinkStyling::StateHover && state != Mudlet::HyperlinkStyling::StateActive) {
        // Only the caret focuses a link, never a pointer click, so it always matches :focus-visible
        setLinkState(linkIndex, Mudlet::HyperlinkStyling::StateFocusVisible);
        updateLinkCharacters(linkIndex);
    }
}

bool TBuffer::showsFocus(int linkIndex) const
{
    return linkIndex > 0 && linkIndex == mCurrentFocusedLinkIndex;
}

void TBuffer::markLinkAsVisited(int linkIndex)
{
    if (linkIndex > 0) {
        if (!std::exchange(mVisitedLinks[linkIndex], true)) {
            noteLinkChanged(linkIndex);
        }

        // If the link is not in an interactive state (hover/active/focus),
        // update it to visited state immediately
        auto currentState = getLinkState(linkIndex);

        if (currentState == Mudlet::HyperlinkStyling::StateDefault) {
            setLinkState(linkIndex, Mudlet::HyperlinkStyling::StateVisited);
            updateLinkCharacters(linkIndex);
        } else if (currentState == Mudlet::HyperlinkStyling::StateFocusVisible) {
            // Mudlet's focus cue is drawn over the look of the state below, which is now visited
            updateLinkCharacters(linkIndex);
        }

#if defined(DEBUG_OSC_PROCESSING)
        qDebug() << "[OSC] Link" << linkIndex << "marked as visited";
#endif
    }
}

bool TBuffer::isLinkVisited(int linkIndex) const
{
    return mVisitedLinks.value(linkIndex, false);
}

bool TBuffer::linkHeld(const int linkIndex) const
{
    if (linkIndex <= 0 || !mLinkStore.contains(linkIndex)) {
        return false;
    }
    if (!mLinkIdsRemovedSinceSweep.contains(linkIndex)) {
        return true;
    }
    // A concealed link's characters carry no index
    if (mpModel && mpModel->mHyperlinkVisibilityManager.trackedLinkIds().contains(linkIndex)) {
        return true;
    }
    for (const TLineFormat& line : buffer) {
        for (const TChar& c : line) {
            if (c.linkIndex() == linkIndex) {
                return true;
            }
        }
    }
    return false;
}

void TBuffer::setLinkSelected(int linkIndex, bool selected)
{
    if (mLinkSelectionState.value(linkIndex, false) != selected) {
        noteLinkChanged(linkIndex);
    }
    mLinkSelectionState[linkIndex] = selected;
}

void TBuffer::noteLinkChanged(const int linkIndex)
{
    if (mpModel && mpModel->mNotifier.linkChangedConnected()) {
        emit mpModel->mNotifier.linkChanged(linkIndex);
    }
}

bool TBuffer::isLinkSelected(int linkIndex) const
{
    return mLinkSelectionState.value(linkIndex, false);
}

void TBuffer::revealSpoilerLink(int linkIndex)
{
    if (!mLinkOriginalText.contains(linkIndex)) {
        return;
    }

    QString originalText = mLinkOriginalText[linkIndex];

#if defined(DEBUG_OSC_PROCESSING)
    qDebug() << "[OSC] Revealing spoiler link" << linkIndex << "with text:" << originalText;
#endif

    if (!mLinkStore.hasStyling(linkIndex)) {
        return;
    }

    Mudlet::HyperlinkStyling styling = mLinkStore.getStyling(linkIndex);

    if (styling.isSpoiler) {
        QStringList hints = mLinkStore.getHintsConst(linkIndex);
        if (!hints.isEmpty() && hints.first() == QObject::tr("Click to reveal")) {
            // A menu's labels follow the tooltip in the same list, so with a menu only the tooltip is replaced
            if (hints.size() > mLinkStore.getLinksConst(linkIndex).size()) {
                mLinkStore.getHints(linkIndex).first() = styling.actionScheme == Mudlet::HyperlinkStyling::ActionLocal
                                                                 //: Default tooltip on a game's link that opens its menu when clicked, rather than running the menu's first item
                                                                 ? QObject::tr("Click for menu")
                                                                 //: Default tooltip on a game's link whose menu opens on a right-click
                                                                 : QObject::tr("Right-click for menu");
            } else {
                mLinkStore.getHints(linkIndex).clear();
            }

#if defined(DEBUG_OSC_PROCESSING)
            qDebug() << "[OSC] Cleared auto-generated 'Click to reveal' tooltip for spoiler link" << linkIndex;
#endif
        }

        if (styling.hasBackgroundColor && mLinkOriginalBackgrounds.contains(linkIndex)) {
            QColor originalBackground = mLinkOriginalBackgrounds[linkIndex];
            styling.backgroundColor = originalBackground;

            mLinkStore.setStyling(linkIndex, styling);

#if defined(DEBUG_OSC_PROCESSING)
            qDebug() << "[OSC] Restored original background color for spoiler link" << linkIndex;
#endif
        }
    }

    // Find all characters with this link index and restore their original text
    int charIndex = 0;
    for (size_t lineNum = 0; lineNum < buffer.size(); ++lineNum) {
        materialisePreTriggerPassLine(static_cast<int>(lineNum));
        auto& line = buffer[lineNum];
        QString lineText = lineBuffer.at(static_cast<int>(lineNum));
        bool lineModified = false;

        for (size_t charPos = 0; charPos < line.size(); ++charPos) {
            if (line[charPos].linkIndex() == linkIndex && charIndex < originalText.length()) {
                // Replace the space character with the original character
                QChar originalChar = originalText[charIndex];
                if (charPos < static_cast<size_t>(lineText.length())) {
                    lineText[static_cast<int>(charPos)] = originalChar;
                    lineModified = true;
                }
                charIndex++;
            }
        }

        if (lineModified) {
            lineBuffer[static_cast<int>(lineNum)] = lineText;
        }
    }

    updateLinkCharacters(linkIndex);

    mLinkOriginalText.remove(linkIndex);
    noteLinkChanged(linkIndex);

    if (mpModel) {
        emit mpModel->mNotifier.spoilerRevealed();
    }
}

void TBuffer::clearGroupSelection(const QString& group, const QString& exceptValue)
{
    int maxLinkId = mLinkStore.getCurrentLinkID();
    int clearedCount = 0;

    for (int linkIndex = 1; linkIndex <= maxLinkId; ++linkIndex) {
        if (!mLinkStore.hasStyling(linkIndex)) {
            continue;
        }

        auto styling = mLinkStore.getStyling(linkIndex);
        if (styling.selection.hasSelectionSettings && styling.selection.group == group && styling.selection.value != exceptValue) {
            if (mpModel) {
                mpModel->mHyperlinkSelectionManager.setSelected(styling.selection.group, styling.selection.value, false);
            }

            setLinkSelected(linkIndex, false);
            if (styling.selection.disabled) {
                setLinkState(linkIndex, Mudlet::HyperlinkStyling::StateDisabled);
            } else {
                setLinkState(linkIndex, Mudlet::HyperlinkStyling::StateDefault);
            }

            updateLinkCharacters(linkIndex);
            clearedCount++;

#if defined(DEBUG_OSC_PROCESSING)
            qDebug() << "[OSC] clearGroupSelection: Deselected link" << linkIndex << "group:" << group << "value:" << styling.selection.value;
#endif
        }
    }

#if defined(DEBUG_OSC_PROCESSING)
    qDebug() << "[OSC] clearGroupSelection: Cleared" << clearedCount << "links in group" << group;
#endif
}

void TBuffer::applyPendingSelectionStyling()
{
    if (!mPendingSelectionStyling.isEmpty()) {
#if defined(DEBUG_OSC_PROCESSING)
        qDebug() << "[OSC] Processing pending selection styling for" << mPendingSelectionStyling.size() << "links";
#endif
        // A link split by a flush marker started on an earlier line than the one it ended on
        const int fromLine = std::max(0, mSelectionStylingFromLine);
        for (const int linkId : std::as_const(mPendingSelectionStyling)) {
            updateLinkCharacters(linkId, fromLine);
        }
        mPendingSelectionStyling.clear();
    }
    if (!selectionLinkOpen()) {
        mSelectionStylingFromLine = -1;
    }
}

int TBuffer::getLinkIndexAt(int line, int column) const
{
    // Validate line bounds
    if (line < 0 || line >= lineBuffer.size()) {
        return 0;
    }

    const auto& bufferLine = buffer.at(line);

    // Validate column bounds
    if (column < 0 || column >= static_cast<int>(bufferLine.size())) {
        return 0;
    }

    return bufferLine.at(column).linkIndex();
}

bool TBuffer::linkOpensItsMenu(const int linkIndex) const
{
    return mLinkStore.hasStyling(linkIndex) && mLinkStore.getStyling(linkIndex).actionScheme == Mudlet::HyperlinkStyling::ActionLocal
           && (mLinkStore.getLinksConst(linkIndex).size() > 1 || mLinkStore.getHintsConst(linkIndex).size() > mLinkStore.getLinksConst(linkIndex).size());
}

bool TBuffer::linkIsNote(const int linkIndex) const
{
    if (!mLinkStore.hasStyling(linkIndex)) {
        return false;
    }
    const Mudlet::HyperlinkStyling styling = mLinkStore.getStyling(linkIndex);
    using Action = Mudlet::HyperlinkStyling::VisibilitySettings::Action;
    const bool clickHides = styling.visibility.hasVisibilitySettings && (styling.visibility.action == Action::Conceal || styling.visibility.action == Action::RevealThenConceal);
    return styling.actionScheme == Mudlet::HyperlinkStyling::ActionLocal && !isSpoilerUnrevealed(linkIndex) && !styling.selection.hasSelectionSettings && !clickHides && !linkOpensItsMenu(linkIndex);
}

bool TBuffer::findNextLink(int fromLine, int fromColumn, int& outLine, int& outColumn, bool* wrapped) const
{
    if (buffer.empty()) {
        return false;
    }

    const int lineCount = static_cast<int>(buffer.size());
    if (fromLine < 0 || fromLine >= lineCount) {
        return false;
    }
    fromColumn = qBound(-1, fromColumn, static_cast<int>(buffer.at(fromLine).size()) - 1);

    if (wrapped) {
        *wrapped = false;
    }

    int currentLinkAtStart = getLinkIndexAt(fromLine, fromColumn);
    // A link's cells run on together, so a note's verdict is asked once for the run rather than for each cell
    int lastNote = 0;
    const auto stopsAt = [this, currentLinkAtStart, &lastNote](const int linkIdx) {
        if (linkIdx <= 0 || linkIdx == currentLinkAtStart || linkIdx == lastNote) {
            return false;
        }
        if (linkIsNote(linkIdx)) {
            lastNote = linkIdx;
            return false;
        }
        return true;
    };

    for (int line = fromLine; line < lineCount; ++line) {
        const auto& bufferLine = buffer.at(line);
        int startCol = (line == fromLine) ? fromColumn + 1 : 0;

        for (int col = startCol; col < static_cast<int>(bufferLine.size()); ++col) {
            int linkIdx = bufferLine.at(col).linkIndex();
            if (stopsAt(linkIdx)) {
                outLine = line;
                outColumn = col;
                return true;
            }
        }
    }

    // Wrap around: search from the beginning up to the starting position
    for (int line = 0; line <= fromLine; ++line) {
        const auto& bufferLine = buffer.at(line);
        int endCol = (line == fromLine) ? qMin(fromColumn + 1, static_cast<int>(bufferLine.size())) : static_cast<int>(bufferLine.size());

        for (int col = 0; col < endCol; ++col) {
            int linkIdx = bufferLine.at(col).linkIndex();
            if (stopsAt(linkIdx)) {
                outLine = line;
                outColumn = col;
                if (wrapped) {
                    *wrapped = true;
                }
                return true;
            }
        }
    }

    return false;
}

bool TBuffer::findPreviousLink(int fromLine, int fromColumn, int& outLine, int& outColumn, bool* wrapped) const
{
    if (buffer.empty()) {
        return false;
    }

    const int lineCount = static_cast<int>(buffer.size());
    if (fromLine < 0 || fromLine >= lineCount) {
        return false;
    }
    if (buffer.at(fromLine).empty()) {
        fromColumn = -1;
    } else {
        fromColumn = qBound(0, fromColumn, static_cast<int>(buffer.at(fromLine).size()) - 1);
    }

    if (wrapped) {
        *wrapped = false;
    }

    int currentLinkAtStart = getLinkIndexAt(fromLine, fromColumn);
    // A link's cells run on together, so a note's verdict is asked once for the run rather than for each cell
    int lastNote = 0;
    const auto stopsAt = [this, currentLinkAtStart, &lastNote](const int linkIdx) {
        if (linkIdx <= 0 || linkIdx == currentLinkAtStart || linkIdx == lastNote) {
            return false;
        }
        if (linkIsNote(linkIdx)) {
            lastNote = linkIdx;
            return false;
        }
        return true;
    };

    for (int line = fromLine; line >= 0; --line) {
        const auto& bufferLine = buffer.at(line);
        int startCol = (line == fromLine) ? fromColumn - 1 : static_cast<int>(bufferLine.size()) - 1;

        for (int col = startCol; col >= 0; --col) {
            int linkIdx = bufferLine.at(col).linkIndex();
            if (stopsAt(linkIdx)) {
                // Found a different link — now find its start (first column with this linkIdx on this line)
                int linkStart = col;
                while (linkStart > 0 && bufferLine.at(linkStart - 1).linkIndex() == linkIdx) {
                    --linkStart;
                }
                outLine = line;
                outColumn = linkStart;
                return true;
            }
        }
    }

    // Wrap around: search from the end back to the starting position
    for (int line = lineCount - 1; line >= fromLine; --line) {
        const auto& bufferLine = buffer.at(line);
        int startCol = (line == fromLine) ? qMin(fromColumn, static_cast<int>(bufferLine.size()) - 1) : static_cast<int>(bufferLine.size()) - 1;

        for (int col = startCol; col >= 0; --col) {
            int linkIdx = bufferLine.at(col).linkIndex();
            if (stopsAt(linkIdx)) {
                int linkStart = col;
                while (linkStart > 0 && bufferLine.at(linkStart - 1).linkIndex() == linkIdx) {
                    --linkStart;
                }
                outLine = line;
                outColumn = linkStart;
                if (wrapped) {
                    *wrapped = true;
                }
                return true;
            }
        }
    }

    return false;
}

QString TBuffer::getLinkTooltip(int linkIndex) const
{
    if (linkIndex <= 0) {
        return QString();
    }

    // When hints outnumber commands by one, the extra leading hint is the tooltip/title (not a menu item)
    const QStringList hints = mLinkStore.getHintsConst(linkIndex);
    const QStringList commands = mLinkStore.getLinksConst(linkIndex);
    if (hints.size() > commands.size() && !hints.isEmpty()) {
        return hints.first();
    }

    // If there's exactly one hint, use it
    if (hints.size() == 1 && !hints.first().isEmpty()) {
        return hints.first();
    }

    return QString();
}

TBuffer::LinkDrawing TBuffer::drawingFor(int linkIndex, const Mudlet::HyperlinkStyling::LinkState state) const
{
    return drawingOf(getEffectiveHyperlinkStyling(linkIndex, state));
}

TBuffer::LinkDrawing TBuffer::printDrawing(const int linkIndex) const
{
    Mudlet::HyperlinkStyling styling = mLinkStore.getStyling(linkIndex);
    // :link is a state, drawn with the rest by saveLinkLooks() once the line is committed
    styling.linkStyle = Mudlet::HyperlinkStyling::StateStyle();
    return drawingOf(resolvedStyling(std::move(styling), Mudlet::HyperlinkStyling::StateDefault));
}

TBuffer::LinkDrawing TBuffer::drawingOf(const Mudlet::HyperlinkStyling& styling)
{
    LinkDrawing drawing;
    if (!styling.hasCustomStyling) {
        return drawing;
    }
    if (styling.hasForegroundColor) {
        drawing.foreground = styling.foregroundColor.rgba();
        drawing.hasForeground = true;
    }
    if (styling.hasBackgroundColor) {
        drawing.background = styling.backgroundColor.rgba();
        drawing.hasBackground = true;
    }
    const auto name = [&drawing](const bool named, const bool on, const TChar::AttributeFlags flags) {
        if (named || on) {
            (on ? drawing.setFlags : drawing.clearedFlags) |= flags;
        }
    };
    name(styling.namesBold, styling.isBold, TChar::Bold | TChar::BoldAsked);
    name(styling.namesItalic, styling.isItalic, TChar::Italic);
    name(styling.namesOverline, styling.isOverlined, TChar::Overline);
    name(styling.namesStrikeOut, styling.isStrikeOut, TChar::StrikeOut);
    if (styling.namesUnderline || styling.isUnderlined) {
        drawing.clearedFlags |= TChar::Underline | TChar::UnderlineWavy | TChar::UnderlineDotted | TChar::UnderlineDashed;
        if (styling.isUnderlined) {
            drawing.setFlags |= TChar::Underline;
            switch (styling.underlineStyle) {
            case Mudlet::HyperlinkStyling::UnderlineWavy:
                drawing.setFlags |= TChar::UnderlineWavy;
                break;
            case Mudlet::HyperlinkStyling::UnderlineDotted:
                drawing.setFlags |= TChar::UnderlineDotted;
                break;
            case Mudlet::HyperlinkStyling::UnderlineDashed:
                drawing.setFlags |= TChar::UnderlineDashed;
                break;
            default:
                break;
            }
            drawing.clearedFlags &= ~drawing.setFlags;
        }
    }
    return drawing;
}

void TBuffer::applyDrawing(TChar& character, const LinkDrawing& drawing)
{
    if (drawing.hasForeground) {
        character.setForeground(QColor::fromRgba(drawing.foreground));
    }
    if (drawing.hasBackground) {
        character.setBackground(QColor::fromRgba(drawing.background));
    }
    character.setAttributes(drawing.clearedFlags, false);
    character.setAttributes(drawing.setFlags, true);
}

// What a color or flag no longer shows as drawn was changed by a script since, and is kept
TChar TBuffer::undrawn(const TChar& character, const TChar& printed, const LinkDrawing& drawing)
{
    TChar result = character;
    // The copy constructor deselects, but a redraw leaves the player's selection alone
    result.mFlags |= character.mFlags & TChar::Selected;
    if (drawing.hasForeground && character.foregroundRgba() == drawing.foreground) {
        result.setForeground(printed.foreground());
    }
    if (drawing.hasBackground && character.backgroundRgba() == drawing.background) {
        result.setBackground(printed.background());
    }
    const TChar::AttributeFlags drawn = drawing.setFlags | drawing.clearedFlags;
    const TChar::AttributeFlags stillDrawn = drawn & ~((character.mFlags ^ drawing.setFlags) & drawn);
    result.setAttributes(stillDrawn & ~printed.mFlags, false);
    result.setAttributes(stillDrawn & printed.mFlags, true);
    return result;
}

// Redraws the link's characters in its current state, but for those on a line still in a trigger pass
TChar::AttributeFlags TBuffer::linkFontFlags(const int linkIndex) const
{
    using Styling = Mudlet::HyperlinkStyling;
    TChar::AttributeFlags flags;
    for (const Styling::LinkState state :
         {Styling::StateDefault, Styling::StateVisited, Styling::StateHover, Styling::StateActive, Styling::StateFocus, Styling::StateFocusVisible, Styling::StateSelected, Styling::StateDisabled}) {
        flags |= drawingFor(linkIndex, state).setFlags;
    }
    return flags & (TChar::Bold | TChar::Italic);
}

void TBuffer::updateLinkCharacters(int linkIndex, int fromLine)
{
    if (linkIndex <= 0) {
        return;
    }
    drawLinkCharacters(linkIndex, drawingFor(linkIndex, getLinkState(linkIndex)), fromLine);
}

void TBuffer::drawLinkCharacters(const int linkIndex, const LinkDrawing& drawing, const int fromLine)
{
    auto lookIt = mLinkLooks.find(linkIndex);
    // A link Mudlet has never drawn over keeps exactly what the game sent
    if (lookIt == mLinkLooks.end() && drawing == LinkDrawing()) {
        return;
    }

    std::vector<TChar*> characters;
    for (auto lineNumber = static_cast<size_t>(std::max(0, fromLine)); lineNumber < buffer.size(); ++lineNumber) {
        TLineFormat& lineFormat = buffer[lineNumber];
        // Checked first so a line without the link stays stored as one TChar; a line still in a trigger pass has its
        // links' looks saved, and their state drawn, once the pass and the wrap are done with it
        if (triggerPassRunningOn(static_cast<int>(lineNumber)) || std::none_of(lineFormat.cbegin(), lineFormat.cend(), [linkIndex](const TChar& character) {
                return character.linkIndex() == linkIndex;
            })) {
            continue;
        }
        materialisePreTriggerPassLine(static_cast<int>(lineNumber));
        for (auto& tchar : lineFormat.expand()) {
            if (tchar.linkIndex() == linkIndex) {
                characters.push_back(&tchar);
            }
        }
    }
    // Concealed or gone, they keep the drawing they were last drawn with, which their look has to match when shown again
    if (characters.empty()) {
        return;
    }
    if (lookIt == mLinkLooks.end()) {
        lookIt = mLinkLooks.insert(linkIndex, LinkLook());
    }
    LinkLook& look = *lookIt;

    // Trimming takes the oldest lines, and new text lands at the end, so the last characters found are the last ones saved.
    // A link Mudlet did not print, such as a copy in another window or an MXP link, is saved before it is first drawn over.
    if (characters.size() > static_cast<size_t>(look.printed.size())) {
        QList<TChar> unsaved;
        for (size_t i = 0, missing = characters.size() - static_cast<size_t>(look.printed.size()); i < missing; ++i) {
            unsaved.append(*characters[i]);
        }
        look.printed = unsaved + look.printed;
    }
    const qsizetype firstPrinted = look.printed.size() - static_cast<qsizetype>(characters.size());
    for (size_t i = 0; i < characters.size(); ++i) {
        TChar& character = *characters[i];
        const qsizetype printedIndex = firstPrinted + static_cast<qsizetype>(i);
        character = undrawn(character, look.printed.at(printedIndex), look.drawing);
        look.printed[printedIndex] = character;
        applyDrawing(character, drawing);
    }
    look.drawing = drawing;

    if (mpModel) {
        emit mpModel->mNotifier.linkCharactersChanged();
    }
}

// The lines a committed line was wrapped into: each character of a link with a style, or already drawn over, has its
// look saved after those saved before it, and is drawn in the link's state
void TBuffer::saveLinkLooks(const int fromLine, const int toLine)
{
    struct Saving
    {
        LinkLook* look = nullptr;
        LinkDrawing drawing;
        LinkDrawing print;
    };
    QHash<int, Saving> saving;
    QSet<int> redraw;
    for (int y = fromLine; y <= toLine && y < static_cast<int>(buffer.size()); ++y) {
        TLineFormat& lineFormat = buffer[y];
        if (std::none_of(lineFormat.cbegin(), lineFormat.cend(), [](const TChar& character) {
                return character.linkIndex() > 0;
            })) {
            continue;
        }
        materialisePreTriggerPassLine(y);
        for (TChar& character : lineFormat.expand()) {
            const int id = character.linkIndex();
            if (id <= 0) {
                continue;
            }
            auto it = saving.find(id);
            if (it == saving.end()) {
                Saving link;
                if (mLinkStore.hasStyling(id) || mLinkLooks.contains(id)) {
                    link.look = &mLinkLooks[id];
                    const LinkDrawing now = drawingFor(id, getLinkState(id));
                    if (link.look->printed.isEmpty()) {
                        link.look->drawing = now;
                    } else if (link.look->drawing != now) {
                        // The state changed while the rest of a split link was on its way
                        redraw.insert(id);
                    }
                    link.drawing = link.look->drawing;
                    link.print = printDrawing(id);
                }
                it = saving.insert(id, link);
            }
            if (!it->look) {
                continue;
            }
            it->look->printed.append(character);
            // What a trigger changed from the printed look during its pass is the script's, as it is after a redraw
            LinkDrawing drawing = it->drawing;
            if (it->print.hasForeground && character.foregroundRgba() != it->print.foreground) {
                drawing.hasForeground = false;
            }
            if (it->print.hasBackground && character.backgroundRgba() != it->print.background) {
                drawing.hasBackground = false;
            }
            const TChar::AttributeFlags changed = (character.mFlags ^ it->print.setFlags) & (it->print.setFlags | it->print.clearedFlags);
            drawing.setFlags &= ~changed;
            drawing.clearedFlags &= ~changed;
            applyDrawing(character, drawing);
        }
    }
    for (const int id : std::as_const(redraw)) {
        updateLinkCharacters(id);
    }
}

// A link's saved looks line up with its characters counted from the end, so characters leaving a link take their
// saved looks with them, and the drawing back off; to < 0 is the end of the line
void TBuffer::forgetLooksOfRemovedCharacters(const int y, const int from, const int to)
{
    // Characters on a line still in a trigger pass have no saved looks yet
    if (mLinkLooks.isEmpty() || triggerPassRunningOn(y)) {
        return;
    }
    const TLineFormat& format = buffer[y];
    const int end = to < 0 ? static_cast<int>(format.size()) : std::min(to, static_cast<int>(format.size()));
    QHash<int, QList<int>> removed;
    for (int x = from; x < end; ++x) {
        if (const int id = format[x].linkIndex(); id && mLinkLooks.contains(id)) {
            removed[id].append(x);
        }
    }
    if (removed.isEmpty()) {
        return;
    }
    materialisePreTriggerPassLine(y);
    std::vector<TChar>& line = buffer[y].expand();
    for (auto it = removed.cbegin(); it != removed.cend(); ++it) {
        const int id = it.key();
        const QList<int>& columns = it.value();
        qsizetype after = 0;
        for (int x = end; x < static_cast<int>(line.size()); ++x) {
            after += line[x].linkIndex() == id;
        }
        for (auto lineNumber = static_cast<size_t>(y) + 1; lineNumber < buffer.size(); ++lineNumber) {
            if (triggerPassRunningOn(static_cast<int>(lineNumber))) {
                continue;
            }
            for (const TChar& character : buffer[lineNumber]) {
                after += character.linkIndex() == id;
            }
        }
        LinkLook& look = mLinkLooks[id];
        const qsizetype last = look.printed.size() - after;
        const qsizetype first = std::max<qsizetype>(0, last - columns.size());
        for (qsizetype i = first; i < last; ++i) {
            TChar& character = line[columns.at(columns.size() - (last - i))];
            character = undrawn(character, look.printed.at(i), look.drawing);
        }
        if (last > first) {
            look.printed.remove(first, last - first);
        }
    }
}

TChar TBuffer::restingCharacter(const TChar& character, const int line, const int column, QHash<int, LinkCopy>& links) const
{
    const int linkIndex = character.linkIndex();
    const auto lookIt = mLinkLooks.constFind(linkIndex);
    const auto state = getLinkState(linkIndex);
    // On a line still in a trigger pass only the print drawing is on, so the resting state goes straight over it
    const bool awaitingLook = triggerPassRunningOn(line);
    if (!awaitingLook
        && (lookIt == mLinkLooks.cend()
            || (state != Mudlet::HyperlinkStyling::StateHover && state != Mudlet::HyperlinkStyling::StateActive && state != Mudlet::HyperlinkStyling::StateFocus
                && state != Mudlet::HyperlinkStyling::StateFocusVisible))) {
        return character;
    }

    // Counted once for a link a copy holds, then counted down as the copy passes each of its characters
    auto copy = links.find(linkIndex);
    if (copy == links.end()) {
        LinkCopy link;
        link.resting = drawingFor(linkIndex, restingState(linkIndex));
        for (auto lineNumber = static_cast<size_t>(line); lineNumber < buffer.size(); ++lineNumber) {
            if (triggerPassRunningOn(static_cast<int>(lineNumber))) {
                continue;
            }
            const TLineFormat& lineFormat = buffer[lineNumber];
            for (auto it = lineFormat.cbegin() + (lineNumber == static_cast<size_t>(line) ? column : 0); it != lineFormat.cend(); ++it) {
                link.fromHere += it->linkIndex() == linkIndex;
            }
        }
        copy = links.insert(linkIndex, link);
    }
    if (awaitingLook) {
        TChar result = character;
        applyDrawing(result, copy->resting);
        return result;
    }
    const qsizetype printedIndex = lookIt->printed.size() - copy->fromHere--;
    if (printedIndex < 0) {
        return character;
    }

    TChar result = undrawn(character, lookIt->printed.at(printedIndex), lookIt->drawing);
    applyDrawing(result, copy->resting);
    return result;
}

bool TBuffer::markdownApplies() const
{
    if (mpHost.isNull() || !mpHost->mEnableMarkdown || mpParseConfig || !mParsingServerText) {
        return false;
    }
    TConsoleModel* pMainModel = mpHost->mainConsoleModelOrNull();
    return pMainModel && &pMainModel->buffer == this;
}

// What follows the 67: empty, or ";1", ";0", ";2" and then ";" and the parameters
void TBuffer::decodeMarkdownOSC(QStringView sequence)
{
    if (!markdownApplies() || !sequence.startsWith(u';')) {
        return;
    }
    if (!mpMarkdown) {
        mpMarkdown = std::make_unique<TMarkdown>();
    }
    TMarkdown& markdown = *mpMarkdown;
    sequence = sequence.mid(1);
    const qsizetype split = sequence.indexOf(u';');
    const QStringView command = split < 0 ? sequence : sequence.left(split);
    const QStringView parameters = split < 0 ? QStringView() : sequence.mid(split + 1);

    const auto validToken = [](QStringView token) {
        if (token.isEmpty()) {
            return false;
        }
        for (const QChar c : token) {
            if (!(c.isLetterOrNumber() && c.unicode() < 128) && c != u'_' && c != u'-') {
                return false;
            }
        }
        return true;
    };
    QString id;
    TMarkdownMark mark;
    bool haveMark = false;
    int check = 0;
    int uncheck = 0;
    TMarkdownTableHints hints;
    for (const QStringView parameter : parameters.tokenize(u':')) {
        const qsizetype equals = parameter.indexOf(u'=');
        if (equals <= 0) {
            continue;
        }
        const QStringView name = parameter.left(equals);
        const QStringView value = parameter.mid(equals + 1);
        if (!validToken(name) || !validToken(value)) {
            continue;
        }
        if (name == u"id" && value.size() <= 32) {
            id = value.toString();
        } else if (name == u"mark") {
            bool valid = false;
            const TMarkdownMark parsed = TMarkdownMark::parse(value, &valid);
            if (valid) {
                mark = parsed;
                haveMark = true;
            }
        } else if (name == u"check" || name == u"uncheck") {
            // A whole number from 1 to 9999, in digits only
            bool digits = true;
            for (const QChar c : value) {
                digits = digits && c >= u'0' && c <= u'9';
            }
            if (const int number = digits ? value.toInt() : 0; number >= 1 && number <= 9999) {
                (name == u"check" ? check : uncheck) = number;
            }
        } else {
            hints.set(name, value);
        }
    }

    // An on or off sequence part way through a line takes effect on the next one
    const bool lineUnderWay = !mMudLine.isEmpty();
    if (command == u"1") {
        // The line under way stays in the message it began in, and held lines are still to be committed in theirs
        markdown.mMessages.begin(id, mark, hints, (lineUnderWay && markdown.mLineInMarkdown) ? markdown.mLineMessage : 0, markdown.mOpenMessage);
        markdown.mOn = true;
        if (mpModel) {
            emit mpModel->mNotifier.markdownStarted();
        }
        if (!lineUnderWay) {
            endOpenMarkdownMessage();
            markdown.mLineInMarkdown = true;
            markdown.mLineMessage = markdown.mMessages.current();
        }
    } else if (command == u"0") {
        markdown.mOn = false;
        if (!lineUnderWay) {
            markdown.mLineInMarkdown = false;
            endOpenMarkdownMessage();
        }
    } else if (command == u"2") {
        const quint32 message = markdown.mMessages.named(id);
        if (!message) {
            return;
        }
        if (haveMark) {
            markdown.mMessages.change(id, mark);
            if (mpModel) {
                emit mpModel->mNotifier.markdownMarkChanged(message);
            }
        }
        if (check != uncheck) {
            for (const bool done : {true, false}) {
                const int row = setMarkdownTask(message, done ? check : uncheck, done);
                if (row >= 0 && mpModel) {
                    // The row's text changed where it stands: a view scrolled back, and the grid, which draws a new
                    // screen from its last one, draw only the rows they are told of
                    emit mpModel->mNotifier.linesChanged(row, row);
                    emit mpModel->mNotifier.markdownTaskChanged(row);
                }
            }
        }
    }
}

// The row whose box changed, or -1: no such task in the buffer, the task already as asked, or no box where the parser
// wrote one, which a script's rewrite or the loss of a wrapped task's first row leaves
int TBuffer::setMarkdownTask(const quint32 message, const int number, const bool done)
{
    if (number <= 0) {
        return -1;
    }
    for (int row = static_cast<int>(markdownBuffer.size()) - 1; row >= 0; --row) {
        TMarkdownBlock* pBlock = markdownBuffer.at(row) ? mpMarkdown->editableBlock(markdownBuffer.at(row)) : nullptr;
        if (!pBlock || pBlock->message != message || pBlock->taskNumber != number) {
            continue;
        }
        const TMarkdownBlock::Task wanted = done ? TMarkdownBlock::Task::Done : TMarkdownBlock::Task::Open;
        const QChar shown(done ? 0x2610 : 0x2611);
        const int column = markdownHeadIndent(row) + pBlock->contentStart - 2;
        if (pBlock->task == wanted || pBlock->contentStart < pBlock->textColumn || column < 0 || column >= lineBuffer.at(row).size() || lineBuffer.at(row).at(column) != shown) {
            return -1;
        }
        pBlock->task = wanted;
        lineBuffer[row][column] = QChar(done ? 0x2611 : 0x2610);
        return row;
    }
    return -1;
}

// Commits the line as Markdown, or the lines a Markdown message left open before it; true when the line is done
bool TBuffer::commitMarkdownLine(QString& line, TLineFormat& chars, const char ch)
{
    // The posting timer finding nothing to flush
    if (line.isEmpty() && ch == '\r') {
        return false;
    }
    TMarkdown& markdown = *mpMarkdown;
    if (!mpHost->mEnableMarkdown) {
        // Turned off: what is left open is committed, and only a new on sequence turns Markdown back on
        markdown.mOn = false;
        markdown.mLineInMarkdown = false;
    }
    const bool inMarkdown = markdown.mLineInMarkdown;
    const quint32 lineMessage = markdown.mLineMessage;
    markdown.mLineInMarkdown = markdown.mOn;
    markdown.mLineMessage = markdown.mMessages.current();

    if (!inMarkdown) {
        endOpenMarkdownMessage();
        return false;
    }
    if (markdown.mOpenMessage != lineMessage) {
        endOpenMarkdownMessage();
        // Held while open: a trigger deleting its lines as they come must not take its mark before its last line is in
        markdown.mMessages.hold(lineMessage);
    }
    markdown.mOpenMessage = lineMessage;
    // A prompt, and a line shown before the rest of it arrived, are shown as sent
    if (ch == '\xff' || ch == '\r') {
        commitMarkdownLines(markdown.mParser.addPrompt());
        return false;
    }
    markdown.mParser.setRuleWidth(std::clamp(mWrapAt - mWrapIndent, 3, 1000));
    markdown.mParser.setPlainFormat(TChar(mForeGroundColor, mBackGroundColor));
    markdown.mParser.setWideAmbiguous(mpHost->wideAmbiguousEAsianGlyphs());
    commitMarkdownLines(markdown.mParser.addLine(line, chars, lineMessage));
    // An off or on sequence part way through this line ended its message, now that the line is in it; unless game text
    // a trigger fed meanwhile opened another, which ended this one as it began
    if ((!markdown.mLineInMarkdown || markdown.mLineMessage != lineMessage) && markdown.mOpenMessage == lineMessage) {
        endOpenMarkdownMessage();
    } else if (markdown.mParser.holdsLines() && mpModel) {
        emit mpModel->mNotifier.serverWrapLineHeld();
    }
    return true;
}

void TBuffer::commitMarkdownLines(QList<TMarkdownLine>&& lines)
{
    const auto linksOn = [](const std::vector<TChar>& format) {
        QSet<int> ids;
        for (const TChar& character : format) {
            if (const int id = character.linkIndex()) {
                ids.insert(id);
            }
        }
        return ids;
    };
    // Rows the parser let go of are on no line until committed, and a trigger on an earlier one can sweep the link store
    QSet<quint32> messages;
    for (const TMarkdownLine& line : std::as_const(lines)) {
        for (const int id : linksOn(line.format)) {
            ++mMarkdownLinksToCommit[id];
        }
        messages.insert(line.block.message);
    }
    // A trigger on one row can delete it and end its message with fed text, before the rows after it are in
    for (const quint32 message : std::as_const(messages)) {
        mpMarkdown->mMessages.hold(message);
    }
    for (TMarkdownLine& line : lines) {
        for (const int id : linksOn(line.format)) {
            if (--mMarkdownLinksToCommit[id] <= 0) {
                mMarkdownLinksToCommit.remove(id);
            }
        }
        // commitLineData() drops it, so it takes no block with it
        if (line.text.isEmpty() && mpHost->mBlankLineBehaviour == Host::BlankLineBehaviour::Hide) {
            continue;
        }
        linkMarkdownLine(line);
        // This line's own: a trigger's nested commit places only those it makes
        QList<PlacedLink> placements = std::exchange(mMarkdownLinksToPlace, {});
        hideLinksKeptWhole(line.text, placements);
        const quint32 id = mpMarkdown->store(std::move(line.block));
        commitLineData(std::move(line.text), TLineFormat(std::move(line.format)), '\n', id);
        if (!placements.isEmpty()) {
            placeMarkdownLinks(std::move(placements));
        }
    }
    for (const quint32 message : std::as_const(messages)) {
        mpMarkdown->mMessages.release(message);
    }
}

void TBuffer::flushMarkdownHeldLines()
{
    if (mpMarkdown && mpMarkdown->mParser.holdsLines()) {
        commitMarkdownLines(mpMarkdown->mParser.flushHeld());
        // A row still waiting to be a header is looked at again until it has waited long enough to be shown as it is
        if (mpMarkdown->mParser.holdsLines() && mpModel) {
            emit mpModel->mNotifier.serverWrapLineHeld();
        }
    }
}

const TMarkdownBlock* TBuffer::markdownBlock(const int lineNumber) const
{
    if (!mpMarkdown || lineNumber < 0 || lineNumber >= markdownBuffer.size()) {
        return nullptr;
    }
    int line = lineNumber;
    while (line > 0 && markdownBuffer.at(line) == 0 && wrapsFromPreviousLine(line)) {
        --line;
    }
    return mpMarkdown->block(markdownBuffer.at(line));
}

bool TBuffer::markdownLineUnderWay() const
{
    return mpMarkdown && mParsingServerText && mpMarkdown->mLineInMarkdown && !mpHost.isNull() && mpHost->mEnableMarkdown;
}

// Rows from to to are going: a paragraph whose head stays has their text cut from its ranges, and one whose head goes
// but whose rows go on past them keeps its tag on its first surviving row
void TBuffer::retireMarkdownRows(const int from, const int to)
{
    const int next = to + 1;
    const bool nextContinues = next < markdownBuffer.size() && markdownBuffer.at(next) == 0 && wrapsFromPreviousLine(next);
    // The head of the paragraph the row after the range belongs to, and of the one the range starts in
    int nextHead = to;
    while (nextHead > 0 && markdownBuffer.at(nextHead) == 0 && wrapsFromPreviousLine(nextHead)) {
        --nextHead;
    }
    int head = from;
    while (head > 0 && markdownBuffer.at(head) == 0 && wrapsFromPreviousLine(head)) {
        --head;
    }
    if (head < from && markdownBuffer.at(head)) {
        // A paragraph whose head stays loses the rows in the range, and, if it goes on past them, its later text moves
        // up; if it ends in the range, everything from the range on goes
        if (TMarkdownBlock* pBlock = mpMarkdown->editableBlock(markdownBuffer.at(head))) {
            const bool goesOnPastTheRange = nextContinues && nextHead == head;
            const int cutFrom = markdownRowOffset(head, from) - wrapGapBefore(from);
            const int cutTo = goesOnPastTheRange ? markdownRowOffset(head, next) : std::numeric_limits<int>::max();
            editMarkdownRanges(*pBlock, cutFrom, cutTo, goesOnPastTheRange ? cutFrom + wrapGapBefore(next) - cutTo : 0);
        }
    }
    if (nextContinues && nextHead >= from && markdownBuffer.at(nextHead)) {
        // A paragraph whose head goes and whose rows go on past the range: the first row left becomes its head
        rebaseMarkdownBlock(markdownBuffer.at(nextHead), markdownHandOnDelta(nextHead, next));
        markdownBuffer[next] = std::exchange(markdownBuffer[nextHead], 0);
    }
    for (int row = from; row <= to; ++row) {
        if (const quint32 id = markdownBuffer.at(row)) {
            mpMarkdown->forget(id);
        }
    }
}

// How far a paragraph's offsets move when its head goes and row next becomes its head: where the character at that
// row's indent ends up, minus where it was, as the new head keeps the part of its indent markdownHeadIndent() does not
// count as wrapping's
int TBuffer::markdownHandOnDelta(const int head, const int next) const
{
    const int keptIndent = std::min(wrapGapBefore(next), wrapIndentWidth(next));
    return wrapIndentWidth(next) - keptIndent - markdownRowOffset(head, next);
}

int TBuffer::paragraphHead(const int row) const
{
    int head = row;
    while (head > 0 && markdownBuffer.value(head) == 0 && wrapsFromPreviousLine(head)) {
        --head;
    }
    return head;
}

int TBuffer::paragraphLast(const int row) const
{
    int last = paragraphHead(row);
    while (last + 1 < lineBuffer.size() && markdownBuffer.value(last + 1) == 0 && wrapsFromPreviousLine(last + 1)) {
        ++last;
    }
    return last;
}

// The paragraph's text as it was committed, before column wrapping split it into rows
QString TBuffer::markdownParagraphText(const int lineNumber) const
{
    int first = lineNumber;
    while (first > 0 && markdownBuffer.at(first) == 0 && wrapsFromPreviousLine(first)) {
        --first;
    }
    QString text = lineBuffer.at(first).mid(markdownHeadIndent(first));
    for (int row = first + 1; row < lineBuffer.size() && markdownBuffer.at(row) == 0 && wrapsFromPreviousLine(row); ++row) {
        text.append(QString(wrapGapBefore(row), QChar::Space));
        text.append(QStringView(lineBuffer.at(row)).mid(wrapIndentWidth(row)));
    }
    return text;
}

// The spaces column wrapping put in front of a paragraph's first row, which are not part of what was committed
int TBuffer::markdownHeadIndent(const int head) const
{
    return wrapsFromPreviousLine(head) ? 0 : std::min(wrapGapBefore(head), wrapIndentWidth(head));
}

// The id of a link a Markdown link makes, or 0 where an OSC 8 link to the same destination would be refused
int TBuffer::addMarkdownLink(const TMarkdownLink& link, Mudlet::HyperlinkStyling& styling)
{
    if (!mpHost->mEnableOSC8Hyperlinks || QUrl(link.destination).scheme().isEmpty() || link.destination.startsWith(qsl("preset:"))) {
        return 0;
    }
    // An OSC 8 link left open across this line keeps its own style and menu
    const Mudlet::HyperlinkStyling openLinkStyling = std::exchange(mCurrentHyperlinkStyling, {});
    const QStringList openLinkMenu = std::exchange(mCurrentHyperlinkMenu, {});
    QStringList command;
    QStringList hint;
    bool customTooltip = false;
    const bool accepted = hyperlinkActionsForUri(link.destination, command, hint, &customTooltip);
    styling = std::exchange(mCurrentHyperlinkStyling, openLinkStyling);
    mCurrentHyperlinkMenu = openLinkMenu;
    if (!accepted) {
        return 0;
    }
    // The title is the link's tooltip, ahead of the labels of any menu, unless its configuration gives one
    if (!link.title.isEmpty() && !customTooltip) {
        if (hint.isEmpty()) {
            hint = {UntrustedText::forAuthoredText(link.title)};
        } else {
            hint[0] = UntrustedText::forAuthoredText(link.title);
        }
    }
    const int id = addLinkToStore(command, hint);
    mMarkdownLinkLooks.remove(id);
    mLinkStore.setStyling(id, styling);
    mLinkOriginalBackgrounds[id] = mBackGroundColor;
    mHyperlinkUris.insert(id, link.destination);
    // As an OSC 8 link starts: in its selection group, and disabled over selected
    setLinkState(id, Mudlet::HyperlinkStyling::StateDefault);
    if (styling.selection.hasSelectionSettings && mpModel) {
        mpModel->mHyperlinkSelectionManager.setGroupExclusive(styling.selection.group, styling.selection.exclusive);
        mpModel->mHyperlinkSelectionManager.setSelected(styling.selection.group, styling.selection.value, styling.selection.selected);
        setLinkSelected(id, styling.selection.selected);
        if (styling.selection.selected) {
            setLinkState(id, Mudlet::HyperlinkStyling::StateSelected);
            mPendingSelectionStyling.insert(id);
        }
    }
    if (styling.selection.disabled) {
        setLinkState(id, Mudlet::HyperlinkStyling::StateDisabled);
    }
    return id;
}

// Gives the line's Markdown links their ids, and lists its OSC 8 links in its block beside them
void TBuffer::linkMarkdownLine(TMarkdownLine& line)
{
    const int markdownLinks = static_cast<int>(line.block.links.size());
    std::vector<bool> fromMarkdown(line.format.size(), false);
    for (int index = 0; index < markdownLinks; ++index) {
        const TMarkdownLink& link = line.block.links.at(index);
        Mudlet::HyperlinkStyling styling;
        const int id = addMarkdownLink(link, styling);
        // Drawn as the link's own style says, or, with none, underlined as Mudlet's other links are
        const LinkDrawing drawing = id ? printDrawing(id) : LinkDrawing();
        for (int column = link.start; column < link.start + link.length && static_cast<size_t>(column) < line.format.size(); ++column) {
            fromMarkdown[static_cast<size_t>(column)] = true;
            if (id) {
                TChar& character = line.format[static_cast<size_t>(column)];
                character.mLinkIndex = static_cast<quint16>(id);
                applyDrawing(character, drawing);
                if (!styling.hasCustomStyling) {
                    character.setAttributes(TChar::Underline, true);
                }
            }
        }
        if (id) {
            applyMarkdownLinkLooks(line.text, line.format, id, link.start, link.length, styling, true);
        }
    }
    QHash<int, int> runsOfLink;
    const int firstOsc8Link = static_cast<int>(line.block.links.size());
    for (size_t column = 0; column < line.format.size();) {
        const int id = line.format[column].linkIndex();
        if (!id || fromMarkdown[column]) {
            ++column;
            continue;
        }
        size_t end = column;
        while (end < line.format.size() && line.format[end].linkIndex() == id && !fromMarkdown[end]) {
            ++end;
        }
        line.block.links.append({static_cast<int>(column), static_cast<int>(end - column), mHyperlinkUris.value(id), {}});
        ++runsOfLink[id];
        column = end;
    }
    // A table's bars can split one link into several runs: each is masked, but the link is shown or hidden only when whole
    for (int index = firstOsc8Link; index < line.block.links.size(); ++index) {
        const TMarkdownLink& run = line.block.links.at(index);
        const int id = line.format[static_cast<size_t>(run.start)].linkIndex();
        if (const auto looks = mMarkdownLinkLooks.constFind(id); looks != mMarkdownLinkLooks.cend()) {
            const auto [styling, onOneLine] = looks.value();
            applyMarkdownLinkLooks(line.text, line.format, id, run.start, run.length, styling, onOneLine && runsOfLink.value(id) == 1);
        }
    }
    // A link that runs on to a row still to be committed keeps its looks for that row
    for (auto link = runsOfLink.cbegin(); link != runsOfLink.cend(); ++link) {
        if (!mMarkdownLinksToCommit.contains(link.key())) {
            mMarkdownLinkLooks.remove(link.key());
        }
    }
}

// A link's spoiler and visibility, applied as finaliseActiveHyperlink() applies an OSC 8 link's, but to the line as it is
// committed: its columns, and the row it lands on
void TBuffer::applyMarkdownLinkLooks(QString& text, const std::vector<TChar>& format, const int id, const int column, const int length, const Mudlet::HyperlinkStyling& styling, const bool onOneLine)
{
    if (styling.isSpoiler) {
        maskSpoilerText(id, text, format, column, length);
    }
    if (!styling.visibility.hasVisibilitySettings || !onOneLine || !mpModel || length <= 0) {
        return;
    }
    THyperlinkVisibilityManager& manager = mpModel->mHyperlinkVisibilityManager;
    const bool concealed = manager.registerHyperlink(id, 0, column, length, text.mid(column, length), styling);
    // Its row and column are known once the line is committed and wrapped, and only then is a link that starts hidden
    // hidden: a hidden link's spaces at a wrap would be dropped, and its text could never be shown again. Until then it
    // waits as a link on a line still to come, which a trigger deleting lines above it moves too.
    manager.trackAwaitingTheirLine(manager.takeLinks({id}));
    mMarkdownLinksToPlace.append({id, length, concealed && !styling.isSpoiler, column, text.mid(column, length)});
}

// The text of a link hidden as its line was committed, put back in the order its characters stand
void TBuffer::showMarkdownLinkText(const int head, const PlacedLink& link)
{
    qsizetype next = 0;
    for (int row = head; row < lineBuffer.size() && next < link.text.size() && (row == head || (markdownBuffer.at(row) == 0 && wrapsFromPreviousLine(row))); ++row) {
        const TLineFormat& format = buffer.at(static_cast<size_t>(row));
        const int indent = row == head ? markdownHeadIndent(row) : wrapIndentWidth(row);
        bool shown = false;
        for (int column = indent; column < static_cast<int>(format.size()) && next < link.text.size(); ++column) {
            if (format[static_cast<size_t>(column)].linkIndex() == link.id) {
                lineBuffer[row][column] = link.text.at(next++);
                shown = true;
            }
        }
        if (shown && mpModel) {
            emit mpModel->mNotifier.linesChanged(row, row);
        }
    }
}

// After commitLineData(): a link that wrapping left whole on one row is moved onto it, and hidden there if it starts
// hidden; one wrapping split across rows is no longer hidden or shown, as an OSC 8 link over more than one line is not
// A link that starts hidden is hidden before triggers and apps see its line, where the wrap the line is about to get
// leaves it whole on one row; one the wrap would split stays shown, as a wrap could drop a hidden label's spaces
void TBuffer::hideLinksKeptWhole(QString& text, QList<PlacedLink>& links)
{
    QString hidden = text;
    bool any = false;
    for (const PlacedLink& link : std::as_const(links)) {
        if (link.concealed) {
            hidden.replace(link.column, link.length, QString(link.length, QChar::Space));
            any = true;
        }
    }
    if (!any) {
        return;
    }
    const QList<WrapInfo> rows = getWrapInfo(hidden, true, false, mWrapAt, clampedWrapIndent(mWrapIndent, mWrapAt), clampedWrapIndent(mWrapHangingIndent, mWrapAt));
    for (PlacedLink& link : links) {
        const bool whole = rows.isEmpty() || std::any_of(rows.cbegin(), rows.cend(), [&link](const WrapInfo& row) {
                               return link.column >= row.firstChar && link.column + link.length <= row.lastChar;
                           });
        if (link.concealed && whole) {
            text.replace(link.column, link.length, QString(link.length, QChar::Space));
            link.hiddenEarly = true;
        }
    }
}

void TBuffer::placeMarkdownLinks(const QList<PlacedLink>& links)
{
    THyperlinkVisibilityManager* pManager = hyperlinkVisibilityManagerOrNull();
    if (!pManager) {
        return;
    }
    for (const PlacedLink& link : links) {
        const int head = pManager->lineOf(link.id);
        if (head < 0 || head >= lineBuffer.size()) {
            continue;
        }
        int runs = 0;
        int runRow = -1;
        int runColumn = -1;
        int runLength = 0;
        for (int row = head; row < lineBuffer.size() && (row == head || (markdownBuffer.at(row) == 0 && wrapsFromPreviousLine(row))); ++row) {
            const TLineFormat& format = buffer.at(static_cast<size_t>(row));
            // Wrapping copies a row's first character's format into the indent in front of it, link and all
            const int indent = row == head ? markdownHeadIndent(row) : wrapIndentWidth(row);
            for (int column = indent; column < static_cast<int>(format.size()); ++column) {
                if (format[static_cast<size_t>(column)].linkIndex() != link.id) {
                    continue;
                }
                int end = column;
                while (end < static_cast<int>(format.size()) && format[static_cast<size_t>(end)].linkIndex() == link.id) {
                    ++end;
                }
                ++runs;
                runRow = row;
                runColumn = column;
                runLength = end - column;
                column = end;
            }
        }
        if (runs != 1 || runLength != link.length) {
            pManager->takeLinks({link.id});
            // Shown after all, as a link wrapping split is not hidden
            if (link.hiddenEarly) {
                showMarkdownLinkText(head, link);
            }
            continue;
        }
        // One left shown as its line was committed stays shown, as triggers and apps have its text
        if (link.concealed && !link.hiddenEarly) {
            pManager->takeLinks({link.id});
            continue;
        }
        pManager->moveLink(link.id, runRow, runColumn);
        // The manager's state, not link.concealed: what the line's triggers did, as a prompt one feeds, can have shown it since
        if (pManager->isLinkConcealed(link.id)) {
            lineBuffer[runRow].replace(runColumn, runLength, QString(runLength, QChar::Space));
            if (mpModel) {
                emit mpModel->mNotifier.linesChanged(runRow, runRow);
            }
        }
    }
}

// Where the text of row, after its indent, starts in the paragraph whose first row is head
int TBuffer::markdownRowOffset(const int head, const int row) const
{
    int offset = static_cast<int>(lineBuffer.at(head).size()) - markdownHeadIndent(head);
    for (int between = head + 1; between < row; ++between) {
        offset += wrapGapBefore(between) + static_cast<int>(lineBuffer.at(between).size()) - wrapIndentWidth(between);
    }
    return offset + wrapGapBefore(row);
}

// The paragraph now starts -delta columns into its old text: offsets move by delta, links before the new start are
// dropped and cells are cut short
void TBuffer::rebaseMarkdownBlock(const quint32 id, const int delta)
{
    TMarkdownBlock* pBlock = mpMarkdown->editableBlock(id);
    if (!pBlock) {
        return;
    }
    pBlock->contentStart = std::max(0, pBlock->contentStart + delta);
    pBlock->firstRowGone = true;
    const auto moved = [delta](int& start, int& length) {
        const int end = start + length + delta;
        start = std::max(0, start + delta);
        length = std::max(0, end - start);
        return length > 0;
    };
    QList<TMarkdownCell> cells;
    for (TMarkdownCell cell : std::as_const(pBlock->cells)) {
        moved(cell.start, cell.length);
        cells.append(cell);
    }
    pBlock->cells = cells;
    QList<TMarkdownLink> links;
    for (TMarkdownLink link : std::as_const(pBlock->links)) {
        if (moved(link.start, link.length)) {
            links.append(link);
        }
    }
    pBlock->links = links;
}

// The preference was turned off: what is open is committed, and only a new on sequence turns Markdown back on
void TBuffer::endMarkdown()
{
    if (!mpMarkdown) {
        return;
    }
    mpMarkdown->mOn = false;
    mpMarkdown->mLineInMarkdown = false;
    endOpenMarkdownMessage();
    // A link Markdown carried past its line ends with Markdown
    if (mHyperlinkActive && mHyperlinkEnteredMarkdown) {
        finaliseActiveHyperlink();
    }
    mHyperlinkEnteredMarkdown = false;
}

// The looks of the links a line committed as sent carries, which waited for it to be read as Markdown
void TBuffer::applyWaitingLinkLooks(QString& text, const TLineFormat& chars)
{
    const std::vector<TChar> format = chars.toVector();
    for (size_t column = 0; column < format.size();) {
        const int id = format[column].linkIndex();
        size_t end = column + 1;
        while (end < format.size() && format[end].linkIndex() == id) {
            ++end;
        }
        if (const auto looks = mMarkdownLinkLooks.constFind(id); id && looks != mMarkdownLinkLooks.cend()) {
            const auto [styling, onOneLine] = looks.value();
            mMarkdownLinkLooks.erase(looks);
            applyMarkdownLinkLooks(text, format, id, static_cast<int>(column), static_cast<int>(end - column), styling, onOneLine);
        }
        column = end;
    }
}

// Commits what the open message still holds, then lets go of the hold it took when it opened
void TBuffer::endOpenMarkdownMessage()
{
    const quint32 message = std::exchange(mpMarkdown->mOpenMessage, 0);
    if (!message) {
        return;
    }
    commitMarkdownLines(mpMarkdown->mParser.endMessage());
    mpMarkdown->mMessages.release(message);
}

// Text was taken out of or put into row y at column x. An edit to a table line, or to the prefix the grid shows, leaves
// the paragraph untagged; any other moves its links with the text, and drops a link it cuts into.
void TBuffer::markdownLineEdited(const int y, const int x, const int removed, const int inserted)
{
    if (!mpMarkdown || y < 0 || y >= markdownBuffer.size() || (!removed && !inserted)) {
        return;
    }
    int head = y;
    while (head > 0 && markdownBuffer.at(head) == 0 && wrapsFromPreviousLine(head)) {
        --head;
    }
    const quint32 id = markdownBuffer.at(head);
    TMarkdownBlock* pBlock = id ? mpMarkdown->editableBlock(id) : nullptr;
    if (!pBlock) {
        return;
    }
    // An edit in the indent wrapping put in front of a row changes what the offsets count past, as one in the prefix does
    const int indent = head == y ? markdownHeadIndent(head) : wrapIndentWidth(y);
    const int at = (head == y ? 0 : markdownRowOffset(head, y)) + x - indent;
    const TMarkdownBlock::Kind kind = pBlock->kind;
    if (kind == TMarkdownBlock::Kind::TableHeader || kind == TMarkdownBlock::Kind::TableRow || kind == TMarkdownBlock::Kind::TableDelimiter || x < indent || at < pBlock->contentStart) {
        mpMarkdown->forget(id);
        markdownBuffer[head] = 0;
        return;
    }
    editMarkdownRanges(*pBlock, at, at + removed, inserted - removed);
}

// Ranges that end by cutFrom stay and those that start at cutTo or later move by delta; links cut into are dropped, and
// cells cut into end at cutFrom
void TBuffer::editMarkdownRanges(TMarkdownBlock& block, const int cutFrom, const int cutTo, const int delta)
{
    QList<TMarkdownLink> links;
    for (TMarkdownLink link : std::as_const(block.links)) {
        if (link.start + link.length <= cutFrom) {
            links.append(link);
        } else if (link.start >= cutTo) {
            link.start += delta;
            links.append(link);
        }
    }
    block.links = links;
    for (TMarkdownCell& cell : block.cells) {
        if (cell.start >= cutTo) {
            cell.start += delta;
        } else if (cell.start + cell.length > cutFrom) {
            cell.length = std::max(0, cutFrom - cell.start);
        }
    }
}

// A line as a screen reader announces it: a table row with its columns named, as "Item: sword, Qty: 1", a cell with no
// column name alone and an empty one not at all, and a table's header and delimiter rows not at all; characters a script
// silenced are left out
QString TBuffer::spokenLine(const int lineNumber) const
{
    const TMarkdownBlock* pBlock = markdownBlock(lineNumber);
    if (!pBlock || (pBlock->kind != TMarkdownBlock::Kind::TableRow && pBlock->kind != TMarkdownBlock::Kind::TableHeader && pBlock->kind != TMarkdownBlock::Kind::TableDelimiter)) {
        const QString lineText = lineBuffer.value(lineNumber);
        if (lineNumber < 0 || lineNumber >= static_cast<int>(buffer.size())) {
            return lineText;
        }
        // A task's box is said as its state: its shape tells a listener nothing
        const auto withTaskState = [&](const QString& spoken) {
            if (!pBlock || pBlock->task == TMarkdownBlock::Task::None || markdownBuffer.at(lineNumber) == 0) {
                return spoken;
            }
            const bool done = pBlock->task == TMarkdownBlock::Task::Done;
            const qsizetype box = spoken.indexOf(QChar(done ? 0x2611 : 0x2610));
            if (box < 0 || box >= markdownHeadIndent(lineNumber) + pBlock->contentStart) {
                return spoken;
            }
            const QString text = spoken.mid(box + 1).trimmed();
            if (done) {
                //: Read out by a screen reader for a task in a list from the game that is done. %1 is the task's text, such as "Feed the cat".
                return spoken.left(box) + QCoreApplication::translate("TBuffer", "checked, %1").arg(text);
            }
            //: Read out by a screen reader for a task in a list from the game that is not yet done. %1 is the task's text, such as "Feed the cat".
            return spoken.left(box) + QCoreApplication::translate("TBuffer", "not checked, %1").arg(text);
        };
        const TLineFormat& format = buffer.at(lineNumber);
        if (format.uniform() && format.size() >= static_cast<size_t>(lineText.size())) {
            return format.front().isSilenced() ? QString() : withTaskState(lineText);
        }
        QString spoken;
        const QStringView text(lineText);
        const auto formattedLength = std::min(lineText.size(), static_cast<qsizetype>(format.size()));
        auto attribute = format.cbegin();
        qsizetype audibleStart = 0;
        for (qsizetype column = 0; column < formattedLength; ++column, ++attribute) {
            if (attribute->isSilenced()) {
                if (column > audibleStart) {
                    spoken.append(text.sliced(audibleStart, column - audibleStart));
                }
                audibleStart = column + 1;
            }
        }
        spoken.append(text.sliced(audibleStart));
        return withTaskState(spoken);
    }
    // A wrapped row is heard once, at its first row
    if (pBlock->kind != TMarkdownBlock::Kind::TableRow || (markdownBuffer.at(lineNumber) == 0 && wrapsFromPreviousLine(lineNumber))) {
        return {};
    }
    int headerLine = -1;
    if (mSpokenHeaderTable == pBlock->table && mSpokenHeaderLineId - mLinesTrimmedTotal < lineNumber) {
        // A table's one header stays where it was found until trimmed, or a script deletes or inserts lines above it
        const qint64 cached = mSpokenHeaderLineId - mLinesTrimmedTotal;
        const TMarkdownBlock* pCached = cached >= 0 ? markdownBlock(static_cast<int>(cached)) : nullptr;
        if (pCached && pCached->kind == TMarkdownBlock::Kind::TableHeader && pCached->table == pBlock->table) {
            headerLine = static_cast<int>(cached);
        }
    }
    if (headerLine < 0) {
        // Rows a script edited carry no tag, so they are passed over rather than taken for the table's end
        for (int line = lineNumber - 1; line >= 0; --line) {
            const TMarkdownBlock* pAbove = markdownBlock(line);
            if (!pAbove) {
                continue;
            }
            if (pAbove->table != pBlock->table) {
                break;
            }
            if (pAbove->kind == TMarkdownBlock::Kind::TableHeader) {
                headerLine = line;
                mSpokenHeaderTable = pBlock->table;
                mSpokenHeaderLineId = line + mLinesTrimmedTotal;
                break;
            }
        }
    }
    // Which characters of a paragraph's text are silenced, laid out as markdownParagraphText() joins its wrapped rows
    const auto silencedIn = [this](const int head, const qsizetype length) {
        std::vector<bool> silenced;
        silenced.reserve(length);
        for (int column = markdownHeadIndent(head); column < lineBuffer.at(head).size(); ++column) {
            silenced.push_back(isCharacterSilenced(head, column));
        }
        for (int row = head + 1; row < lineBuffer.size() && markdownBuffer.at(row) == 0 && wrapsFromPreviousLine(row); ++row) {
            silenced.insert(silenced.end(), wrapGapBefore(row), false);
            for (int column = wrapIndentWidth(row); column < lineBuffer.at(row).size(); ++column) {
                silenced.push_back(isCharacterSilenced(row, column));
            }
        }
        return silenced;
    };
    const auto audible = [](const QString& text, const std::vector<bool>& silenced, const TMarkdownCell& cell) {
        QString heard;
        for (int position = cell.start; position < cell.start + cell.length && position < text.size(); ++position) {
            if (position >= static_cast<int>(silenced.size()) || !silenced[position]) {
                heard.append(text.at(position));
            }
        }
        return heard;
    };
    const TMarkdownBlock* pHeader = headerLine >= 0 ? markdownBlock(headerLine) : nullptr;
    const QString headerText = pHeader ? markdownParagraphText(headerLine) : QString();
    const std::vector<bool> headerSilenced = pHeader ? silencedIn(headerLine, headerText.size()) : std::vector<bool>();
    const QString rowText = markdownParagraphText(lineNumber);
    const std::vector<bool> silenced = silencedIn(lineNumber, rowText.size());
    // The first cell names the row, so no column name goes before it
    const bool rowHeaders = mpMarkdown && mpMarkdown->mMessages.tableHints(pBlock->message).rowHeaders;
    QStringList cells;
    for (int column = 0; column < pBlock->cells.size(); ++column) {
        const TMarkdownCell& cell = pBlock->cells.at(column);
        const QString value = audible(rowText, silenced, cell);
        // A cell a script silenced whole is left out, column name and all
        if (value.isEmpty() && cell.length > 0) {
            continue;
        }
        const QString name = pHeader && column < pHeader->cells.size() && !(rowHeaders && column == 0) ? audible(headerText, headerSilenced, pHeader->cells.at(column)) : QString();
        if (!name.isEmpty()) {
            //: How a screen reader hears one cell of a table row from the game: the column's name, then the cell's text
            cells.append(QObject::tr("%1: %2").arg(name, value));
        } else if (!value.isEmpty()) {
            cells.append(value);
        }
    }
    return cells.join(qsl(", "));
}

static void updateTrackedAnsiSgr(std::string_view params, QColor& fg, QColor& bg, bool& bold, bool& italic, bool& underline, bool& blink, const QPointer<Host>& host)
{
    std::vector<int> codes;
    size_t pos = 0;
    while (pos <= params.size()) {
        const size_t semi = params.find(';', pos);
        const std::string_view tok = (semi == std::string_view::npos) ? params.substr(pos) : params.substr(pos, semi - pos);
        int val = 0;
        for (char c : tok) {
            if (c >= '0' && c <= '9') {
                val = val * 10 + (c - '0');
            }
        }
        codes.push_back(val);
        if (semi == std::string_view::npos) {
            break;
        }
        pos = semi + 1;
    }
    for (size_t k = 0; k < codes.size(); ++k) {
        const int c = codes[k];
        if (c == 0) {
            fg = host ? host->mFgColor : QColor(192, 192, 192);
            bg = host ? host->mBgColor : QColor(0, 0, 0);
            bold = false;
            italic = false;
            underline = false;
            blink = false;
        } else if (c == 1) {
            bold = true;
        } else if (c == 3) {
            italic = true;
        } else if (c == 4) {
            underline = true;
        } else if (c == 5) {
            blink = true;
        } else if (c == 22) {
            bold = false;
        } else if (c == 23) {
            italic = false;
        } else if (c == 24) {
            underline = false;
        } else if (c == 25) {
            blink = false;
        } else if (c >= 30 && c <= 37 && host) {
            const QColor base[8] = {host->mBlack, host->mRed, host->mGreen, host->mYellow, host->mBlue, host->mMagenta, host->mCyan, host->mWhite};
            const QColor bright[8] = {host->mLightBlack, host->mLightRed, host->mLightGreen, host->mLightYellow, host->mLightBlue, host->mLightMagenta, host->mLightCyan, host->mLightWhite};
            fg = bold ? bright[c - 30] : base[c - 30];
        } else if (c == 38 && k + 2 < codes.size() && codes[k + 1] == 5) {
            const int idx = codes[k + 2];
            QColor col;
            if (idx >= 0 && idx < 16 && host) {
                const QColor b[8] = {host->mBlack, host->mRed, host->mGreen, host->mYellow, host->mBlue, host->mMagenta, host->mCyan, host->mWhite};
                const QColor br[8] = {host->mLightBlack, host->mLightRed, host->mLightGreen, host->mLightYellow, host->mLightBlue, host->mLightMagenta, host->mLightCyan, host->mLightWhite};
                col = (idx >= 8) ? br[idx - 8] : b[idx];
            } else if (idx >= 16 && idx <= 231) {
                const int v = idx - 16;
                col = QColor((v / 36) ? ((v / 36) * 40 + 55) : 0, ((v / 6) % 6) ? (((v / 6) % 6) * 40 + 55) : 0, (v % 6) ? ((v % 6) * 40 + 55) : 0);
            } else if (idx >= 232 && idx <= 255) {
                const int g = (idx - 232) * 10 + 8;
                col = QColor(g, g, g);
            }
            if (col.isValid()) {
                fg = col;
            }
            k += 2;
        } else if (c == 38 && k + 4 < codes.size() && codes[k + 1] == 2) {
            fg = QColor(codes[k + 2], codes[k + 3], codes[k + 4]);
            k += 4;
        } else if (c == 39) {
            fg = host ? host->mFgColor : QColor(192, 192, 192);
        } else if (c >= 40 && c <= 47 && host) {
            const QColor base[8] = {host->mBlack, host->mRed, host->mGreen, host->mYellow, host->mBlue, host->mMagenta, host->mCyan, host->mWhite};
            bg = base[c - 40];
        } else if (c == 48 && k + 2 < codes.size() && codes[k + 1] == 5) {
            const int idx = codes[k + 2];
            QColor col;
            if (idx >= 0 && idx < 16 && host) {
                const QColor b[8] = {host->mBlack, host->mRed, host->mGreen, host->mYellow, host->mBlue, host->mMagenta, host->mCyan, host->mWhite};
                const QColor br[8] = {host->mLightBlack, host->mLightRed, host->mLightGreen, host->mLightYellow, host->mLightBlue, host->mLightMagenta, host->mLightCyan, host->mLightWhite};
                col = (idx >= 8) ? br[idx - 8] : b[idx];
            } else if (idx >= 16 && idx <= 231) {
                const int v = idx - 16;
                col = QColor((v / 36) ? ((v / 36) * 40 + 55) : 0, ((v / 6) % 6) ? (((v / 6) % 6) * 40 + 55) : 0, (v % 6) ? ((v % 6) * 40 + 55) : 0);
            } else if (idx >= 232 && idx <= 255) {
                const int g = (idx - 232) * 10 + 8;
                col = QColor(g, g, g);
            }
            if (col.isValid()) {
                bg = col;
            }
            k += 2;
        } else if (c == 48 && k + 4 < codes.size() && codes[k + 1] == 2) {
            bg = QColor(codes[k + 2], codes[k + 3], codes[k + 4]);
            k += 4;
        } else if (c == 49) {
            bg = host ? host->mBgColor : QColor(0, 0, 0);
        }
    }
}

bool TBuffer::isInlineVisualTag(std::string_view code) const
{
    if (code.empty()) {
        return false;
    }
    return (!mCustomVisualCodes.reset.empty() && code == mCustomVisualCodes.reset) || (!mCustomVisualCodes.fg.empty() && code == mCustomVisualCodes.fg)
           || (!mCustomVisualCodes.bg.empty() && code == mCustomVisualCodes.bg) || (!mCustomVisualCodes.bold.empty() && code == mCustomVisualCodes.bold)
           || (!mCustomVisualCodes.italic.empty() && code == mCustomVisualCodes.italic) || (!mCustomVisualCodes.underline.empty() && code == mCustomVisualCodes.underline)
           || (!mCustomVisualCodes.blink.empty() && code == mCustomVisualCodes.blink) || (!mCustomVisualCodes.reset2.empty() && code == mCustomVisualCodes.reset2);
}

bool TBuffer::isCustomInlineCode(std::string_view code) const
{
    if (code.empty()) {
        return false;
    }
    for (const auto& entry : mCustomVisualCodes.inlineCodes) {
        if (entry == code) {
            return true;
        }
    }
    return false;
}

QString TBuffer::decodeCustomBytes(std::string_view raw) const
{
    if (raw.empty()) {
        return QString();
    }
    if (!mEncoding.isEmpty() && mEncoding.compare(QLatin1String("UTF-8"), Qt::CaseInsensitive) != 0) {
        if (mEncoding.compare(QLatin1String("ISO 8859-1"), Qt::CaseInsensitive) == 0 || mEncoding.compare(QLatin1String("ISO-8859-1"), Qt::CaseInsensitive) == 0
            || mEncoding.compare(QLatin1String("Latin1"), Qt::CaseInsensitive) == 0) {
            return QString::fromLatin1(raw.data(), static_cast<qsizetype>(raw.size()));
        }
        QStringDecoder decoder(mEncoding.constData());
        if (decoder.isValid()) {
            return decoder.decode(QByteArrayView(raw.data(), static_cast<qsizetype>(raw.size())));
        }
    }
    return QString::fromUtf8(raw.data(), static_cast<qsizetype>(raw.size()));
}

void TBuffer::applyCustomVisualOpen(std::string_view code, std::string_view arg, std::string& visibleOut)
{
    const bool isReset = (!mCustomVisualCodes.reset.empty() && code == mCustomVisualCodes.reset) || (!mCustomVisualCodes.reset2.empty() && code == mCustomVisualCodes.reset2);
    if (isReset) {
        mCustomStyleStack.clear();
        if (!mCustomEscapeStack.isEmpty()) {
            if (mCustomEscapeStack.last().body.size() + 2 <= scmMaxCustomBodyBytes) {
                mCustomEscapeStack.last().body.append("#r");
            }
        } else {
            visibleOut.append("\x1b[0m");
        }
        return;
    }

    if (mCustomStyleStack.isEmpty()) {
        mCustomStyleStack.append(CustomStyleState{mCustomTrackedFg, mCustomTrackedBg, true, true, mCustomTrackedBold, mCustomTrackedItalics, mCustomTrackedUnderline, mCustomTrackedBlink});
    }
    CustomStyleState next = mCustomStyleStack.last();

    if (!mCustomVisualCodes.fg.empty() && code == mCustomVisualCodes.fg) {
        const QString hex = QString::fromLatin1(arg.data(), static_cast<qsizetype>(arg.size())).left(6);
        const QColor parsed = QColor::fromString(QLatin1Char('#') + hex);
        if (parsed.isValid()) {
            next.hasFg = true;
            next.fgColor = parsed;
            if (!mCustomEscapeStack.isEmpty()) {
                if (mCustomEscapeStack.last().body.size() + 7 <= scmMaxCustomBodyBytes) {
                    mCustomEscapeStack.last().body.push_back('#');
                    mCustomEscapeStack.last().body.append(arg.substr(0, 6));
                }
            } else {
                visibleOut.append("\x1b[38;2;" + std::to_string(parsed.red()) + ";" + std::to_string(parsed.green()) + ";" + std::to_string(parsed.blue()) + "m");
            }
        }
    } else if (!mCustomVisualCodes.bg.empty() && code == mCustomVisualCodes.bg) {
        const QString hex = QString::fromLatin1(arg.data(), static_cast<qsizetype>(arg.size())).left(6);
        const QColor parsed = QColor::fromString(QLatin1Char('#') + hex);
        if (parsed.isValid()) {
            next.hasBg = true;
            next.bgColor = parsed;
            if (!mCustomEscapeStack.isEmpty()) {
                if (mCustomEscapeStack.last().body.size() + 8 <= scmMaxCustomBodyBytes) {
                    mCustomEscapeStack.last().body.append("#,");
                    mCustomEscapeStack.last().body.append(arg.substr(0, 6));
                }
            } else {
                visibleOut.append("\x1b[48;2;" + std::to_string(parsed.red()) + ";" + std::to_string(parsed.green()) + ";" + std::to_string(parsed.blue()) + "m");
            }
        }
    } else if (!mCustomVisualCodes.bold.empty() && code == mCustomVisualCodes.bold) {
        next.bold = true;
        if (mCustomEscapeStack.isEmpty()) {
            visibleOut.append("\x1b[1m");
        }
    } else if (!mCustomVisualCodes.italic.empty() && code == mCustomVisualCodes.italic) {
        next.italics = true;
        if (mCustomEscapeStack.isEmpty()) {
            visibleOut.append("\x1b[3m");
        }
    } else if (!mCustomVisualCodes.underline.empty() && code == mCustomVisualCodes.underline) {
        next.underline = true;
        if (mCustomEscapeStack.isEmpty()) {
            visibleOut.append("\x1b[4m");
        }
    } else if (!mCustomVisualCodes.blink.empty() && code == mCustomVisualCodes.blink) {
        next.blink = true;
        if (mCustomEscapeStack.isEmpty()) {
            visibleOut.append("\x1b[5m");
        }
    }

    if (mCustomStyleStack.size() < scmMaxCustomNestingDepth) {
        mCustomStyleStack.append(next);
    }
}

void TBuffer::applyCustomVisualClose(std::string_view code, std::string& visibleOut)
{
    const bool isReset = (!mCustomVisualCodes.reset.empty() && code == mCustomVisualCodes.reset) || (!mCustomVisualCodes.reset2.empty() && code == mCustomVisualCodes.reset2);
    if (isReset) {
        mCustomStyleStack.clear();
        if (!mCustomEscapeStack.isEmpty()) {
            if (mCustomEscapeStack.last().body.size() + 2 <= scmMaxCustomBodyBytes) {
                mCustomEscapeStack.last().body.append("#r");
            }
        } else {
            visibleOut.append("\x1b[0m");
        }
        return;
    }

    if (!mCustomStyleStack.isEmpty()) {
        mCustomStyleStack.removeLast();
    }

    if (!mCustomEscapeStack.isEmpty()) {
        if (!mCustomVisualCodes.fg.empty() && code == mCustomVisualCodes.fg) {
            if (mCustomStyleStack.size() <= 1 || !mCustomStyleStack.last().hasFg) {
                if (mCustomEscapeStack.last().body.size() + 2 <= scmMaxCustomBodyBytes) {
                    mCustomEscapeStack.last().body.append("#r");
                }
            } else {
                const QByteArray hex = mCustomStyleStack.last().fgColor.name(QColor::HexRgb).toLatin1();
                if (mCustomEscapeStack.last().body.size() + static_cast<size_t>(hex.size()) <= scmMaxCustomBodyBytes) {
                    mCustomEscapeStack.last().body.append(hex.constData(), static_cast<size_t>(hex.size()));
                }
            }
        } else if (!mCustomVisualCodes.bg.empty() && code == mCustomVisualCodes.bg) {
            if (mCustomStyleStack.size() <= 1 || !mCustomStyleStack.last().hasBg) {
                if (mCustomEscapeStack.last().body.size() + 3 <= scmMaxCustomBodyBytes) {
                    mCustomEscapeStack.last().body.append("#,r");
                }
            } else {
                const QByteArray hex = mCustomStyleStack.last().bgColor.name(QColor::HexRgb).toLatin1();
                const std::string tag = std::string("#,") + std::string(hex.constData() + 1, static_cast<size_t>(hex.size() - 1));
                if (mCustomEscapeStack.last().body.size() + tag.size() <= scmMaxCustomBodyBytes) {
                    mCustomEscapeStack.last().body.append(tag);
                }
            }
        }
        return;
    }

    if (!mCustomVisualCodes.fg.empty() && code == mCustomVisualCodes.fg) {
        if (!mCustomStyleStack.isEmpty() && mCustomStyleStack.last().hasFg && mCustomStyleStack.last().fgColor.isValid()) {
            const QColor& fg = mCustomStyleStack.last().fgColor;
            visibleOut.append("\x1b[38;2;" + std::to_string(fg.red()) + ";" + std::to_string(fg.green()) + ";" + std::to_string(fg.blue()) + "m");
        } else {
            visibleOut.append("\x1b[39m");
        }
    } else if (!mCustomVisualCodes.bg.empty() && code == mCustomVisualCodes.bg) {
        if (!mCustomStyleStack.isEmpty() && mCustomStyleStack.last().hasBg && mCustomStyleStack.last().bgColor.isValid()) {
            const QColor& bg = mCustomStyleStack.last().bgColor;
            visibleOut.append("\x1b[48;2;" + std::to_string(bg.red()) + ";" + std::to_string(bg.green()) + ";" + std::to_string(bg.blue()) + "m");
        } else {
            visibleOut.append("\x1b[49m");
        }
    } else if (!mCustomVisualCodes.bold.empty() && code == mCustomVisualCodes.bold) {
        if (mCustomStyleStack.isEmpty() || !mCustomStyleStack.last().bold) {
            visibleOut.append("\x1b[22m");
        }
    } else if (!mCustomVisualCodes.italic.empty() && code == mCustomVisualCodes.italic) {
        if (mCustomStyleStack.isEmpty() || !mCustomStyleStack.last().italics) {
            visibleOut.append("\x1b[23m");
        }
    } else if (!mCustomVisualCodes.underline.empty() && code == mCustomVisualCodes.underline) {
        if (mCustomStyleStack.isEmpty() || !mCustomStyleStack.last().underline) {
            visibleOut.append("\x1b[24m");
        }
    } else if (!mCustomVisualCodes.blink.empty() && code == mCustomVisualCodes.blink) {
        if (mCustomStyleStack.isEmpty() || !mCustomStyleStack.last().blink) {
            visibleOut.append("\x1b[25m");
        }
    }

    if (mCustomStyleStack.size() == 1) {
        mCustomStyleStack.clear();
    }
}

void TBuffer::resetCustomEscapeState()
{
    mCustomEscapeCarry.clear();
    mCustomHeaderBuffer.clear();
    mReadingCustomOpenHeader = false;
    mReadingCustomCloseHeader = false;
    mStrippingCustomCsi = false;
    mNextChunkEndsWithPromptMarker = false;
    mCustomTrackedInitialized = false;
    mCustomTrackedBold = false;
    mCustomTrackedItalics = false;
    mCustomTrackedUnderline = false;
    mCustomTrackedBlink = false;
    mCustomEscapeStack.clear();
    mCustomStyleStack.clear();
}

bool TBuffer::processCustomEscapeStream(std::string& incoming)
{
    const bool hasTrailingPromptMarker = std::exchange(mNextChunkEndsWithPromptMarker, false);
    if (!mpHost || !mpHost->hasCustomEscapeDelimiters()) {
        return false;
    }
    if (!mCustomTrackedInitialized) {
        mCustomTrackedFg = mpHost->mFgColor;
        mCustomTrackedBg = mpHost->mBgColor;
        mCustomTrackedInitialized = true;
    }
    bool strippedPromptMarker = false;
    if (hasTrailingPromptMarker && !incoming.empty() && incoming.back() == '\xff') {
        incoming.pop_back();
        strippedPromptMarker = true;
    }

    mCustomVisualCodes = mpHost->getCustomVisualCodes();

    const std::string openSeq = mpHost->getCustomEscapeOpen().toUtf8().toStdString();
    const std::string closeSeq = mpHost->getCustomEscapeClose().toUtf8().toStdString();
    const std::string argSep = mpHost->getCustomEscapeArgSep().toUtf8().toStdString();

    if (openSeq.empty() || closeSeq.empty()) {
        return false;
    }

    std::string stream;
    stream.reserve(mCustomEscapeCarry.size() + incoming.size());
    stream.append(mCustomEscapeCarry);
    stream.append(incoming);
    mCustomEscapeCarry.clear();

    std::string visibleOut;
    visibleOut.reserve(stream.size());

    const size_t maxDelimLen = std::max({openSeq.size(), closeSeq.size(), argSep.size()});
    const std::string_view sv(stream);
    size_t i = 0;
    const size_t n = sv.size();

    while (i < n) {
        if (mStrippingCustomCsi) {
            const char csiCh = sv[i++];
            if (csiCh == '\xff') {
                continue;
            }
            if (csiCh == '[' || (csiCh >= 0x20 && csiCh <= 0x3F)) {
                continue;
            }
            mStrippingCustomCsi = false;
            if (csiCh >= '@' && csiCh <= '~') {
                continue;
            }
            --i;
        }

        if (n - i < maxDelimLen) {
            const std::string_view tail = sv.substr(i);
            const bool isPrefix = openSeq.starts_with(tail) || closeSeq.starts_with(tail) || (!argSep.empty() && argSep.starts_with(tail));
            if (isPrefix) {
                mCustomEscapeCarry.assign(tail.data(), tail.size());
                break;
            }
        }

        if (sv.substr(i, openSeq.size()) == openSeq) {
            i += openSeq.size();
            mReadingCustomOpenHeader = true;
            mReadingCustomCloseHeader = false;
            mCustomHeaderBuffer.clear();
            continue;
        }

        if (mReadingCustomOpenHeader && !argSep.empty() && sv.substr(i, argSep.size()) == argSep) {
            i += argSep.size();
            const std::string code = mCustomHeaderBuffer.substr(0, 2);
            const std::string arg = mCustomHeaderBuffer.size() > 2 ? mCustomHeaderBuffer.substr(2) : std::string();
            mReadingCustomOpenHeader = false;
            mCustomHeaderBuffer.clear();

            if (isInlineVisualTag(code)) {
                applyCustomVisualOpen(code, arg, visibleOut);
            } else if (mCustomEscapeStack.size() < scmMaxCustomNestingDepth) {
                mCustomEscapeStack.append(CustomEscapeFrame{code, arg, std::string(), true});
            }
            continue;
        }

        if (sv.substr(i, closeSeq.size()) == closeSeq) {
            i += closeSeq.size();

            if (mReadingCustomOpenHeader) {
                const std::string code = mCustomHeaderBuffer.substr(0, 2);
                const std::string inlinePayload = mCustomHeaderBuffer.size() > 2 ? mCustomHeaderBuffer.substr(2) : std::string();
                mReadingCustomOpenHeader = false;
                mCustomHeaderBuffer.clear();

                if (isInlineVisualTag(code)) {
                    applyCustomVisualOpen(code, std::string_view(), visibleOut);
                    if (!inlinePayload.empty()) {
                        if (!mCustomEscapeStack.isEmpty()) {
                            if (mCustomEscapeStack.last().body.size() + inlinePayload.size() <= scmMaxCustomBodyBytes) {
                                mCustomEscapeStack.last().body.append(inlinePayload);
                            }
                        } else {
                            visibleOut.append(inlinePayload);
                        }
                    }
                } else if (mCustomEscapeStack.size() < scmMaxCustomNestingDepth) {
                    mCustomEscapeStack.append(CustomEscapeFrame{code, std::string(), inlinePayload, false});
                }
            }

            mReadingCustomCloseHeader = true;
            mCustomHeaderBuffer.clear();
            continue;
        }

        const char ch = sv[i++];

        if (mReadingCustomOpenHeader) {
            const bool isDataTag = (mCustomHeaderBuffer.size() >= 2 && !isInlineVisualTag(std::string_view(mCustomHeaderBuffer).substr(0, 2)));
            const size_t maxAllowed = isDataTag ? scmMaxCustomBodyBytes : scmMaxCustomHeaderBytes;
            if (mCustomHeaderBuffer.size() < maxAllowed) {
                mCustomHeaderBuffer.push_back(ch);
            } else {
                mReadingCustomOpenHeader = false;
                if (!mCustomEscapeStack.isEmpty()) {
                    if (mCustomEscapeStack.last().body.size() + mCustomHeaderBuffer.size() + 1 <= scmMaxCustomBodyBytes) {
                        mCustomEscapeStack.last().body.append(mCustomHeaderBuffer);
                        mCustomEscapeStack.last().body.push_back(ch);
                    }
                } else {
                    visibleOut.append(mCustomHeaderBuffer);
                    visibleOut.push_back(ch);
                }
                mCustomHeaderBuffer.clear();
            }
        } else if (mReadingCustomCloseHeader) {
            mCustomHeaderBuffer.push_back(ch);

            if (mCustomHeaderBuffer.size() == 2) {
                const std::string closeCode = mCustomHeaderBuffer;
                mReadingCustomCloseHeader = false;
                mCustomHeaderBuffer.clear();

                if (isInlineVisualTag(closeCode)) {
                    applyCustomVisualClose(closeCode, visibleOut);
                } else if (!mCustomEscapeStack.isEmpty() && mCustomEscapeStack.last().code == closeCode) {
                    CustomEscapeFrame completed = mCustomEscapeStack.takeLast();
                    emitCustomEscapeEvent(completed);

                    const bool isInlineText = isCustomInlineCode(completed.code);
                    if (!mCustomEscapeStack.isEmpty()) {
                        if (isInlineText && mCustomEscapeStack.last().body.size() + completed.body.size() <= scmMaxCustomBodyBytes) {
                            mCustomEscapeStack.last().body.append(completed.body);
                        }
                    } else if (isInlineText) {
                        visibleOut.append(completed.body);
                    }
                } else if (!mCustomEscapeStack.isEmpty()) {
                    if (mCustomEscapeStack.last().body.size() + closeSeq.size() + closeCode.size() <= scmMaxCustomBodyBytes) {
                        mCustomEscapeStack.last().body.append(closeSeq);
                        mCustomEscapeStack.last().body.append(closeCode);
                    }
                } else {
                    visibleOut.append(closeSeq);
                    visibleOut.append(closeCode);
                }
            }
        } else if (!mCustomEscapeStack.isEmpty()) {
            if (ch == '\x1b') {
                if (i < n && sv[i] == '[') {
                    ++i;
                    mStrippingCustomCsi = true;
                    while (i < n) {
                        const char csiCh = sv[i++];
                        if (csiCh >= '@' && csiCh <= '~') {
                            mStrippingCustomCsi = false;
                            break;
                        }
                    }
                } else if (i == n) {
                    mStrippingCustomCsi = true;
                }
            } else if (mCustomEscapeStack.last().body.size() < scmMaxCustomBodyBytes) {
                mCustomEscapeStack.last().body.push_back(ch);
            } else {
                CustomEscapeFrame overflowed = mCustomEscapeStack.takeLast();
                visibleOut.append(overflowed.body);
                visibleOut.push_back(ch);
            }
        } else {
            if (ch == '\x1b' && i < n && sv[i] == '[') {
                const size_t sgrStart = i + 1;
                size_t scan = sgrStart;
                while (scan < n && ((sv[scan] >= '0' && sv[scan] <= '9') || sv[scan] == ';')) {
                    ++scan;
                }
                if (scan < n && sv[scan] == 'm') {
                    updateTrackedAnsiSgr(
                            sv.substr(sgrStart, scan - sgrStart), mCustomTrackedFg, mCustomTrackedBg, mCustomTrackedBold, mCustomTrackedItalics, mCustomTrackedUnderline, mCustomTrackedBlink, mpHost);
                }
            }
            visibleOut.push_back(ch);
        }
    }

    incoming = std::move(visibleOut);
    return true;
}

void TBuffer::emitCustomEscapeEvent(const CustomEscapeFrame& frame)
{
    if (!mpHost) {
        return;
    }

    TEvent event{};
    event.mArgumentList << QStringLiteral("sysCustomEscapeReceived") << decodeCustomBytes(frame.code) << decodeCustomBytes(frame.arg) << decodeCustomBytes(frame.body);
    event.mArgumentTypeList = {ARGUMENT_TYPE_STRING, ARGUMENT_TYPE_STRING, ARGUMENT_TYPE_STRING, ARGUMENT_TYPE_STRING};
    mpHost->raiseEvent(event);
}
