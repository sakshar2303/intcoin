// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/openuridialog.h>
#include <qt/guiconstants.h>
#include <qt/guiutil.h>
#include <qt/platformstyle.h>

#include <QApplication>
#include <QClipboard>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>

namespace gui {

OpenURIDialog::OpenURIDialog(QWidget* parent)
    : QDialog(parent)
{
    SetupUI();
}

void OpenURIDialog::SetupUI()
{
    const PlatformStyle* style = PlatformStyle::Instance();

    setWindowTitle(tr("Open URI"));
    setMinimumWidth(500);

    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(style->Margin(), style->Margin(),
                                   style->Margin(), style->Margin());
    mainLayout->setSpacing(style->Spacing());

    // Title
    m_titleLabel = new QLabel(tr("Open INTcoin URI"), this);
    QFont titleFont = m_titleLabel->font();
    titleFont.setPointSize(fonts::SIZE_TITLE);
    titleFont.setBold(true);
    m_titleLabel->setFont(titleFont);
    mainLayout->addWidget(m_titleLabel);

    // Description
    m_descriptionLabel = new QLabel(
        tr("Paste a intcoin: URI to send coins to the specified address."),
        this);
    m_descriptionLabel->setWordWrap(true);
    m_descriptionLabel->setObjectName("secondaryLabel");
    mainLayout->addWidget(m_descriptionLabel);

    mainLayout->addSpacing(style->Spacing());

    // URI input
    QHBoxLayout* uriLayout = new QHBoxLayout();
    m_uriLabel = new QLabel(tr("URI:"), this);
    uriLayout->addWidget(m_uriLabel);

    m_uriEdit = new QLineEdit(this);
    m_uriEdit->setPlaceholderText(tr("intcoin:int1q...?amount=1.0"));
    connect(m_uriEdit, &QLineEdit::textChanged, this, &OpenURIDialog::OnURIChanged);
    uriLayout->addWidget(m_uriEdit, 1);

    m_pasteButton = new QPushButton(tr("Paste"), this);
    connect(m_pasteButton, &QPushButton::clicked, this, &OpenURIDialog::OnPasteClicked);
    uriLayout->addWidget(m_pasteButton);

    m_clearButton = new QPushButton(tr("Clear"), this);
    connect(m_clearButton, &QPushButton::clicked, this, &OpenURIDialog::OnClearClicked);
    uriLayout->addWidget(m_clearButton);

    mainLayout->addLayout(uriLayout);

    // Example
    m_exampleLabel = new QLabel(this);
    m_exampleLabel->setObjectName("secondaryLabel");
    m_exampleLabel->setWordWrap(true);
    m_exampleLabel->setStyleSheet(QString("color: %1;").arg(colors::INFO));
    setExampleURI("intcoin:int1qr7vy6sqrl8y22zl6rzw59v07e6r3k9unuwe3r9v2snz30swzaqw7wwd24y?amount=1.5&label=Donation&message=Thank%20you");
    mainLayout->addWidget(m_exampleLabel);

    mainLayout->addSpacing(style->Spacing());

    // Status label
    m_statusLabel = new QLabel(this);
    m_statusLabel->setWordWrap(true);
    m_statusLabel->setVisible(false);
    mainLayout->addWidget(m_statusLabel);

    mainLayout->addStretch();

    // Buttons
    QHBoxLayout* buttonLayout = new QHBoxLayout();
    buttonLayout->addStretch();

    m_cancelButton = new QPushButton(tr("Cancel"), this);
    connect(m_cancelButton, &QPushButton::clicked, this, &QDialog::reject);
    buttonLayout->addWidget(m_cancelButton);

    m_okButton = new QPushButton(tr("OK"), this);
    m_okButton->setObjectName("primaryButton");
    m_okButton->setDefault(true);
    m_okButton->setEnabled(false);
    connect(m_okButton, &QPushButton::clicked, this, &OpenURIDialog::accept);
    buttonLayout->addWidget(m_okButton);

    mainLayout->addLayout(buttonLayout);
}

QString OpenURIDialog::getURI() const
{
    return m_uriEdit->text().trimmed();
}

void OpenURIDialog::setExampleURI(const QString& example)
{
    m_exampleLabel->setText(tr("Example: %1").arg(example));
}

void OpenURIDialog::accept()
{
    QString uri = getURI();
    QString error;

    if (!ValidateURI(uri, error)) {
        QMessageBox::warning(this, tr("Invalid URI"), error);
        return;
    }

    QDialog::accept();
}

void OpenURIDialog::OnPasteClicked()
{
    QClipboard* clipboard = QApplication::clipboard();
    QString text = clipboard->text().trimmed();
    m_uriEdit->setText(text);
}

void OpenURIDialog::OnClearClicked()
{
    m_uriEdit->clear();
    m_uriEdit->setFocus();
}

void OpenURIDialog::OnURIChanged()
{
    QString uri = getURI();
    QString error;

    if (uri.isEmpty()) {
        m_statusLabel->setVisible(false);
        m_okButton->setEnabled(false);
        return;
    }

    bool valid = ValidateURI(uri, error);

    if (valid) {
        m_statusLabel->setText(tr("Valid URI"));
        m_statusLabel->setStyleSheet(QString("color: %1;").arg(colors::SUCCESS));
    } else {
        m_statusLabel->setText(error);
        m_statusLabel->setStyleSheet(QString("color: %1;").arg(colors::COLOR_ERROR));
    }

    m_statusLabel->setVisible(true);
    m_okButton->setEnabled(valid);
}

bool OpenURIDialog::ValidateURI(const QString& uri, QString& error)
{
    // Must start with intcoin:
    if (!uri.startsWith("intcoin:", Qt::CaseInsensitive)) {
        error = tr("URI must start with 'intcoin:'");
        return false;
    }

    // Parse as URL
    QUrl url(uri);
    if (!url.isValid()) {
        error = tr("Invalid URI format");
        return false;
    }

    // Extract address (scheme-specific part before '?')
    QString address = url.path();
    if (address.isEmpty()) {
        error = tr("No address specified in URI");
        return false;
    }

    // Basic address validation - should start with int1q for Bech32
    if (!address.startsWith("int1q")) {
        error = tr("Invalid address format (expected int1q... address)");
        return false;
    }

    // Address should be reasonable length
    if (address.length() < 40 || address.length() > 100) {
        error = tr("Address has invalid length");
        return false;
    }

    // Parse query parameters
    QUrlQuery query(url);

    // Validate amount if present
    if (query.hasQueryItem("amount")) {
        QString amountStr = query.queryItemValue("amount");
        bool ok;
        double amount = amountStr.toDouble(&ok);
        if (!ok || amount < 0) {
            error = tr("Invalid amount specified");
            return false;
        }
        // Check amount doesn't exceed MAX_MONEY (overflow protection)
        double amountBase = amount * static_cast<double>(gui::COIN);
        if (amountBase > static_cast<double>(gui::MAX_MONEY)) {
            error = tr("Amount exceeds maximum allowed");
            return false;
        }
    }

    return true;
}

} // namespace gui
