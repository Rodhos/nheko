// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QTest>

#include "HtmlSanitizer.h"

class HtmlSanitizerTest : public QObject
{
    Q_OBJECT

private slots:
    void allowedTags_data();
    void allowedTags();
    void attributeAllowlist_data();
    void attributeAllowlist();
    void urlSchemes_data();
    void urlSchemes();
    void quotedTagDelimiters_data();
    void quotedTagDelimiters();
    void malformedAndDisallowed_data();
    void malformedAndDisallowed();
    void nhekoMarkup();
    void idempotence();
};

void
HtmlSanitizerTest::allowedTags_data()
{
    QTest::addColumn<QString>("input");
    QTest::addColumn<QString>("expected");

    QTest::newRow("basic") << QStringLiteral("<b>bold</b>") << QStringLiteral("<b>bold</b>");
    QTest::newRow("uppercase") << QStringLiteral("<SPAN>text</SPAN>")
                               << QStringLiteral("<span>text</span>");
    QTest::newRow("close-with-space")
      << QStringLiteral("<div>text</div >") << QStringLiteral("<div>text</div>");
    QTest::newRow("br") << QStringLiteral("<br>") << QStringLiteral("<br>");
    QTest::newRow("br-self-closing") << QStringLiteral("<br/>") << QStringLiteral("<br/>");
    QTest::newRow("br-self-closing-space") << QStringLiteral("<br />") << QStringLiteral("<br/>");
    QTest::newRow("hr-self-closing") << QStringLiteral("<hr />") << QStringLiteral("<hr/>");
    QTest::newRow("details") << QStringLiteral("<details><summary>t</summary>x</details>")
                             << QStringLiteral("<details><summary>t</summary>x</details>");
    QTest::newRow("text-entities")
      << QStringLiteral("a &amp; b < c") << QStringLiteral("a &amp; b &lt; c");
    QTest::newRow("non-tag-angle") << QStringLiteral("2 < 3 > 1") << QStringLiteral("2 &lt; 3 > 1");
}

void
HtmlSanitizerTest::allowedTags()
{
    QFETCH(QString, input);
    QFETCH(QString, expected);

    QCOMPARE(html::sanitize(input), expected);
}

void
HtmlSanitizerTest::attributeAllowlist_data()
{
    QTest::addColumn<QString>("input");
    QTest::addColumn<QString>("expected");

    QTest::newRow("span-drops-style-onclick")
      << QStringLiteral("<span style=\"color:red\" onclick=\"x()\" data-foo=\"bar\">t</span>")
      << QStringLiteral("<span>t</span>");
    QTest::newRow("p-drops-class")
      << QStringLiteral("<p class=\"x\">hi</p>") << QStringLiteral("<p>hi</p>");
    QTest::newRow("a-drops-target-name-style")
      << QStringLiteral("<a href=\"https://example.org\" target=\"_blank\" name=\"x\" "
                        "style=\"x\">x</a>")
      << QStringLiteral("<a href=\"https://example.org\">x</a>");
    QTest::newRow("img-allowlist")
      << QStringLiteral("<img src=\"mxc://x/y\" onerror=\"alert(1)\" style=\"width:1px\" "
                        "data-foo=\"bar\" width=\"10\" height=\"20\" alt=\"a&quot;b\" "
                        "title=\"x>y\">")
      << QStringLiteral("<img src=\"mxc://x/y\" width=\"10\" height=\"20\" alt=\"a&quot;b\" "
                        "title=\"x&gt;y\">");
    QTest::newRow("img-emoticon")
      << QStringLiteral("<img data-mx-emoticon height=\"32\" src=\"mxc://x/y\" alt=\"😀\" "
                        "title=\"😀\">")
      << QStringLiteral("<img data-mx-emoticon height=\"32\" src=\"mxc://x/y\" alt=\"😀\" "
                        "title=\"😀\">");
    QTest::newRow("img-emoticon-empty")
      << QStringLiteral("<img data-mx-emoticon=\"\">") << QStringLiteral("<img data-mx-emoticon>");
    QTest::newRow("font-allowlist")
      << QStringLiteral("<font color=\"#ff0000\" data-mx-color=\"#abc\" "
                        "data-mx-bg-color=\"red\" face=\"Fira Code\" size=\"4\" "
                        "style=\"position:fixed\">x</font>")
      << QStringLiteral("<font color=\"#ff0000\" data-mx-color=\"#abc\" "
                        "data-mx-bg-color=\"red\" face=\"Fira Code\" size=\"4\">x</font>");
    QTest::newRow("span-allowlist")
      << QStringLiteral("<span data-mx-spoiler=\"reason\" data-mx-color=\"#fff\" "
                        "data-mx-bg-color=\"#000\" id=\"x\">secret</span>")
      << QStringLiteral("<span data-mx-spoiler=\"reason\" data-mx-color=\"#fff\" "
                        "data-mx-bg-color=\"#000\">secret</span>");
    QTest::newRow("span-spoiler-bare") << QStringLiteral("<span data-mx-spoiler>x</span>")
                                       << QStringLiteral("<span data-mx-spoiler=\"\">x</span>");
    QTest::newRow("ol-start") << QStringLiteral("<ol start=\"-3\"><li>x</li></ol>")
                              << QStringLiteral("<ol start=\"-3\"><li>x</li></ol>");
    QTest::newRow("code-class") << QStringLiteral("<code class=\"language-c++\">x</code>")
                                << QStringLiteral("<code class=\"language-c++\">x</code>");
    QTest::newRow("code-bad-class")
      << QStringLiteral("<code class=\"evil\">x</code>") << QStringLiteral("<code>x</code>");
    QTest::newRow("invalid-width-height")
      << QStringLiteral("<img src=\"mxc://x/y\" width=\"100%;background:url(x)\" "
                        "height=\"abc\">")
      << QStringLiteral("<img src=\"mxc://x/y\">");
    QTest::newRow("invalid-colors")
      << QStringLiteral("<font color=\"#12345\">x</font>") << QStringLiteral("<font>x</font>");
    QTest::newRow("duplicate-attrs")
      << QStringLiteral("<a href=\"https://a.example\" href=\"javascript:alert(1)\">x</a>")
      << QStringLiteral("<a href=\"https://a.example\">x</a>");
    QTest::newRow("duplicate-first-invalid")
      << QStringLiteral("<a href=\"javascript:alert(1)\" href=\"https://a.example\">x</a>")
      << QStringLiteral("<a href=\"https://a.example\">x</a>");
    QTest::newRow("unquoted-attrs") << QStringLiteral("<img src=mxc://x/y height=32>")
                                    << QStringLiteral("<img src=\"mxc://x/y\" height=\"32\">");
    QTest::newRow("newline-between-attrs")
      << QStringLiteral("<a\nhref=\"https://example.org\">x</a>")
      << QStringLiteral("<a href=\"https://example.org\">x</a>");
    QTest::newRow("simple-quoted-attrs") << QStringLiteral("<font color='red'>x</font>")
                                         << QStringLiteral("<font color=\"red\">x</font>");
    QTest::newRow("del-drops-attrs")
      << QStringLiteral("<del style=\"x\" onclick=\"y\">x</del>") << QStringLiteral("<del>x</del>");
}

void
HtmlSanitizerTest::attributeAllowlist()
{
    QFETCH(QString, input);
    QFETCH(QString, expected);

    QCOMPARE(html::sanitize(input), expected);
}

void
HtmlSanitizerTest::urlSchemes_data()
{
    QTest::addColumn<QString>("input");
    QTest::addColumn<QString>("expected");

    QTest::newRow("http") << QStringLiteral("<a href=\"http://example.org\">x</a>")
                          << QStringLiteral("<a href=\"http://example.org\">x</a>");
    QTest::newRow("https") << QStringLiteral("<a href=\"https://example.org\">x</a>")
                           << QStringLiteral("<a href=\"https://example.org\">x</a>");
    QTest::newRow("mailto") << QStringLiteral("<a href=\"mailto:user@example.org\">x</a>")
                            << QStringLiteral("<a href=\"mailto:user@example.org\">x</a>");
    QTest::newRow("matrix") << QStringLiteral("<a href=\"matrix:u/foo:example.org\">x</a>")
                            << QStringLiteral("<a href=\"matrix:u/foo:example.org\">x</a>");
    QTest::newRow("javascript") << QStringLiteral("<a href=\"javascript:alert(1)\">x</a>")
                                << QStringLiteral("<a>x</a>");
    QTest::newRow("javascript-case")
      << QStringLiteral("<a href=\"JaVaScRiPt:alert(1)\">x</a>") << QStringLiteral("<a>x</a>");
    QTest::newRow("javascript-leading-space")
      << QStringLiteral("<a href=\" javascript:alert(1)\">x</a>") << QStringLiteral("<a>x</a>");
    QTest::newRow("javascript-entity")
      << QStringLiteral("<a href=\"javascript&#58;alert(1)\">x</a>") << QStringLiteral("<a>x</a>");
    QTest::newRow("javascript-colon-entity")
      << QStringLiteral("<a href=\"javascript&colon;alert(1)\">x</a>")
      << QStringLiteral("<a>x</a>");
    QTest::newRow("https-entity") << QStringLiteral("<a href=\"https&#58;//example.org\">x</a>")
                                  << QStringLiteral("<a href=\"https://example.org\">x</a>");
    QTest::newRow("data") << QStringLiteral("<a href=\"data:text/html,x\">x</a>")
                          << QStringLiteral("<a>x</a>");
    QTest::newRow("file") << QStringLiteral("<a href=\"file:///etc/passwd\">x</a>")
                          << QStringLiteral("<a>x</a>");
    QTest::newRow("href-control") << QStringLiteral("<a href=\"java\nscript:alert(1)\">x</a>")
                                  << QStringLiteral("<a>x</a>");
    QTest::newRow("href-space") << QStringLiteral("<a href=\"https://example.org/a b\">x</a>")
                                << QStringLiteral("<a>x</a>");
    QTest::newRow("href-amp-entity")
      << QStringLiteral("<a href=\"https://example.org/?a=1&amp;b=2\">x</a>")
      << QStringLiteral("<a href=\"https://example.org/?a=1&amp;b=2\">x</a>");
    QTest::newRow("img-https") << QStringLiteral("<img src=\"https://evil.example/x.png\">")
                               << QStringLiteral("<img>");
    QTest::newRow("img-data") << QStringLiteral("<img src=\"data:image/png;base64,AAAA\">")
                              << QStringLiteral("<img>");
    QTest::newRow("img-file") << QStringLiteral("<img src=\"file:///etc/passwd\">")
                              << QStringLiteral("<img>");
    QTest::newRow("img-space") << QStringLiteral("<img src=\"mxc://example.org/a b\">")
                               << QStringLiteral("<img>");
    QTest::newRow("img-mxc-missing-media")
      << QStringLiteral("<img src=\"mxc://example.org\">") << QStringLiteral("<img>");
    QTest::newRow("img-mxc-query")
      << QStringLiteral("<img src=\"mxc://example.org/abc?x=1\">") << QStringLiteral("<img>");
    QTest::newRow("img-mxc-fragment")
      << QStringLiteral("<img src=\"mxc://example.org/abc#frag\">") << QStringLiteral("<img>");
    QTest::newRow("img-mxc-dotdot")
      << QStringLiteral("<img src=\"mxc://example.org/..\">") << QStringLiteral("<img>");
    QTest::newRow("img-mxc-port")
      << QStringLiteral("<img src=\"mxc://example.org:8448/abc\">")
      << QStringLiteral("<img src=\"mxc://example.org:8448/abc\">");
}

void
HtmlSanitizerTest::urlSchemes()
{
    QFETCH(QString, input);
    QFETCH(QString, expected);

    QCOMPARE(html::sanitize(input), expected);
}

void
HtmlSanitizerTest::quotedTagDelimiters_data()
{
    QTest::addColumn<QString>("input");
    QTest::addColumn<QString>("expected");

    QTest::newRow("greater-than-in-double-quotes")
      << QStringLiteral("<img src=\"mxc://x/y\" title=\"x>y\">")
      << QStringLiteral("<img src=\"mxc://x/y\" title=\"x&gt;y\">");
    QTest::newRow("greater-than-in-single-quotes")
      << QStringLiteral("<span data-mx-spoiler='a>b'>x</span>")
      << QStringLiteral("<span data-mx-spoiler=\"a&gt;b\">x</span>");
    QTest::newRow("gt-ends-quoted-attr-before-script")
      << QStringLiteral("<a title=\">\"><script>x</script></a>")
      << QStringLiteral("<a>&lt;script&gt;x&lt;/script&gt;</a>");
    QTest::newRow("escaped-quotes-in-attr")
      << QStringLiteral("<img src=\"mxc://x/y\" alt=\"&quot;x&quot;\" title=\"&amp;\">")
      << QStringLiteral("<img src=\"mxc://x/y\" alt=\"&quot;x&quot;\" title=\"&amp;\">");
    QTest::newRow("less-than-in-attr")
      << QStringLiteral("<img src=\"mxc://x/y\" title=\"<b>\">")
      << QStringLiteral("<img src=\"mxc://x/y\" title=\"&lt;b&gt;\">");
}

void
HtmlSanitizerTest::quotedTagDelimiters()
{
    QFETCH(QString, input);
    QFETCH(QString, expected);

    QCOMPARE(html::sanitize(input), expected);
}

void
HtmlSanitizerTest::malformedAndDisallowed_data()
{
    QTest::addColumn<QString>("input");
    QTest::addColumn<QString>("expected");

    QTest::newRow("script-tag") << QStringLiteral("<script>alert(1)</script>")
                                << QStringLiteral("&lt;script&gt;alert(1)&lt;/script&gt;");
    QTest::newRow("style-tag") << QStringLiteral("<style>body{background:url(x)}</style>")
                               << QStringLiteral(
                                    "&lt;style&gt;body{background:url(x)}&lt;/style&gt;");
    QTest::newRow("svg-tag") << QStringLiteral("<svg onload=alert(1)>x</svg>")
                             << QStringLiteral("&lt;svg onload=alert(1)&gt;x&lt;/svg&gt;");
    QTest::newRow("iframe") << QStringLiteral("<iframe srcdoc=\"<script>x</script>\"></iframe>")
                            << QStringLiteral(
                                 "&lt;iframe srcdoc=&quot;&lt;script&gt;x&lt;/script&gt;"
                                 "&quot;&gt;&lt;/iframe&gt;");
    QTest::newRow("comment") << QStringLiteral("<!-- <script>x</script> -->")
                             << QStringLiteral("&lt;!-- &lt;script&gt;x&lt;/script&gt; --&gt;");
    QTest::newRow("doctype") << QStringLiteral("<!DOCTYPE html>")
                             << QStringLiteral("&lt;!DOCTYPE html&gt;");
    QTest::newRow("processing-instruction")
      << QStringLiteral("<?xml version=\"1.0\"?>")
      << QStringLiteral("&lt;?xml version=&quot;1.0&quot;?&gt;");
    QTest::newRow("unclosed-tag") << QStringLiteral("<img src=\"mxc://x/y\"")
                                  << QStringLiteral("&lt;img src=&quot;mxc://x/y&quot;");
    QTest::newRow("unclosed-quote") << QStringLiteral("<img src=\"mxc://x/y>")
                                    << QStringLiteral("&lt;img src=&quot;mxc://x/y&gt;");
    QTest::newRow("stray-angle") << QStringLiteral("<a href=\"https://example.org\">x<")
                                 << QStringLiteral("<a href=\"https://example.org\">x&lt;");
    QTest::newRow("nested-unknown-tag")
      << QStringLiteral("<outer><inner>x</inner></outer>")
      << QStringLiteral("&lt;outer&gt;&lt;inner&gt;x&lt;/inner&gt;"
                        "&lt;/outer&gt;");
}

void
HtmlSanitizerTest::malformedAndDisallowed()
{
    QFETCH(QString, input);
    QFETCH(QString, expected);

    QCOMPARE(html::sanitize(input), expected);
}

void
HtmlSanitizerTest::nhekoMarkup()
{
    QCOMPARE(html::sanitize(QStringLiteral("<font color=\"#ff00ff\">x</font>")),
             QStringLiteral("<font color=\"#ff00ff\">x</font>"));
    QCOMPARE(html::sanitize(QStringLiteral("<span data-mx-spoiler=\"reason\">secret</span>")),
             QStringLiteral("<span data-mx-spoiler=\"reason\">secret</span>"));
    QCOMPARE(html::sanitize(QStringLiteral(
               "<img data-mx-emoticon height=\"32\" src=\"mxc://example.org/emote\" alt=\"x\" "
               "title=\"x\">")),
             QStringLiteral("<img data-mx-emoticon height=\"32\" src=\"mxc://example.org/emote\" "
                            "alt=\"x\" title=\"x\">"));
    QCOMPARE(
      html::sanitize(QStringLiteral("<a href=\"https://example.org\">https://example.org</a>")),
      QStringLiteral("<a href=\"https://example.org\">https://example.org</a>"));
    QCOMPARE(html::sanitize(QStringLiteral("<ol start=\"2\"><li>x</li></ol>")),
             QStringLiteral("<ol start=\"2\"><li>x</li></ol>"));
    QCOMPARE(html::sanitize(QStringLiteral("<code class=\"language-cpp\">x</code>")),
             QStringLiteral("<code class=\"language-cpp\">x</code>"));
    QCOMPARE(html::sanitize(QStringLiteral("<del>x</del>")), QStringLiteral("<del>x</del>"));
}

void
HtmlSanitizerTest::idempotence()
{
    const QStringList inputs = {
      QStringLiteral("<a title=\">\"><script>x</script></a>"),
      QStringLiteral("<img src=\"mxc://x/y\" onerror=\"alert(1)\" title=\"x>y\">"),
      QStringLiteral("<span data-mx-spoiler=\"a>b\">x</span>"),
      QStringLiteral("<!-- <script>x</script> -->"),
      QStringLiteral("<!DOCTYPE html>"),
      QStringLiteral("<img src=\"mxc://x/y\""),
      QStringLiteral("<a href=\"https://example.org/?a=1&amp;b=2\">x</a>"),
      QStringLiteral("<font color=\"#ff00ff\" style=\"x\">x</font>"),
      QStringLiteral("<a href=\"javascript&#58;alert(1)\">x</a>"),
      QStringLiteral("<img data-mx-emoticon>"),
    };

    for (const auto &input : inputs) {
        const auto once = html::sanitize(input);
        QCOMPARE(html::sanitize(once), once);
    }
}

QTEST_MAIN(HtmlSanitizerTest)
#include "tst_htmlsanitizer.moc"
