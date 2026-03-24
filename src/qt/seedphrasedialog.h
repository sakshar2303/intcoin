// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_SEEDPHRASEDIALOG_H
#define INTCOIN_QT_SEEDPHRASEDIALOG_H

#include <QDialog>

class QCheckBox;
class QLabel;
class QPushButton;
class QTextEdit;

namespace gui {

/**
 * Dialog for displaying a wallet's seed phrase (mnemonic).
 *
 * Shown after wallet creation to allow the user to write down
 * their recovery phrase. The dialog requires explicit acknowledgment
 * that the phrase has been saved.
 */
class SeedPhraseDialog : public QDialog
{
    Q_OBJECT

public:
    explicit SeedPhraseDialog(QWidget* parent = nullptr);
    ~SeedPhraseDialog() override = default;

    /**
     * Set the seed phrase to display.
     * @param mnemonic Space-separated mnemonic words (IIP-39)
     */
    void setSeedPhrase(const QString& mnemonic);

    /**
     * Set the wallet name for context.
     */
    void setWalletName(const QString& name);

public Q_SLOTS:
    void accept() override;

private Q_SLOTS:
    void onAcknowledgeToggled(bool checked);
    void onCopyClicked();

private:
    void setupUI();
    void formatSeedPhrase(const QString& mnemonic);

    QLabel* m_titleLabel{nullptr};
    QLabel* m_warningLabel{nullptr};
    QLabel* m_instructionsLabel{nullptr};
    QTextEdit* m_seedPhraseDisplay{nullptr};
    QCheckBox* m_acknowledgeCheck{nullptr};
    QPushButton* m_copyButton{nullptr};
    QPushButton* m_doneButton{nullptr};

    QString m_seedPhrase;
    QString m_walletName;
};

} // namespace gui

#endif // INTCOIN_QT_SEEDPHRASEDIALOG_H
