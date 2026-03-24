// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/intro.h>
#include <qt/guiconstants.h>

#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QSettings>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QVBoxLayout>

namespace gui {

// Default prune target in GB
static constexpr int DEFAULT_PRUNE_TARGET_GB = 2;

// Minimum free space multiplier
static constexpr double MIN_FREE_SPACE_MULTIPLIER = 1.1;

FreespaceChecker::FreespaceChecker(QObject* parent)
    : QObject(parent)
{
}

void FreespaceChecker::Check(const QString& path)
{
    QString resolvedPath = path;

    // Find existing parent if path doesn't exist
    QDir dir(resolvedPath);
    while (!dir.exists() && !dir.isRoot()) {
        dir.cdUp();
        resolvedPath = dir.absolutePath();
    }

    QStorageInfo storage(resolvedPath);
    if (storage.isValid() && storage.isReady()) {
        Q_EMIT reply(ST_OK, QString(), storage.bytesAvailable());
    } else {
        Q_EMIT reply(ST_ERROR, tr("Cannot determine available disk space."), 0);
    }
}

Intro::Intro(QWidget* parent, int64_t assumedBlockchainSizeGB, int64_t assumedChainStateSizeGB)
    : QDialog(parent)
    , m_pruneEnabled(false)
    , m_pruneTargetGB(DEFAULT_PRUNE_TARGET_GB)
    , m_assumedBlockchainSizeGB(assumedBlockchainSizeGB)
    , m_assumedChainStateSizeGB(assumedChainStateSizeGB)
    , m_requiredBytes(0)
    , m_freeBytes(0)
    , m_thread(nullptr)
    , m_freespaceChecker(nullptr)
{
    m_requiredBytes = static_cast<quint64>((m_assumedBlockchainSizeGB + m_assumedChainStateSizeGB) * MIN_FREE_SPACE_MULTIPLIER) * 1024 * 1024 * 1024;

    SetupUI();

    // Setup freespace checker thread
    m_thread = new QThread(this);
    m_freespaceChecker = new FreespaceChecker();
    m_freespaceChecker->moveToThread(m_thread);

    connect(this, &Intro::requestCheck, m_freespaceChecker, &FreespaceChecker::Check);
    connect(m_freespaceChecker, &FreespaceChecker::reply, this, &Intro::SetStatus);
    // Ensure worker is deleted in its own thread when thread finishes
    connect(m_thread, &QThread::finished, m_freespaceChecker, &QObject::deleteLater);

    m_thread->start();

    // Initialize with default
    m_dataDir = GetDefaultDataDirectory();
    m_dataDirEdit->setText(m_dataDir);
    StartCheck(m_dataDir);
}

Intro::~Intro()
{
    if (m_thread) {
        m_thread->quit();
        m_thread->wait();
        // m_freespaceChecker is deleted by QThread::finished -> deleteLater connection
    }
}

void Intro::SetupUI()
{
    setWindowTitle(tr("Welcome to INTcoin"));
    setMinimumWidth(500);

    QVBoxLayout* layout = new QVBoxLayout(this);
    layout->setSpacing(15);

    // Welcome
    m_welcomeLabel = new QLabel(tr("Welcome to INTcoin!"), this);
    m_welcomeLabel->setStyleSheet(QString("font-size: 18pt; font-weight: bold; color: %1;").arg(colors::CYAN));
    layout->addWidget(m_welcomeLabel);

    // Explanation
    m_explanationLabel = new QLabel(this);
    m_explanationLabel->setWordWrap(true);
    m_explanationLabel->setText(tr(
        "As this is the first time the program is launched, you can choose where INTcoin "
        "will store its data.\n\n"
        "INTcoin will download and store a copy of the INTcoin blockchain. This requires "
        "approximately %1 GB of data, plus additional space for the UTXO set.\n\n"
        "Use the default data directory below, or choose a different one."
    ).arg(m_assumedBlockchainSizeGB));
    layout->addWidget(m_explanationLabel);

    // Size warning
    m_sizeWarningLabel = new QLabel(this);
    m_sizeWarningLabel->setWordWrap(true);
    m_sizeWarningLabel->setStyleSheet(QString("color: %1;").arg(colors::WARNING));
    m_sizeWarningLabel->setText(tr(
        "Note: INTcoin uses post-quantum signatures which are larger than traditional "
        "signatures. The blockchain may grow faster than traditional cryptocurrencies."
    ));
    layout->addWidget(m_sizeWarningLabel);

    // Default directory option
    m_dataDirDefault = new QRadioButton(tr("Use the default data directory"), this);
    m_dataDirDefault->setChecked(true);
    connect(m_dataDirDefault, &QRadioButton::clicked, this, &Intro::OnDataDirDefault);
    layout->addWidget(m_dataDirDefault);

    // Custom directory option
    m_dataDirCustom = new QRadioButton(tr("Use a custom data directory:"), this);
    connect(m_dataDirCustom, &QRadioButton::clicked, this, &Intro::OnDataDirCustom);
    layout->addWidget(m_dataDirCustom);

    // Directory input
    QHBoxLayout* dirLayout = new QHBoxLayout();
    m_dataDirEdit = new QLineEdit(this);
    m_dataDirEdit->setEnabled(false);
    connect(m_dataDirEdit, &QLineEdit::textChanged, this, &Intro::OnDataDirTextChanged);
    dirLayout->addWidget(m_dataDirEdit);

    m_browseButton = new QPushButton(tr("Browse..."), this);
    m_browseButton->setEnabled(false);
    connect(m_browseButton, &QPushButton::clicked, this, &Intro::OnBrowseClicked);
    dirLayout->addWidget(m_browseButton);

    layout->addLayout(dirLayout);

    // Free space indicator
    m_freeSpaceLabel = new QLabel(this);
    layout->addWidget(m_freeSpaceLabel);

    m_freespaceBar = new QProgressBar(this);
    m_freespaceBar->setTextVisible(false);
    m_freespaceBar->setStyleSheet(QString(
        "QProgressBar { background-color: %1; border-radius: 4px; height: 8px; }"
        "QProgressBar::chunk { background: %2; border-radius: 4px; }"
    ).arg(colors::BG_DARK, colors::CYAN));
    layout->addWidget(m_freespaceBar);

    // Error label
    m_errorLabel = new QLabel(this);
    m_errorLabel->setWordWrap(true);
    m_errorLabel->setStyleSheet(QString("color: %1;").arg(colors::COLOR_ERROR));
    m_errorLabel->hide();
    layout->addWidget(m_errorLabel);

    layout->addStretch();

    // Buttons
    QHBoxLayout* buttonLayout = new QHBoxLayout();
    buttonLayout->addStretch();

    m_cancelButton = new QPushButton(tr("Cancel"), this);
    connect(m_cancelButton, &QPushButton::clicked, this, &QDialog::reject);
    buttonLayout->addWidget(m_cancelButton);

    m_okButton = new QPushButton(tr("OK"), this);
    m_okButton->setDefault(true);
    m_okButton->setStyleSheet(QString(
        "QPushButton { background: %1; color: white; border: none; border-radius: 6px; padding: 8px 20px; }"
        "QPushButton:hover { background: %2; }"
        "QPushButton:disabled { background: #555; }"
    ).arg(colors::PURPLE, colors::CYAN));
    connect(m_okButton, &QPushButton::clicked, this, &QDialog::accept);
    buttonLayout->addWidget(m_okButton);

    layout->addLayout(buttonLayout);
}

QString Intro::GetDataDirectory() const
{
    return m_dataDir;
}

void Intro::SetDataDirectory(const QString& dir)
{
    m_dataDir = dir;
    m_dataDirEdit->setText(dir);
    StartCheck(dir);
}

void Intro::SetPruneEnabled(bool prune)
{
    m_pruneEnabled = prune;
    // Recalculate required space
    if (prune) {
        m_requiredBytes = static_cast<quint64>(m_pruneTargetGB + m_assumedChainStateSizeGB) * 1024 * 1024 * 1024;
    } else {
        m_requiredBytes = static_cast<quint64>((m_assumedBlockchainSizeGB + m_assumedChainStateSizeGB) * MIN_FREE_SPACE_MULTIPLIER) * 1024 * 1024 * 1024;
    }
    UpdateFreeSpaceLabel();
}

QString Intro::GetDefaultDataDirectory() const
{
    // Platform-specific data directory
#ifdef Q_OS_WIN
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/INTcoin";
#elif defined(Q_OS_MACOS)
    return QDir::homePath() + "/Library/Application Support/INTcoin";
#else
    return QDir::homePath() + "/.intcoin";
#endif
}

void Intro::StartCheck(const QString& path)
{
    Q_EMIT requestCheck(path);
}

void Intro::SetStatus(int status, const QString& message, quint64 freeBytesAvailable)
{
    m_freeBytes = freeBytesAvailable;

    if (status == FreespaceChecker::ST_ERROR) {
        m_errorLabel->setText(message);
        m_errorLabel->show();
        m_okButton->setEnabled(false);
    } else {
        m_errorLabel->hide();

        // Check if we have enough space
        if (m_freeBytes < m_requiredBytes) {
            m_errorLabel->setText(tr(
                "Not enough free space! At least %1 GB required."
            ).arg(m_requiredBytes / (1024.0 * 1024.0 * 1024.0), 0, 'f', 1));
            m_errorLabel->show();
            m_okButton->setEnabled(false);
        } else {
            m_okButton->setEnabled(true);
        }
    }

    UpdateFreeSpaceLabel();
}

void Intro::UpdateFreeSpaceLabel()
{
    double freeGB = m_freeBytes / (1024.0 * 1024.0 * 1024.0);
    double requiredGB = m_requiredBytes / (1024.0 * 1024.0 * 1024.0);

    m_freeSpaceLabel->setText(tr("Free space: %1 GB (required: %2 GB)")
        .arg(freeGB, 0, 'f', 1)
        .arg(requiredGB, 0, 'f', 1));

    // Update progress bar
    int percent = 0;
    if (m_requiredBytes > 0) {
        percent = qBound(0, static_cast<int>((m_freeBytes * 100) / (m_requiredBytes * 2)), 100);
    }
    m_freespaceBar->setValue(percent);

    // Color based on status
    if (m_freeBytes >= m_requiredBytes) {
        m_freespaceBar->setStyleSheet(QString(
            "QProgressBar { background-color: %1; border-radius: 4px; height: 8px; }"
            "QProgressBar::chunk { background: %2; border-radius: 4px; }"
        ).arg(colors::BG_DARK, colors::SUCCESS));
    } else {
        m_freespaceBar->setStyleSheet(QString(
            "QProgressBar { background-color: %1; border-radius: 4px; height: 8px; }"
            "QProgressBar::chunk { background: %2; border-radius: 4px; }"
        ).arg(colors::BG_DARK, colors::COLOR_ERROR));
    }
}

void Intro::OnDataDirDefault()
{
    m_dataDirEdit->setEnabled(false);
    m_browseButton->setEnabled(false);
    m_dataDir = GetDefaultDataDirectory();
    m_dataDirEdit->setText(m_dataDir);
    StartCheck(m_dataDir);
}

void Intro::OnDataDirCustom()
{
    m_dataDirEdit->setEnabled(true);
    m_browseButton->setEnabled(true);
    m_dataDir = m_dataDirEdit->text();
    StartCheck(m_dataDir);
}

void Intro::OnBrowseClicked()
{
    QString dir = QFileDialog::getExistingDirectory(this, tr("Choose Data Directory"),
        m_dataDirEdit->text());

    if (!dir.isEmpty()) {
        // Append INTcoin subdirectory
        if (!dir.endsWith("/INTcoin", Qt::CaseInsensitive) &&
            !dir.endsWith("/.intcoin", Qt::CaseInsensitive)) {
#ifdef Q_OS_WIN
            dir += "/INTcoin";
#else
            dir += "/.intcoin";
#endif
        }

        m_dataDirEdit->setText(dir);
        m_dataDir = dir;
        StartCheck(dir);
    }
}

void Intro::OnDataDirTextChanged(const QString& text)
{
    m_dataDir = text;
    StartCheck(text);
}

bool Intro::ShowIfNeeded(bool& didShowIntro, int64_t assumedBlockchainSizeGB, int64_t assumedChainStateSizeGB)
{
    didShowIntro = false;

    QSettings settings;
    QString dataDir = settings.value("dataDir").toString();

    // If no data directory set, show intro
    if (dataDir.isEmpty()) {
        Intro intro(nullptr, assumedBlockchainSizeGB, assumedChainStateSizeGB);
        didShowIntro = true;

        if (intro.exec() != QDialog::Accepted) {
            return false;
        }

        dataDir = intro.GetDataDirectory();
        settings.setValue("dataDir", dataDir);

        // Create directory if it doesn't exist
        QDir dir(dataDir);
        if (!dir.exists()) {
            if (!dir.mkpath(".")) {
                QMessageBox::critical(nullptr, QObject::tr("Directory Error"),
                    QObject::tr("Could not create data directory:\n%1\n\n"
                                "Please check permissions and try again.").arg(dataDir));
                return false;
            }
        }
    }

    return true;
}

} // namespace gui
