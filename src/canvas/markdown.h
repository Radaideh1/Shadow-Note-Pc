// What ChatGPT, Claude, Gemini and the like write, as text: Markdown with LaTeX formulas, into the stored HTML.
#pragma once
#include <QString>

namespace sn::md {

/// Headings, bold, lists, code, tables or formulas are written out in it.
bool looksLike(const QString &text);
QString toHtml(const QString &text);
/// Plain lines: only web addresses become links.
QString plainToHtml(const QString &text);

} // namespace sn::md
