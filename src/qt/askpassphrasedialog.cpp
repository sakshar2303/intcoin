// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <qt/askpassphrasedialog.h>
#include <qt/guiconstants.h>
#include <qt/guiutil.h>

#include <QCheckBox>
#include <QEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace gui {

// Maximum passphrase length (secure limit)
static constexpr int MAX_PASSPHRASE_SIZE = 1024;

AskPassphraseDialog::AskPassphraseDialog(Mode mode, QWidget* parent)
    : QDialog(parent)
    , m_mode(mode)
{
    SetupUI();
    UpdateUI();

    // Focus the appropriate field
    if (mode == Mode::Unlock || mode == Mode::UnlockMining) {
        m_currentPassEdit->setFocus();
    } else if (mode == Mode::Encrypt) {
        m_newPassEdit->setFocus();
    } else {
        m_currentPassEdit->setFocus();
    }
}

AskPassphraseDialog::~AskPassphraseDialog()
{
    SecureClearFields();
}

void AskPassphraseDialog::SetupUI()
{
    setModal(true);
    setMinimumWidth(400);

    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setSpacing(15);
    mainLayout->setContentsMargins(25, 25, 25, 25);

    // Title
    m_titleLabel = new QLabel(this);
    m_titleLabel->setStyleSheet(QString("font-size: 16pt; font-weight: bold; color: %1;").arg(colors::CYAN));
    mainLayout->addWidget(m_titleLabel);

    // Description
    m_descriptionLabel = new QLabel(this);
    m_descriptionLabel->setWordWrap(true);
    m_descriptionLabel->setStyleSheet("color: #a0a0a0;");
    mainLayout->addWidget(m_descriptionLabel);

    mainLayout->addSpacing(10);

    // Caps Lock warning
    m_capsLockWarning = new QLabel(tr("Warning: Caps Lock is on!"), this);
    m_capsLockWarning->setStyleSheet(QString("color: %1; font-weight: bold;").arg(colors::WARNING));
    m_capsLockWarning->setVisible(false);
    mainLayout->addWidget(m_capsLockWarning);

    // Current passphrase
    m_currentPassLabel = new QLabel(tr("Current passphrase:"), this);
    mainLayout->addWidget(m_currentPassLabel);

    m_currentPassEdit = new QLineEdit(this);
    m_currentPassEdit->setEchoMode(QLineEdit::Password);
    m_currentPassEdit->setMaxLength(MAX_PASSPHRASE_SIZE);
    m_currentPassEdit->setPlaceholderText(tr("Enter your current passphrase"));
    connect(m_currentPassEdit, &QLineEdit::textChanged, this, &AskPassphraseDialog::OnTextChanged);
    mainLayout->addWidget(m_currentPassEdit);

    // New passphrase
    m_newPassLabel = new QLabel(tr("New passphrase:"), this);
    mainLayout->addWidget(m_newPassLabel);

    m_newPassEdit = new QLineEdit(this);
    m_newPassEdit->setEchoMode(QLineEdit::Password);
    m_newPassEdit->setMaxLength(MAX_PASSPHRASE_SIZE);
    m_newPassEdit->setPlaceholderText(tr("Enter new passphrase"));
    connect(m_newPassEdit, &QLineEdit::textChanged, this, &AskPassphraseDialog::OnTextChanged);
    mainLayout->addWidget(m_newPassEdit);

    // Confirm passphrase
    m_confirmPassLabel = new QLabel(tr("Confirm new passphrase:"), this);
    mainLayout->addWidget(m_confirmPassLabel);

    m_confirmPassEdit = new QLineEdit(this);
    m_confirmPassEdit->setEchoMode(QLineEdit::Password);
    m_confirmPassEdit->setMaxLength(MAX_PASSPHRASE_SIZE);
    m_confirmPassEdit->setPlaceholderText(tr("Repeat new passphrase"));
    connect(m_confirmPassEdit, &QLineEdit::textChanged, this, &AskPassphraseDialog::OnTextChanged);
    mainLayout->addWidget(m_confirmPassEdit);

    // Show password checkbox
    QHBoxLayout* showPassLayout = new QHBoxLayout();
    QCheckBox* showPassCheck = new QCheckBox(tr("Show passphrase"), this);
    connect(showPassCheck, &QCheckBox::toggled, this, &AskPassphraseDialog::ToggleShowPassword);
    showPassLayout->addWidget(showPassCheck);
    showPassLayout->addStretch();
    mainLayout->addLayout(showPassLayout);

    mainLayout->addStretch();

    // Buttons
    QHBoxLayout* buttonLayout = new QHBoxLayout();

    m_cancelButton = new QPushButton(tr("Cancel"), this);
    connect(m_cancelButton, &QPushButton::clicked, this, &QDialog::reject);
    buttonLayout->addWidget(m_cancelButton);

    buttonLayout->addStretch();

    m_okButton = new QPushButton(tr("OK"), this);
    m_okButton->setDefault(true);
    m_okButton->setStyleSheet(QString(
        "QPushButton { background: %1; color: white; border: none; border-radius: 6px; padding: 8px 20px; }"
        "QPushButton:hover { background: %2; }"
        "QPushButton:disabled { background: #555; }"
    ).arg(colors::PURPLE, colors::CYAN));
    connect(m_okButton, &QPushButton::clicked, this, &AskPassphraseDialog::accept);
    buttonLayout->addWidget(m_okButton);

    mainLayout->addLayout(buttonLayout);

    setLayout(mainLayout);
}

void AskPassphraseDialog::UpdateUI()
{
    switch (m_mode) {
        case Mode::Encrypt:
            setWindowTitle(tr("Encrypt Wallet"));
            m_titleLabel->setText(tr("Encrypt Wallet"));
            m_descriptionLabel->setText(tr(
                "Enter a passphrase to encrypt your wallet. "
                "You will need this passphrase to unlock your wallet for sending transactions."
            ));
            m_currentPassLabel->setVisible(false);
            m_currentPassEdit->setVisible(false);
            m_newPassLabel->setVisible(true);
            m_newPassEdit->setVisible(true);
            m_confirmPassLabel->setVisible(true);
            m_confirmPassEdit->setVisible(true);
            break;

        case Mode::Unlock:
        case Mode::UnlockMining:
            setWindowTitle(tr("Unlock Wallet"));
            m_titleLabel->setText(tr("Unlock Wallet"));
            if (m_mode == Mode::UnlockMining) {
                m_descriptionLabel->setText(tr(
                    "Enter your passphrase to unlock the wallet for mining."
                ));
            } else {
                m_descriptionLabel->setText(tr(
                    "Enter your passphrase to unlock the wallet."
                ));
            }
            m_currentPassLabel->setText(tr("Passphrase:"));
            m_currentPassLabel->setVisible(true);
            m_currentPassEdit->setVisible(true);
            m_newPassLabel->setVisible(false);
            m_newPassEdit->setVisible(false);
            m_confirmPassLabel->setVisible(false);
            m_confirmPassEdit->setVisible(false);
            break;

        case Mode::ChangePass:
            setWindowTitle(tr("Change Passphrase"));
            m_titleLabel->setText(tr("Change Passphrase"));
            m_descriptionLabel->setText(tr(
                "Enter your current passphrase and a new passphrase to change the wallet encryption."
            ));
            m_currentPassLabel->setVisible(true);
            m_currentPassEdit->setVisible(true);
            m_newPassLabel->setVisible(true);
            m_newPassEdit->setVisible(true);
            m_confirmPassLabel->setVisible(true);
            m_confirmPassEdit->setVisible(true);
            break;
    }

    OnTextChanged();
    adjustSize();
}

QString AskPassphraseDialog::GetPassphrase() const
{
    return m_currentPassEdit->text();
}

QString AskPassphraseDialog::GetNewPassphrase() const
{
    return m_newPassEdit->text();
}

void AskPassphraseDialog::accept()
{
    if (!ValidateInput()) {
        return;
    }

    QDialog::accept();
}

bool AskPassphraseDialog::ValidateInput()
{
    switch (m_mode) {
        case Mode::Encrypt:
            if (m_newPassEdit->text().isEmpty()) {
                ShowWarning(this, tr("Encryption Failed"),
                           tr("Passphrase cannot be empty."));
                return false;
            }
            if (m_newPassEdit->text() != m_confirmPassEdit->text()) {
                ShowWarning(this, tr("Encryption Failed"),
                           tr("The passphrases do not match."));
                m_confirmPassEdit->clear();
                m_confirmPassEdit->setFocus();
                return false;
            }
            if (m_newPassEdit->text().length() < 8) {
                ShowWarning(this, tr("Weak Passphrase"),
                           tr("Passphrase should be at least 8 characters long."));
                return false;
            }
            break;

        case Mode::Unlock:
        case Mode::UnlockMining:
            if (m_currentPassEdit->text().isEmpty()) {
                ShowWarning(this, tr("Unlock Failed"),
                           tr("Passphrase cannot be empty."));
                return false;
            }
            break;

        case Mode::ChangePass:
            if (m_currentPassEdit->text().isEmpty()) {
                ShowWarning(this, tr("Change Failed"),
                           tr("Current passphrase cannot be empty."));
                return false;
            }
            if (m_newPassEdit->text().isEmpty()) {
                ShowWarning(this, tr("Change Failed"),
                           tr("New passphrase cannot be empty."));
                return false;
            }
            if (m_newPassEdit->text() != m_confirmPassEdit->text()) {
                ShowWarning(this, tr("Change Failed"),
                           tr("The new passphrases do not match."));
                m_confirmPassEdit->clear();
                m_confirmPassEdit->setFocus();
                return false;
            }
            break;
    }

    return true;
}

void AskPassphraseDialog::OnTextChanged()
{
    bool canAccept = false;

    switch (m_mode) {
        case Mode::Encrypt:
            canAccept = !m_newPassEdit->text().isEmpty() &&
                        m_newPassEdit->text() == m_confirmPassEdit->text();
            break;

        case Mode::Unlock:
        case Mode::UnlockMining:
            canAccept = !m_currentPassEdit->text().isEmpty();
            break;

        case Mode::ChangePass:
            canAccept = !m_currentPassEdit->text().isEmpty() &&
                        !m_newPassEdit->text().isEmpty() &&
                        m_newPassEdit->text() == m_confirmPassEdit->text();
            break;
    }

    m_okButton->setEnabled(canAccept);
}

void AskPassphraseDialog::ToggleShowPassword(bool show)
{
    QLineEdit::EchoMode mode = show ? QLineEdit::Normal : QLineEdit::Password;
    m_currentPassEdit->setEchoMode(mode);
    m_newPassEdit->setEchoMode(mode);
    m_confirmPassEdit->setEchoMode(mode);
}

void AskPassphraseDialog::CheckCapsLock()
{
    bool capsLock = false;

#ifdef Q_OS_WIN
    capsLock = (GetKeyState(VK_CAPITAL) & 1) != 0;
#elif defined(Q_OS_LINUX) || defined(Q_OS_MAC)
    // Check via X11 or macOS APIs if needed
    // For now, we'll detect via key events
#endif

    m_capsLockWarning->setVisible(capsLock);
}

void AskPassphraseDialog::changeEvent(QEvent* event)
{
    if (event->type() == QEvent::ActivationChange) {
        CheckCapsLock();
    }
    QDialog::changeEvent(event);
}

bool AskPassphraseDialog::event(QEvent* event)
{
    if (event->type() == QEvent::KeyPress) {
        QKeyEvent* keyEvent = static_cast<QKeyEvent*>(event);
        if (keyEvent->key() == Qt::Key_CapsLock) {
            CheckCapsLock();
        }
        // Detect caps lock from shift state
        QString text = keyEvent->text();
        if (text.length() == 1) {
            QChar ch = text.front();
            if (ch.isLetter()) {
                bool isUpper = ch.isUpper();
                bool shiftPressed = (keyEvent->modifiers() & Qt::ShiftModifier);
                m_capsLockWarning->setVisible(isUpper != shiftPressed);
            }
        }
    }
    return QDialog::event(event);
}

void AskPassphraseDialog::SecureClearFields()
{
    // Securely clear passphrase memory by overwriting with multiple patterns
    // Note: This is best-effort as Qt's internal QString memory management
    // may retain copies. For production use, consider a dedicated secure widget.

    // Pattern 1: Overwrite with 0xFF bytes
    QString overwrite1;
    overwrite1.fill(QChar(0xFFFF), MAX_PASSPHRASE_SIZE);

    // Pattern 2: Overwrite with 0x00 bytes
    QString overwrite2;
    overwrite2.fill(QChar(0), MAX_PASSPHRASE_SIZE);

    // Pattern 3: Random-looking pattern
    QString overwrite3;
    overwrite3.fill(QChar(0xAA55), MAX_PASSPHRASE_SIZE);

    // Apply patterns to each field to overwrite memory
    for (QLineEdit* edit : {m_currentPassEdit, m_newPassEdit, m_confirmPassEdit}) {
        if (edit) {
            edit->setText(overwrite1);
            edit->setText(overwrite2);
            edit->setText(overwrite3);
            edit->setText(overwrite2);
            edit->clear();
        }
    }
}

} // namespace gui
