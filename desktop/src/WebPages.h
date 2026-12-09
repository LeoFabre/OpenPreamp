// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// desktop/src/WebPages.h — the one local page of the WebView window (story 7-11, spec D3): shown while the
// bridge starts and when it cannot, before the web app itself is reachable. A string in the binary, no
// file: it must work precisely when nothing else does.
#include "DubplexFont.h"   // the wordmark face, the same Univox Dubplex the web app uses
#include <string>

namespace nxdesk::web
{
inline std::string escapeHtml (const std::string& s)
{
    std::string o;
    o.reserve (s.size());
    for (char c : s)
    {
        switch (c)
        {
            case '&': o += "&amp;"; break;
            case '<': o += "&lt;"; break;
            case '>': o += "&gt;"; break;
            case '"': o += "&quot;"; break;
            default:  o += c;
        }
    }
    return o;
}

inline std::string base64 (const unsigned char* p, std::size_t n)
{
    static const char* k = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string o;
    o.reserve ((n + 2) / 3 * 4);
    for (std::size_t i = 0; i < n; i += 3)
    {
        const unsigned v = (unsigned) p[i] << 16 | (i + 1 < n ? (unsigned) p[i + 1] << 8 : 0u) | (i + 2 < n ? p[i + 2] : 0u);
        o += k[v >> 18 & 63];
        o += k[v >> 12 & 63];
        o += i + 1 < n ? k[v >> 6 & 63] : '=';
        o += i + 2 < n ? k[v & 63] : '=';
    }
    return o;
}

/** @font-face for the wordmark, inlined (data URI, ~65 KB): the page must not depend on the bridge. */
inline const std::string& dubplexFontFace()
{
    static const std::string css = "@font-face{font-family:'Univox Dubplex';src:url(data:font/ttf;base64,"
                                 + base64 (nxdesk::font::kDubplex, nxdesk::font::kDubplexSize) + ") format('truetype')}";
    return css;
}

/** The status page: a title, an optional detail line, an optional Retry button (posts {"op":"retry"}). */
inline std::string statusPage (const std::string& title, const std::string& detail, bool retry)
{
    std::string h =
        "<!doctype html><html><head><meta charset=\"utf-8\"><title>OpenPreamp</title><style>" + dubplexFontFace() +
        "html,body{height:100%;margin:0}"
        "body{display:flex;align-items:center;justify-content:center;background:#0b0612;color:#ece6f5;"
        "font:15px/1.5 -apple-system,BlinkMacSystemFont,'Segoe UI',Roboto,sans-serif}"
        "main{max-width:54rem;padding:2rem 1rem;text-align:center}"
        "h1{margin:0 0 .25rem;font:400 min(1.75rem,2.8vw)/1.2 'Univox Dubplex',sans-serif;white-space:nowrap;color:#f3ecff;"
        "text-shadow:0 0 6px #7e22ce99,0 0 18px #a146ff55}"
        "h2{margin:1.5rem 0 .5rem;font-size:1rem;font-weight:500}"
        "p{max-width:34rem;margin:0 auto;color:#a89cbd;font-size:13px;word-break:break-word}"
        "button{margin-top:1.5rem;padding:.5rem 1.4rem;border-radius:.5rem;border:1px solid #a146ff;"
        "background:#a146ff22;color:#ece6f5;font:inherit;cursor:pointer}"
        "button:hover{background:#a146ff44}"
        ".dot{display:inline-block;width:.5rem;height:.5rem;border-radius:50%;background:#a146ff;"
        "margin-right:.5rem;animation:p 1.2s ease-in-out infinite}"
        "@keyframes p{50%{opacity:.25}}"
        "</style></head><body><main><h1>OpenPreamp</h1><h2>";
    if (! retry) h += "<span class=\"dot\"></span>";
    h += escapeHtml (title) + "</h2>";
    if (! detail.empty()) h += "<p>" + escapeHtml (detail) + "</p>";
    if (retry) h += "<button onclick=\"IPlugSendMsg({op:'retry'})\">Retry</button>";
    h += "</main></body></html>";
    return h;
}
} // namespace nxdesk::web
