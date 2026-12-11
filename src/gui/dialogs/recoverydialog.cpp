//////////////////////////////////////////////////////////////////////////////
//
// WordTsar - Wordstar clone for modern systems http://wordtsar.ca
// Copyright (C) 2026 Gerald Brandt
// Copyright (C) 2026 Egbert H. Schroeer
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU Affero General Public License as
// published by the Free Software Foundation, either version 3 of the
// License, or (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU Affero General Public License for more details.
//
// You should have received a copy of the GNU Affero General Public License
// along with this program.  If not, see <http://www.gnu.org/licenses/>.
//
//////////////////////////////////////////////////////////////////////////////

#include "recoverydialog.h"

#include <QDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

#include <filesystem>


/////////////////////////////////////////////////////////////////////////////
///
/// @param  parent  [in]  the window
/// @param  entries [in]  the recovery files, newest first
/// @param  index   [out] the entry the answer is for
///
/// @return Recover, Discard (confirmed) or Later
///
/// @brief
/// Lists the recovery files (recoveryfile::Describe()) with Recover,
/// Discard and Later. Discard asks first, with No as the default.
///
/////////////////////////////////////////////////////////////////////////////
recoveryfile::eAction RecoveryDialog(QWidget* parent, const std::vector<recoveryfile::sEntry>& entries, size_t& index)
{
    index = 0;
    if (entries.empty() == true)
    {
        return recoveryfile::ACTION_LATER;
    }

    QDialog dialog(parent);
    dialog.setWindowTitle("Recover Documents");
    QVBoxLayout* layout = new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel("WordTsar saved these documents when it had to stop. Recover one, discard it, or keep them for later.", &dialog));

    QListWidget* list = new QListWidget(&dialog);
    for (const recoveryfile::sEntry& entry : entries)
    {
        list->addItem(QString::fromStdString(recoveryfile::Describe(entry)));
    }
    list->setMinimumWidth(640);
    layout->addWidget(list);

    QHBoxLayout* buttons = new QHBoxLayout();
    QPushButton* recover = new QPushButton("&Recover", &dialog);
    QPushButton* discard = new QPushButton("&Discard", &dialog);
    QPushButton* later = new QPushButton("&Later", &dialog);
    buttons->addStretch();
    buttons->addWidget(recover);
    buttons->addWidget(discard);
    buttons->addWidget(later);
    layout->addLayout(buttons);

    recoveryfile::eAction action = recoveryfile::ACTION_LATER;
    QObject::connect(later, &QPushButton::clicked, &dialog, &QDialog::reject);
    QObject::connect(recover, &QPushButton::clicked, &dialog, [&]()
    {
        if (list->currentRow() < 0)
        {
            return;
        }
        action = recoveryfile::ACTION_RECOVER;
        dialog.accept();
    });
    QObject::connect(discard, &QPushButton::clicked, &dialog, [&]()
    {
        if (list->currentRow() < 0)
        {
            return;
        }
        const recoveryfile::sEntry& entry = entries[static_cast<size_t>(list->currentRow())];
        std::string name = entry.original.empty() ? std::string("the untitled document")
                                                  : std::filesystem::path(entry.original).filename().string();
        QMessageBox confirm(QMessageBox::Question, "Discard",
                            QString::fromStdString("Discard the recovered changes to " + name + "? This can't be undone."),
                            QMessageBox::Yes | QMessageBox::No, &dialog);
        confirm.setDefaultButton(QMessageBox::No);
        if (confirm.exec() == QMessageBox::Yes)
        {
            action = recoveryfile::ACTION_DISCARD;
            dialog.accept();
        }
    });
    list->setCurrentRow(0);
    recover->setDefault(true);

    if (dialog.exec() != QDialog::Accepted)
    {
        return recoveryfile::ACTION_LATER;
    }
    index = static_cast<size_t>(list->currentRow());
    return action;
}
