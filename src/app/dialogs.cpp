// SPDX-License-Identifier: GPL-3.0-or-later
#include "dialogs.h"

#include "tofront.h"

#include <KLocalizedString>
#include <KMessageDialog>

namespace vtoken {

void showError(const QString &message)
{
    auto *dialog = new KMessageDialog(KMessageDialog::Error, message);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowModality(Qt::NonModal);
    dialog->setCaption(i18nc("@title:window", "vTOKEN: error"));
    // The usual icon and an "OK" button. Without these calls there are none.
    dialog->setIcon({});
    dialog->setButtons();
    bringToFront(dialog, Stay::Ordinary);
}

} // namespace vtoken
