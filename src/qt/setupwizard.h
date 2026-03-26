// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_SETUPWIZARD_H
#define INTCOIN_QT_SETUPWIZARD_H

#include <QDialog>
#include <QString>

class QLabel;
class QLineEdit;
class QPushButton;
class QStackedWidget;
class QTextEdit;

namespace gui {

/**
 * Setup wizard for creating or restoring a wallet.
 */
class SetupWizard : public QDialog {
    Q_OBJECT

public:
    explicit SetupWizard(QWidget* parent = nullptr);
    ~SetupWizard() override = default;

    void setDataDir(const QString& dir) { m_dataDir = dir; }
    QString mnemonic() const { return m_mnemonic; }

private Q_SLOTS:
    void onCreateWallet();
    void onRestoreWallet();
    void onMnemonicConfirmed();
    void onRestoreConfirmed();
    void onBack();

private:
    void setupWelcomePage();
    void setupCreatePage();
    void setupRestorePage();
    void setupConfirmPage();

    bool createWallet(QString& mnemonic);
    bool restoreWallet(const QString& mnemonic);

    QStackedWidget* m_stack{nullptr};

    // Welcome page
    QPushButton* m_createBtn{nullptr};
    QPushButton* m_restoreBtn{nullptr};

    // Create page - shows mnemonic
    QTextEdit* m_mnemonicDisplay{nullptr};
    QPushButton* m_confirmBtn{nullptr};

    // Restore page
    QTextEdit* m_mnemonicInput{nullptr};
    QPushButton* m_restoreConfirmBtn{nullptr};

    QString m_dataDir;
    QString m_mnemonic;
};

} // namespace gui

#endif // INTCOIN_QT_SETUPWIZARD_H
