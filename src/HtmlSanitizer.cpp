// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "HtmlSanitizer.h"

#include <array>

#include <QChar>
#include <QLatin1StringView>
#include <QSet>
#include <QStringView>
#include <QVector>

#include "MediaUrlUtils.h"

namespace {
bool
isAsciiAlpha(QChar c)
{
    const auto u = c.unicode();
    return (u >= 'A' && u <= 'Z') || (u >= 'a' && u <= 'z');
}

bool
isAsciiDigit(QChar c)
{
    const auto u = c.unicode();
    return u >= '0' && u <= '9';
}

bool
isHtmlWhitespace(QChar c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f';
}

bool
isHexDigit(QChar c)
{
    const auto u = c.unicode();
    return isAsciiDigit(c) || (u >= 'a' && u <= 'f') || (u >= 'A' && u <= 'F');
}

bool
isAsciiAlphaNumeric(QChar c)
{
    return isAsciiAlpha(c) || isAsciiDigit(c);
}

bool
isAllowedTag(QStringView tag)
{
    static constexpr std::array<QLatin1StringView, 39> allowedTags = {
      QLatin1StringView("font"),    QLatin1StringView("del"),     QLatin1StringView("h1"),
      QLatin1StringView("h2"),      QLatin1StringView("h3"),      QLatin1StringView("h4"),
      QLatin1StringView("h5"),      QLatin1StringView("h6"),      QLatin1StringView("blockquote"),
      QLatin1StringView("p"),       QLatin1StringView("a"),       QLatin1StringView("ul"),
      QLatin1StringView("ol"),      QLatin1StringView("sup"),     QLatin1StringView("sub"),
      QLatin1StringView("li"),      QLatin1StringView("b"),       QLatin1StringView("i"),
      QLatin1StringView("u"),       QLatin1StringView("strong"),  QLatin1StringView("em"),
      QLatin1StringView("s"),       QLatin1StringView("strike"),  QLatin1StringView("code"),
      QLatin1StringView("hr"),      QLatin1StringView("br"),      QLatin1StringView("div"),
      QLatin1StringView("table"),   QLatin1StringView("thead"),   QLatin1StringView("tbody"),
      QLatin1StringView("tr"),      QLatin1StringView("th"),      QLatin1StringView("td"),
      QLatin1StringView("caption"), QLatin1StringView("pre"),     QLatin1StringView("span"),
      QLatin1StringView("img"),     QLatin1StringView("details"), QLatin1StringView("summary"),
    };

    for (const auto allowed : allowedTags)
        if (tag == allowed)
            return true;
    return false;
}

bool
isVoidTag(QStringView tag)
{
    return tag == QLatin1StringView("br") || tag == QLatin1StringView("hr") ||
           tag == QLatin1StringView("img");
}

bool
isAllowedAttribute(QStringView tag, QStringView attr)
{
    if (tag == QLatin1StringView("a"))
        return attr == QLatin1StringView("href");

    if (tag == QLatin1StringView("img"))
        return attr == QLatin1StringView("src") || attr == QLatin1StringView("alt") ||
               attr == QLatin1StringView("title") || attr == QLatin1StringView("width") ||
               attr == QLatin1StringView("height") || attr == QLatin1StringView("data-mx-emoticon");

    if (tag == QLatin1StringView("font"))
        return attr == QLatin1StringView("color") || attr == QLatin1StringView("face") ||
               attr == QLatin1StringView("size") || attr == QLatin1StringView("data-mx-color") ||
               attr == QLatin1StringView("data-mx-bg-color");

    if (tag == QLatin1StringView("span"))
        return attr == QLatin1StringView("data-mx-spoiler") ||
               attr == QLatin1StringView("data-mx-color") ||
               attr == QLatin1StringView("data-mx-bg-color");

    if (tag == QLatin1StringView("ol"))
        return attr == QLatin1StringView("start");

    if (tag == QLatin1StringView("code"))
        return attr == QLatin1StringView("class");

    return false;
}

void
appendEscapedAttribute(QString &out, QStringView value)
{
    for (const auto c : value) {
        switch (c.unicode()) {
        case '&':
            out.append(QLatin1StringView("&amp;"));
            break;
        case '<':
            out.append(QLatin1StringView("&lt;"));
            break;
        case '>':
            out.append(QLatin1StringView("&gt;"));
            break;
        case '"':
            out.append(QLatin1StringView("&quot;"));
            break;
        default:
            out.append(c);
            break;
        }
    }
}

void
appendEscapedToken(QString &out, QStringView token)
{
    appendEscapedAttribute(out, token);
}

QString
decodeHtmlEntities(QStringView raw)
{
    QString out;
    out.reserve(raw.size());

    for (qsizetype i = 0; i < raw.size();) {
        if (raw[i] != '&') {
            out.append(raw[i]);
            i++;
            continue;
        }

        if (i + 2 < raw.size() && raw[i + 1] == '#') {
            qsizetype p = i + 2;
            bool isHex  = false;
            if (p < raw.size() && (raw[p] == 'x' || raw[p] == 'X')) {
                isHex = true;
                p++;
            }

            const auto digitsStart = p;
            uint codePoint         = 0;
            bool overflow          = false;
            while (p < raw.size() && (isHex ? isHexDigit(raw[p]) : isAsciiDigit(raw[p]))) {
                const auto digit = raw[p].unicode();
                uint value       = 0;
                if (digit >= '0' && digit <= '9')
                    value = static_cast<uint>(digit - '0');
                else if (digit >= 'a' && digit <= 'f')
                    value = static_cast<uint>(digit - 'a' + 10);
                else
                    value = static_cast<uint>(digit - 'A' + 10);

                if (codePoint > 0x10FFFF / 16)
                    overflow = true;
                else
                    codePoint = codePoint * (isHex ? 16 : 10) + value;
                p++;
            }

            if (p > digitsStart && p < raw.size() && raw[p] == ';' && !overflow && codePoint > 0 &&
                codePoint <= 0x10FFFF && !(codePoint >= 0xD800 && codePoint <= 0xDFFF)) {
                if (codePoint <= 0xFFFF) {
                    out.append(QChar(static_cast<char16_t>(codePoint)));
                } else {
                    const uint adjusted = codePoint - 0x10000;
                    out.append(QChar(static_cast<char16_t>(0xD800 + (adjusted >> 10))));
                    out.append(QChar(static_cast<char16_t>(0xDC00 + (adjusted & 0x3FF))));
                }
                i = p + 1;
                continue;
            }
        } else {
            struct NamedEntity
            {
                QLatin1StringView name;
                QChar value;
            };
            static constexpr std::array<NamedEntity, 6> entities = {{
              {QLatin1StringView("amp;"), QChar('&')},
              {QLatin1StringView("lt;"), QChar('<')},
              {QLatin1StringView("gt;"), QChar('>')},
              {QLatin1StringView("quot;"), QChar('"')},
              {QLatin1StringView("apos;"), QChar('\'')},
              {QLatin1StringView("colon;"), QChar(':')},
            }};

            bool decoded = false;
            for (const auto &entity : entities) {
                if (raw.mid(i + 1).startsWith(entity.name)) {
                    out.append(entity.value);
                    i += 1 + entity.name.size();
                    decoded = true;
                    break;
                }
            }
            if (decoded)
                continue;
        }

        out.append('&');
        i++;
    }

    return out;
}

bool
containsControlOrWhitespace(QStringView value)
{
    for (const auto c : value) {
        const auto u = c.unicode();
        if (u <= 0x20 || u == 0x7f)
            return true;
    }
    return false;
}

bool
normalizeHref(QString value, QString &out)
{
    const auto trimmed = QStringView(value).trimmed();
    if (trimmed.isEmpty() || containsControlOrWhitespace(trimmed))
        return false;

    const auto colon = trimmed.indexOf(':');
    if (colon <= 0)
        return false;

    const auto scheme = trimmed.left(colon).toString().toLower();
    if (scheme != QLatin1StringView("http") && scheme != QLatin1StringView("https") &&
        scheme != QLatin1StringView("mailto") && scheme != QLatin1StringView("matrix"))
        return false;

    out = trimmed.toString();
    return true;
}

bool
normalizeMxcSrc(QString value, QString &out)
{
    const auto trimmed = QStringView(value).trimmed();
    if (trimmed.isEmpty() || containsControlOrWhitespace(trimmed))
        return false;

    const auto uri = trimmed.toString();
    if (!media_url::isValidMxcUri(uri))
        return false;

    out = uri;
    return true;
}

bool
isValidColor(QStringView value)
{
    if (value.isEmpty())
        return false;

    if (value.startsWith('#')) {
        const auto size = value.size();
        if (size != 4 && size != 5 && size != 7 && size != 9)
            return false;
        for (qsizetype i = 1; i < size; ++i)
            if (!isHexDigit(value[i]))
                return false;
        return true;
    }

    if (value.size() > 32)
        return false;
    for (const auto c : value)
        if (!isAsciiAlpha(c))
            return false;
    return true;
}

bool
isValidFontSize(QStringView value)
{
    if (value.isEmpty() || value.size() > 3)
        return false;

    qsizetype i = 0;
    if (value[0] == '+' || value[0] == '-')
        i++;
    if (i == value.size())
        return false;
    for (; i < value.size(); ++i)
        if (!isAsciiDigit(value[i]))
            return false;
    return true;
}

bool
isValidDigits(QStringView value, bool allowSign, qsizetype maxLength)
{
    if (value.isEmpty() || value.size() > maxLength)
        return false;

    qsizetype i = 0;
    if (allowSign && (value[0] == '+' || value[0] == '-'))
        i++;
    if (i == value.size())
        return false;
    for (; i < value.size(); ++i)
        if (!isAsciiDigit(value[i]))
            return false;
    return true;
}

bool
isValidLanguageClass(QStringView value)
{
    constexpr QLatin1StringView prefix("language-");
    if (!value.startsWith(prefix) || value.size() == prefix.size() || value.size() > 64)
        return false;

    for (qsizetype i = prefix.size(); i < value.size(); ++i) {
        const auto c = value[i];
        if (!isAsciiAlphaNumeric(c) && c != '-' && c != '_' && c != '+' && c != '.' && c != '#')
            return false;
    }
    return true;
}

struct ParsedAttribute
{
    QString name;
    QString value;
    bool hasValue = false;
};

struct ParsedTag
{
    QString name;
    QVector<ParsedAttribute> attributes;
    bool closing     = false;
    bool selfClosing = false;
    qsizetype end    = 0;
};

enum class ParseResult
{
    Closed,
    Unterminated,
};

ParseResult
parseTag(QStringView input, qsizetype start, ParsedTag &tag)
{
    const auto size = input.size();
    qsizetype p     = start + 1;

    if (p < size && input[p] == '/') {
        tag.closing = true;
        p++;
    }

    const auto nameStart = p;
    while (p < size && !isHtmlWhitespace(input[p]) && input[p] != '/' && input[p] != '>')
        p++;
    tag.name = input.mid(nameStart, p - nameStart).toString().toLower();

    while (p < size) {
        while (p < size && isHtmlWhitespace(input[p]))
            p++;
        if (p >= size)
            return ParseResult::Unterminated;

        if (input[p] == '>') {
            p++;
            tag.end = p;
            return ParseResult::Closed;
        }

        if (input[p] == '/') {
            if (p + 1 < size && input[p + 1] == '>') {
                tag.selfClosing = true;
                p += 2;
                tag.end = p;
                return ParseResult::Closed;
            }
            p++;
            continue;
        }

        const auto attrNameStart = p;
        while (p < size && !isHtmlWhitespace(input[p]) && input[p] != '=' && input[p] != '/' &&
               input[p] != '>')
            p++;
        if (p == attrNameStart) {
            p++;
            continue;
        }

        ParsedAttribute attr;
        attr.name = input.mid(attrNameStart, p - attrNameStart).toString().toLower();

        while (p < size && isHtmlWhitespace(input[p]))
            p++;

        if (p < size && input[p] == '=') {
            attr.hasValue = true;
            p++;
            while (p < size && isHtmlWhitespace(input[p]))
                p++;
            if (p >= size)
                return ParseResult::Unterminated;

            if (input[p] == '"' || input[p] == '\'') {
                const auto quote    = input[p];
                const auto valStart = ++p;
                while (p < size && input[p] != quote)
                    p++;
                if (p >= size)
                    return ParseResult::Unterminated;
                attr.value = input.mid(valStart, p - valStart).toString();
                p++;
            } else {
                const auto valStart = p;
                while (p < size && !isHtmlWhitespace(input[p]) && input[p] != '>')
                    p++;
                attr.value = input.mid(valStart, p - valStart).toString();
            }
        }

        tag.attributes.append(std::move(attr));
    }

    return ParseResult::Unterminated;
}

bool
normalizeAttribute(QStringView tag, const ParsedAttribute &attr, bool &isBoolean, QString &out)
{
    isBoolean = false;

    if (tag == QLatin1StringView("img") && attr.name == QLatin1StringView("data-mx-emoticon")) {
        isBoolean = true;
        return true;
    }

    const auto decoded = decodeHtmlEntities(attr.value);

    if (tag == QLatin1StringView("a") && attr.name == QLatin1StringView("href"))
        return normalizeHref(decoded, out);

    if (tag == QLatin1StringView("img")) {
        if (attr.name == QLatin1StringView("src"))
            return normalizeMxcSrc(decoded, out);
        if (attr.name == QLatin1StringView("width") || attr.name == QLatin1StringView("height")) {
            if (!isValidDigits(decoded, false, 6))
                return false;
            out = decoded;
            return true;
        }
        if (attr.name == QLatin1StringView("alt") || attr.name == QLatin1StringView("title")) {
            out = decoded;
            return true;
        }
    }

    if (tag == QLatin1StringView("font")) {
        if (attr.name == QLatin1StringView("color") ||
            attr.name == QLatin1StringView("data-mx-color") ||
            attr.name == QLatin1StringView("data-mx-bg-color")) {
            if (!isValidColor(decoded))
                return false;
            out = decoded;
            return true;
        }
        if (attr.name == QLatin1StringView("face")) {
            out = decoded;
            return true;
        }
        if (attr.name == QLatin1StringView("size")) {
            if (!isValidFontSize(decoded))
                return false;
            out = decoded;
            return true;
        }
    }

    if (tag == QLatin1StringView("span")) {
        if (attr.name == QLatin1StringView("data-mx-spoiler")) {
            out = decoded;
            return true;
        }
        if (attr.name == QLatin1StringView("data-mx-color") ||
            attr.name == QLatin1StringView("data-mx-bg-color")) {
            if (!isValidColor(decoded))
                return false;
            out = decoded;
            return true;
        }
    }

    if (tag == QLatin1StringView("ol") && attr.name == QLatin1StringView("start")) {
        if (!isValidDigits(decoded, true, 6))
            return false;
        out = decoded;
        return true;
    }

    if (tag == QLatin1StringView("code") && attr.name == QLatin1StringView("class")) {
        if (!isValidLanguageClass(decoded))
            return false;
        out = decoded;
        return true;
    }

    return false;
}

void
serializeTag(QString &out, const ParsedTag &tag)
{
    out.append('<');
    if (tag.closing) {
        out.append('/');
        out.append(tag.name);
        out.append('>');
        return;
    }

    out.append(tag.name);

    QSet<QString> seen;
    for (const auto &attr : tag.attributes) {
        if (!isAllowedAttribute(tag.name, attr.name) || seen.contains(attr.name))
            continue;

        bool isBoolean = false;
        QString normalized;
        if (!normalizeAttribute(tag.name, attr, isBoolean, normalized))
            continue;

        seen.insert(attr.name);

        out.append(' ');
        out.append(attr.name);
        if (!isBoolean) {
            out.append(QLatin1StringView("=\""));
            appendEscapedAttribute(out, normalized);
            out.append('"');
        }
    }

    if (tag.selfClosing && isVoidTag(tag.name))
        out.append('/');
    out.append('>');
}
}

QString
html::sanitize(const QString &raw)
{
    QString out;
    out.reserve(raw.size());

    const QStringView input(raw);
    const auto size = input.size();
    qsizetype pos   = 0;

    while (pos < size) {
        const auto tagStart = input.indexOf('<', pos);
        if (tagStart == -1) {
            out.append(input.mid(pos));
            break;
        }

        out.append(input.mid(pos, tagStart - pos));

        if (tagStart + 1 >= size) {
            out.append(QLatin1StringView("&lt;"));
            pos = size;
            break;
        }

        if (input.mid(tagStart).startsWith(QLatin1StringView("<!--"))) {
            const auto commentEnd = input.indexOf(QLatin1StringView("-->"), tagStart + 4);
            const auto end        = commentEnd == -1 ? size : commentEnd + 3;
            appendEscapedToken(out, input.mid(tagStart, end - tagStart));
            pos = end;
            continue;
        }

        if (input[tagStart + 1] == '!' || input[tagStart + 1] == '?') {
            const auto declarationEnd = input.indexOf('>', tagStart + 2);
            const auto end            = declarationEnd == -1 ? size : declarationEnd + 1;
            appendEscapedToken(out, input.mid(tagStart, end - tagStart));
            pos = end;
            continue;
        }

        const bool closing   = input[tagStart + 1] == '/';
        const auto nameStart = tagStart + (closing ? 2 : 1);

        if (nameStart < size && isAsciiAlpha(input[nameStart])) {
            ParsedTag tag;
            const auto result = parseTag(input, tagStart, tag);
            if (result == ParseResult::Unterminated) {
                appendEscapedToken(out, input.mid(tagStart));
                pos = size;
                break;
            }

            if (!isAllowedTag(tag.name)) {
                appendEscapedToken(out, input.mid(tagStart, tag.end - tagStart));
            } else {
                serializeTag(out, tag);
            }
            pos = tag.end;
            continue;
        }

        out.append(QLatin1StringView("&lt;"));
        pos = tagStart + 1;
    }

    return out;
}
