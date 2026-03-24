// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_ASKPASSPHRASEDIALOG_H
#define INTCOIN_QT_ASKPASSPHRASEDIALOG_H

#include <QDialog>
#include <QString>

class QLabel;
class QLineEdit;
class QPushButton;

namespace gui {

/**
 * Dialog for entering/changing wallet passphrase.
 * Supports multiple modes: Encrypt, Unlock, ChangePass.
 */
class AskPassphraseDialog : public QDialog
{
    Q_OBJECT

public:
    enum class Mode {
        Encrypt,        //!< Ask new passphrase twice
        Unlock,         //!< Ask current passphrase
        ChangePass,     //!< Ask old + new passphrase twice
        UnlockMining,   //!< Unlock for mining only (shorter timeout)
    };

    explicit AskPassphraseDialog(Mode mode, QWidget* parent = nullptr);
    ~AskPassphraseDialog() override;

    //! Get the entered passphrase (for Unlock mode)
    QString GetPassphrase() const;

    //! Get the new passphrase (for Encrypt/ChangePass modes)
    QString GetNewPassphrase() const;

    //! Accept handler - validates input before accepting
    void accept() override;

public Q_SLOTS:
    //! Toggle password visibility
    void ToggleShowPassword(bool show);

protected:
    void changeEvent(QEvent* event) override;
    bool event(QEvent* event) override;

private Q_SLOTS:
    void OnTextChanged();
    void CheckCapsLock();

private:
    void SetupUI();
    void UpdateUI();
    void SecureClearFields();
    bool ValidateInput();

    Mode m_mode;

    // UI elements
    QLabel* m_titleLabel;
    QLabel* m_descriptionLabel;
    QLabel* m_capsLockWarning;

    QLabel* m_currentPassLabel;
    QLineEdit* m_currentPassEdit;

    QLabel* m_newPassLabel;
    QLineEdit* m_newPassEdit;

    QLabel* m_confirmPassLabel;
    QLineEdit* m_confirmPassEdit;

    QPushButton* m_showPasswordBtn;
    QPushButton* m_okButton;
    QPushButton* m_cancelButton;
};

} // namespace gui

#endif // INTCOIN_QT_ASKPASSPHRASEDIALOG_H
