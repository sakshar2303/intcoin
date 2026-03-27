// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_DIALOGS_EXPORTTRANSACTIONSDIALOG_H
#define INTCOIN_QT_DIALOGS_EXPORTTRANSACTIONSDIALOG_H

#include <QDialog>

class QLineEdit;
class QDateEdit;
class QCheckBox;
class QComboBox;

namespace gui {

class INodeInterface;

/**
 * Dialog for exporting transaction history to CSV.
 */
class ExportTransactionsDialog : public QDialog {
    Q_OBJECT

public:
    explicit ExportTransactionsDialog(INodeInterface* nodeInterface, QWidget* parent = nullptr);

private Q_SLOTS:
    void onBrowse();
    void onExport();
    void onDateRangeToggled(bool checked);

private:
    void setupUI();

    INodeInterface* m_nodeInterface{nullptr};
    QLineEdit* m_pathEdit{nullptr};
    QCheckBox* m_useDateRange{nullptr};
    QDateEdit* m_startDate{nullptr};
    QDateEdit* m_endDate{nullptr};
    QComboBox* m_typeFilter{nullptr};
};

} // namespace gui

#endif // INTCOIN_QT_DIALOGS_EXPORTTRANSACTIONSDIALOG_H
