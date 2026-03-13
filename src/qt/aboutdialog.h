// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_ABOUTDIALOG_H
#define INTCOIN_QT_ABOUTDIALOG_H

#include <QDialog>

class QLabel;

namespace gui {

/**
 * About dialog showing application information.
 */
class AboutDialog : public QDialog {
    Q_OBJECT

public:
    explicit AboutDialog(QWidget* parent = nullptr);
    ~AboutDialog() override = default;

    /**
     * Set the application version string.
     */
    void SetVersion(const QString& version);

    /**
     * Set the copyright text.
     */
    void SetCopyright(const QString& copyright);

    /**
     * Set additional info text.
     */
    void SetAdditionalInfo(const QString& info);

private:
    void SetupUI();

    QLabel* logoLabel_{nullptr};
    QLabel* titleLabel_{nullptr};
    QLabel* versionLabel_{nullptr};
    QLabel* copyrightLabel_{nullptr};
    QLabel* descriptionLabel_{nullptr};
    QLabel* additionalInfoLabel_{nullptr};
};

} // namespace gui

#endif // INTCOIN_QT_ABOUTDIALOG_H
