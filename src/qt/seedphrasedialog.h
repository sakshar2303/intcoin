// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_SEEDPHRASEDIALOG_H
#define INTCOIN_QT_SEEDPHRASEDIALOG_H

#include <QDialog>

class QCheckBox;
class QLabel;
class QPushButton;
class QTextEdit;

namespace gui {

/**
 * Dialog to display the wallet recovery seed phrase.
 *
 * This dialog is shown once when a wallet is created. The seed phrase
 * allows the user to recover their wallet if they lose access.
 *
 * IMPORTANT: The seed phrase is only shown once and cannot be retrieved later.
 */
class SeedPhraseDialog : public QDialog {
    Q_OBJECT

public:
    /**
     * Create seed phrase dialog.
     *
     * @param mnemonic The 24-word recovery phrase
     * @param parent Parent widget
     */
    explicit SeedPhraseDialog(const QString& mnemonic, QWidget* parent = nullptr);

private Q_SLOTS:
    void OnConfirmToggled(bool checked);
    void OnCopyClicked();

private:
    void SetupUI(const QString& mnemonic);

    QLabel* m_titleLabel{nullptr};
    QLabel* m_warningLabel{nullptr};
    QTextEdit* m_seedDisplay{nullptr};
    QCheckBox* m_confirmCheck{nullptr};
    QPushButton* m_copyButton{nullptr};
    QPushButton* m_okButton{nullptr};
    QString m_mnemonic;
};

} // namespace gui

#endif // INTCOIN_QT_SEEDPHRASEDIALOG_H
