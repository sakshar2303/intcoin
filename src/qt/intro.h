// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_INTRO_H
#define INTCOIN_QT_INTRO_H

#include <QDialog>
#include <QMutex>
#include <QThread>

class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QRadioButton;

namespace gui {

/**
 * Thread for checking available disk space.
 */
class FreespaceChecker : public QObject
{
    Q_OBJECT

public:
    explicit FreespaceChecker(QObject* parent = nullptr);

    enum Status {
        ST_OK,
        ST_ERROR
    };

public Q_SLOTS:
    void Check(const QString& path);

Q_SIGNALS:
    void reply(int status, const QString& message, quint64 freeBytesAvailable);
};

/**
 * Introduction dialog on first run.
 * Allows user to choose data directory.
 */
class Intro : public QDialog
{
    Q_OBJECT

public:
    explicit Intro(QWidget* parent = nullptr, int64_t assumedBlockchainSizeGB = 0, int64_t assumedChainStateSizeGB = 0);
    ~Intro() override;

    //! Get selected data directory
    QString GetDataDirectory() const;

    //! Set data directory
    void SetDataDirectory(const QString& dir);

    //! Check if pruning is enabled
    bool GetPruneEnabled() const { return m_pruneEnabled; }

    //! Set pruning state
    void SetPruneEnabled(bool prune);

    //! Get prune target in GB
    int GetPruneTargetGB() const { return m_pruneTargetGB; }

    //! Static method to pick data directory
    //! Returns true if user accepted, false if cancelled
    static bool ShowIfNeeded(bool& didShowIntro, int64_t assumedBlockchainSizeGB = 2, int64_t assumedChainStateSizeGB = 1);

Q_SIGNALS:
    void requestCheck(const QString& path);

public Q_SLOTS:
    void SetStatus(int status, const QString& message, quint64 freeBytesAvailable);

private Q_SLOTS:
    void OnDataDirDefault();
    void OnDataDirCustom();
    void OnBrowseClicked();
    void OnDataDirTextChanged(const QString& text);

private:
    void SetupUI();
    void StartCheck(const QString& path);
    void UpdateFreeSpaceLabel();
    QString GetDefaultDataDirectory() const;

    // UI elements
    QLabel* m_welcomeLabel;
    QLabel* m_explanationLabel;
    QLabel* m_sizeWarningLabel;
    QLabel* m_freeSpaceLabel;
    QLabel* m_errorLabel;
    QRadioButton* m_dataDirDefault;
    QRadioButton* m_dataDirCustom;
    QLineEdit* m_dataDirEdit;
    QPushButton* m_browseButton;
    QProgressBar* m_freespaceBar;
    QPushButton* m_okButton;
    QPushButton* m_cancelButton;

    // State
    QString m_dataDir;
    bool m_pruneEnabled;
    int m_pruneTargetGB;
    int64_t m_assumedBlockchainSizeGB;
    int64_t m_assumedChainStateSizeGB;
    quint64 m_requiredBytes;
    quint64 m_freeBytes;

    // Background thread
    QThread* m_thread;
    FreespaceChecker* m_freespaceChecker;
    QMutex m_mutex;
};

} // namespace gui

#endif // INTCOIN_QT_INTRO_H
