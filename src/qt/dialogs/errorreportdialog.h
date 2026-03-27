// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_DIALOGS_ERRORREPORTDIALOG_H
#define INTCOIN_QT_DIALOGS_ERRORREPORTDIALOG_H

#include <QDialog>

class QLineEdit;
class QPlainTextEdit;
class QCheckBox;
class QLabel;

namespace gui {

class INodeInterface;

/**
 * Dialog for reporting errors and bugs with collected diagnostic info.
 *
 * Allows users to describe issues and optionally include system/debug
 * information to help developers diagnose problems.
 */
class ErrorReportDialog : public QDialog {
    Q_OBJECT

public:
    explicit ErrorReportDialog(INodeInterface* nodeInterface, QWidget* parent = nullptr);

    /**
     * Pre-populate with an error message (e.g., from exception handler).
     */
    void setError(const QString& errorTitle, const QString& errorDetails);

private Q_SLOTS:
    void onCopyReport();
    void onSaveReport();
    void updatePreview();

private:
    void setupUI();
    QString generateReport() const;
    QString getDebugInfo() const;

    INodeInterface* m_nodeInterface{nullptr};

    // Input fields
    QLineEdit* m_summaryEdit{nullptr};
    QPlainTextEdit* m_descriptionEdit{nullptr};
    QLineEdit* m_stepsEdit{nullptr};

    // Options
    QCheckBox* m_includeDebugInfo{nullptr};
    QCheckBox* m_includeRecentLogs{nullptr};

    // Preview
    QPlainTextEdit* m_previewText{nullptr};

    // Error info (if pre-populated)
    QString m_errorTitle;
    QString m_errorDetails;
};

} // namespace gui

#endif // INTCOIN_QT_DIALOGS_ERRORREPORTDIALOG_H
