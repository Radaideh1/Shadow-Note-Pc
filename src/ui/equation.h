// Writing a formula: LaTeX with the usual pieces a click away, drawn as you type.
#pragma once
#include <QString>

class QWidget;

namespace sn {

/// True when it was accepted. `ownLine`: on a line of its own, larger.
bool askFormula(QWidget *parent, QString *tex, bool *ownLine);

} // namespace sn
