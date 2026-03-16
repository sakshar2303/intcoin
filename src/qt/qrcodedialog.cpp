// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <qt/qrcodedialog.h>
#include <qt/guiconstants.h>
#include <qt/guiutil.h>
#include <qt/intcoinamount.h>
#include <qt/qrimagewidget.h>
#include <qt/unitdisplaytype.h>

#include <QApplication>
#include <QClipboard>
#include <QTimer>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>

QRCodeDialog::QRCodeDialog(QWidget* parent)
    : QDialog(parent)
{
    setWindowTitle(tr("QR Code"));
    setMinimumSize(350, 450);

    createUI();
}

QRCodeDialog::~QRCodeDialog() = default;

void QRCodeDialog::createUI()
{
    auto* mainLayout = new QVBoxLayout(this);
    mainLayout->setSpacing(16);

    // QR Code widget
    m_qrWidget = new gui::QRImageWidget(this);
    m_qrWidget->setMinimumSize(256, 256);
    m_qrWidget->setMaximumSize(300, 300);
    mainLayout->addWidget(m_qrWidget, 0, Qt::AlignCenter);

    // Address label
    m_labelAddress = new QLabel(this);
    m_labelAddress->setAlignment(Qt::AlignCenter);
    m_labelAddress->setWordWrap(true);
    m_labelAddress->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_labelAddress->setStyleSheet("QLabel { font-family: monospace; font-size: 11px; }");
    mainLayout->addWidget(m_labelAddress);

    // URI display
    auto* uriLayout = new QHBoxLayout();
    m_editURI = new QLineEdit(this);
    m_editURI->setReadOnly(true);
    m_editURI->setPlaceholderText(tr("Payment URI"));
    uriLayout->addWidget(m_editURI);

    m_copyButton = new QPushButton(tr("Copy URI"), this);
    connect(m_copyButton, &QPushButton::clicked, this, &QRCodeDialog::copyURI);
    uriLayout->addWidget(m_copyButton);

    mainLayout->addLayout(uriLayout);

    // Buttons
    auto* buttonLayout = new QHBoxLayout();

    m_saveButton = new QPushButton(tr("Save Image"), this);
    connect(m_saveButton, &QPushButton::clicked, this, &QRCodeDialog::saveImage);
    buttonLayout->addWidget(m_saveButton);

    buttonLayout->addStretch();

    m_closeButton = new QPushButton(tr("Close"), this);
    connect(m_closeButton, &QPushButton::clicked, this, &QDialog::accept);
    buttonLayout->addWidget(m_closeButton);

    mainLayout->addLayout(buttonLayout);
}

void QRCodeDialog::setInfo(const QString& address, const QString& label,
                            int64_t amount, const QString& message)
{
    m_uri = buildURI(address, label, amount, message);
    m_editURI->setText(m_uri);
    m_labelAddress->setText(address);

    // Generate QR code
    m_qrWidget->SetQRData(m_uri);

    // Update title
    if (!label.isEmpty()) {
        setWindowTitle(tr("QR Code - %1").arg(label));
    }
}

void QRCodeDialog::setData(const QString& data)
{
    m_uri = data;
    m_editURI->setText(data);
    m_labelAddress->setText(data);
    m_qrWidget->SetQRData(data);
}

void QRCodeDialog::copyURI()
{
    QApplication::clipboard()->setText(m_uri);

    // Show feedback
    QString originalText = m_copyButton->text();
    m_copyButton->setText(tr("Copied!"));
    m_copyButton->setEnabled(false);

    // Reset after delay
    QTimer::singleShot(1500, this, [this, originalText]() {
        m_copyButton->setText(originalText);
        m_copyButton->setEnabled(true);
    });
}

void QRCodeDialog::saveImage()
{
    m_qrWidget->SaveImage();
}

QString QRCodeDialog::buildURI(const QString& address, const QString& label,
                                int64_t amount, const QString& message)
{
    QUrl url;
    url.setScheme("intcoin");
    url.setPath(address);

    QUrlQuery query;

    if (amount > 0) {
        // Convert from base units to INT
        double amountFloat = static_cast<double>(amount) / 10000.0;
        query.addQueryItem("amount", QString::number(amountFloat, 'f', 4));
    }

    if (!label.isEmpty()) {
        query.addQueryItem("label", label);
    }

    if (!message.isEmpty()) {
        query.addQueryItem("message", message);
    }

    if (!query.isEmpty()) {
        url.setQuery(query);
    }

    return url.toString();
}
