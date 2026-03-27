// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_DIALOGS_EXPORTKEYSDIALOG_H
#define INTCOIN_QT_DIALOGS_EXPORTKEYSDIALOG_H

#include <QDialog>

class QLineEdit;
class QCheckBox;

namespace gui {

class INodeInterface;

/**
 * Dialog for exporting private keys to a text file.
 */
class ExportKeysDialog : public QDialog {
    Q_OBJECT

public:
    explicit ExportKeysDialog(INodeInterface* nodeInterface, QWidget* parent = nullptr);

private Q_SLOTS:
    void onBrowse();
    void onExport();

private:
    void setupUI();

    INodeInterface* m_nodeInterface{nullptr};
    QLineEdit* m_pathEdit{nullptr};
    QCheckBox* m_includeLabels{nullptr};
};

} // namespace gui

#endif // INTCOIN_QT_DIALOGS_EXPORTKEYSDIALOG_H
