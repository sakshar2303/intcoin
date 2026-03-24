// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/aboutdialog.h>
#include <qt/guiconstants.h>
#include <qt/platformstyle.h>

#include <QDialogButtonBox>
#include <QLabel>
#include <QPixmap>
#include <QPushButton>
#include <QVBoxLayout>

namespace gui {

AboutDialog::AboutDialog(QWidget* parent)
    : QDialog(parent)
{
    SetupUI();
}

void AboutDialog::SetupUI()
{
    const PlatformStyle* style = PlatformStyle::Instance();

    setWindowTitle(tr("About INTcoin Core"));
    setModal(true);
    setFixedSize(450, 400);

    QVBoxLayout* layout = new QVBoxLayout(this);
    layout->setContentsMargins(style->Margin() * 2, style->Margin() * 2,
                               style->Margin() * 2, style->Margin() * 2);
    layout->setSpacing(style->Spacing() * 2);
    layout->setAlignment(Qt::AlignCenter);

    // Logo - load from Qt resources
    logoLabel_ = new QLabel(this);
    logoLabel_->setFixedSize(96, 96);
    logoLabel_->setAlignment(Qt::AlignCenter);
    QPixmap logo(":/icons/icons/intcoin.png");
    if (!logo.isNull()) {
        logoLabel_->setPixmap(logo.scaled(96, 96, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    } else {
        // Fallback to styled text if image not found
        logoLabel_->setStyleSheet(QString(
            "background: qlineargradient(x1:0, y1:0, x2:1, y2:1, "
            "stop:0 %1, stop:1 %2); "
            "border-radius: 16px; "
            "font-size: 36pt; "
            "font-weight: bold; "
            "color: white;"
        ).arg(colors::CYAN).arg(colors::PURPLE));
        logoLabel_->setText("INT");
    }
    layout->addWidget(logoLabel_, 0, Qt::AlignCenter);

    // Title
    titleLabel_ = new QLabel(tr("INTcoin Core"), this);
    QFont titleFont = titleLabel_->font();
    titleFont.setPointSize(fonts::SIZE_HEADER);
    titleFont.setBold(true);
    titleLabel_->setFont(titleFont);
    titleLabel_->setAlignment(Qt::AlignCenter);
    layout->addWidget(titleLabel_);

    // Version
    versionLabel_ = new QLabel(QString("Version %1").arg(APP_VERSION()), this);
    versionLabel_->setObjectName("secondaryLabel");
    versionLabel_->setAlignment(Qt::AlignCenter);
    layout->addWidget(versionLabel_);

    // Description
    descriptionLabel_ = new QLabel(this);
    descriptionLabel_->setWordWrap(true);
    descriptionLabel_->setAlignment(Qt::AlignCenter);
    descriptionLabel_->setText(tr(
        "INTcoin is a post-quantum cryptocurrency secured by "
        "ML-DSA-87 (Dilithium5) digital signatures and SHA3-256 hashing.\n\n"
        "Designed for the quantum computing era, INTcoin provides "
        "NIST Level 5 security against both classical and quantum attacks."
    ));
    layout->addWidget(descriptionLabel_);

    // Additional info
    additionalInfoLabel_ = new QLabel(this);
    additionalInfoLabel_->setObjectName("secondaryLabel");
    additionalInfoLabel_->setWordWrap(true);
    additionalInfoLabel_->setAlignment(Qt::AlignCenter);
    additionalInfoLabel_->setText(tr(
        "Using liboqs for post-quantum cryptography.\n"
        "This software is licensed under the MIT license."
    ));
    layout->addWidget(additionalInfoLabel_);

    // Copyright
    copyrightLabel_ = new QLabel(this);
    copyrightLabel_->setObjectName("secondaryLabel");
    copyrightLabel_->setAlignment(Qt::AlignCenter);
    copyrightLabel_->setText(tr("Copyright (c) 2024-2026 The INTcoin Core developers"));
    layout->addWidget(copyrightLabel_);

    layout->addStretch();

    // Website link
    QLabel* websiteLabel = new QLabel(
        QString("<a href='https://international-coin.org'>%1</a>")
            .arg(tr("international-coin.org")),
        this);
    websiteLabel->setOpenExternalLinks(true);
    websiteLabel->setAlignment(Qt::AlignCenter);
    layout->addWidget(websiteLabel);

    // Buttons
    QDialogButtonBox* buttonBox = new QDialogButtonBox(QDialogButtonBox::Ok, this);
    connect(buttonBox, &QDialogButtonBox::accepted, this, &QDialog::accept);
    layout->addWidget(buttonBox);

    setLayout(layout);
}

void AboutDialog::SetVersion(const QString& version)
{
    versionLabel_->setText(tr("Version %1").arg(version));
}

void AboutDialog::SetCopyright(const QString& copyright)
{
    copyrightLabel_->setText(copyright);
}

void AboutDialog::SetAdditionalInfo(const QString& info)
{
    additionalInfoLabel_->setText(info);
}

} // namespace gui
