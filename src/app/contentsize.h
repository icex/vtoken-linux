// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

class QWidget;

namespace vtoken {

/// Keeps a window exactly as large as its content, also when the content
/// changes. To be called when the window has its layout.
void fitToContent(QWidget *window);

} // namespace vtoken
