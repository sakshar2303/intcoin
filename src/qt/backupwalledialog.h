// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_BACKUPWALLEDIALOG_H
#define INTCOIN_QT_BACKUPWALLEDIALOG_H

#include <QDialog>

QT_BEGIN_NAMESPACE
class QCheckBox;
class QDialogButtonBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QRadioButton;
QT_END_NAMESPACE

class WalletModel;

/**
 * Dialog for backing up wallet data.
 *
 * Provides options to:
 * - Backup wallet.dat file
 * - Export recovery seed phrase (IIP-39)
 * - Export private keys
 * - Export wallet labels (IIP-329)
 */
class BackupWalletDialog : public QDialog
{
    Q_OBJECT

public:
    explicit BackupWalletDialog(QWidget* parent = nullptr);
    ~BackupWalletDialog();

    /**
     * Set the wallet model.
     */
    void setModel(WalletModel* model);

public Q_SLOTS:
    void accept() override;

private Q_SLOTS:
    void browseClicked();
    void updateUI();

private:
    WalletModel* m_model{nullptr};

    // UI elements
    QRadioButton* m_radioBackupFile{nullptr};
    QRadioButton* m_radioExportSeed{nullptr};
    QRadioButton* m_radioExportKeys{nullptr};
    QRadioButton* m_radioExportLabels{nullptr};

    QLabel* m_labelPath{nullptr};
    QLineEdit* m_editPath{nullptr};
    QPushButton* m_browseButton{nullptr};

    QCheckBox* m_checkShowSeed{nullptr};
    QLabel* m_labelSeed{nullptr};

    QLabel* m_labelWarning{nullptr};
    QDialogButtonBox* m_buttonBox{nullptr};

    void createUI();
    bool backupWalletFile();
    bool exportSeedPhrase();
    bool exportPrivateKeys();
    bool exportLabels();
};

#endif // INTCOIN_QT_BACKUPWALLEDIALOG_H
